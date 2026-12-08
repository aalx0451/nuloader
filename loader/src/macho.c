#include <exec.h>
#include <hw_regs.h>
#include <io.h>
#include <macho.h>

#include <stddefer.h>

constexpr uint32_t MH_MAGIC_32 = 0xfeed'faceu;
constexpr uint32_t CPU_TYPE_ARM = 12u;
constexpr uint32_t MH_EXECUTE = 2u;

constexpr uint32_t LC_SEGMENT = 0x1u;
constexpr uint32_t LC_UNIXTHREAD = 0x5u;
constexpr uint32_t ARM_THREAD_STATE = 1u;
constexpr uint32_t ARM_THREAD_STATE_COUNT = 17u;

constexpr uint32_t MACHO_CMDS_CAP = 16384u;
constexpr uint32_t READ_CHUNK_SIZE = 256u * 1024u;
constexpr uint32_t VRAM_SIZE = DISPLAY_STRIDE * DISPLAY_HEIGHT;

static uint8_t g_macho_cmds[MACHO_CMDS_CAP];

static inline uint32_t m_read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void m_memzero(void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0u; i < len; i++) {
        p[i] = 0u;
    }
}

static void m_copy_name(char dst[16], const uint8_t *src)
{
    for (uint32_t i = 0u; i < 16u; i++) {
        dst[i] = (char)src[i];
    }
}

static bool m_is_pagezero(const uint8_t *segname)
{
    static constexpr char PZ[11] = "__PAGEZERO";
    for (uint32_t i = 0u; i < 11u; i++) {
        if ((char)segname[i] != PZ[i]) {
            return false;
        }
    }
    return true;
}

static bool m_read_exact(fs_file_t *f, uint32_t off, void *dst, uint32_t len)
{
    if (!io_fs_seek(f, (uint64_t)off)) {
        return false;
    }
    uint8_t *out = (uint8_t *)dst;
    uint32_t rem = len;
    while (rem > 0u) {
        uint32_t chunk = (rem > READ_CHUNK_SIZE) ? READ_CHUNK_SIZE : rem;
        uint32_t got = 0u;
        if (!io_fs_read(f, out, chunk, &got) || got == 0u || got > chunk) {
            return false;
        }
        out += got;
        rem -= got;
    }
    return true;
}

bool macho_load(const char *path, uint32_t phys_base, macho_image_t *out, const char **err_msg)
{
    m_memzero(out, (uint32_t)sizeof(*out));
    out->phys_base = phys_base;
    out->min_paddr = 0xffff'ffffu;

    fs_file_t f;
    if (!io_fs_open(&f, path)) {
        *err_msg = "failed to open Mach-O kernel";
        return false;
    }
    defer io_fs_close(&f);

    if (f.size < 28ull || f.size > 0xffff'ffffull) {
        *err_msg = "invalid Mach-O file size";
        return false;
    }
    uint32_t file_size = (uint32_t)f.size;

    uint8_t hdr[28];
    if (!m_read_exact(&f, 0u, hdr, 28u)) {
        *err_msg = "failed to read Mach-O header";
        return false;
    }

    uint32_t magic = m_read32(hdr + 0u);
    uint32_t cputype = m_read32(hdr + 4u);
    uint32_t filetype = m_read32(hdr + 12u);
    uint32_t ncmds = m_read32(hdr + 16u);
    uint32_t sizeofcmds = m_read32(hdr + 20u);

    if (magic != MH_MAGIC_32 || cputype != CPU_TYPE_ARM || filetype != MH_EXECUTE) {
        *err_msg = "unsupported Mach-O header";
        return false;
    }
    if (sizeofcmds == 0u || sizeofcmds > MACHO_CMDS_CAP || 28u + sizeofcmds > file_size) {
        *err_msg = "Mach-O load commands out of bounds";
        return false;
    }

    if (!m_read_exact(&f, 28u, g_macho_cmds, sizeofcmds)) {
        *err_msg = "failed to read Mach-O load commands";
        return false;
    }

    uint32_t self_start = (uint32_t)exec_self_start();
    uint32_t self_size = (uint32_t)(exec_self_end() - exec_self_start());

    uint32_t virt_base = 0u;
    uint32_t entry_va = 0u;
    bool has_entry = false;

    uint32_t off = 0u;
    for (uint32_t i = 0u; i < ncmds; i++) {
        if (off + 8u > sizeofcmds) {
            *err_msg = "truncated Mach-O load command";
            return false;
        }
        const uint8_t *lc = g_macho_cmds + off;
        uint32_t cmd = m_read32(lc + 0u);
        uint32_t cmdsize = m_read32(lc + 4u);
        if (cmdsize < 8u || cmdsize > sizeofcmds - off) {
            *err_msg = "invalid Mach-O load command size";
            return false;
        }

        if (cmd == LC_SEGMENT) {
            if (cmdsize < 56u) {
                *err_msg = "invalid LC_SEGMENT size";
                return false;
            }
            if (!m_is_pagezero(lc + 8u)) {
                uint32_t vmaddr = m_read32(lc + 24u);
                uint32_t vmsize = m_read32(lc + 28u);
                uint32_t fileoff = m_read32(lc + 32u);
                uint32_t filesize = m_read32(lc + 36u);

                if (virt_base == 0u) {
                    virt_base = vmaddr & 0xfff0'0000u;
                    if (virt_base == 0u) {
                        *err_msg = "invalid Mach-O virt_base";
                        return false;
                    }
                }
                if (vmaddr < virt_base) {
                    *err_msg = "segment vmaddr below virt_base";
                    return false;
                }

                uint32_t paddr = phys_base + (vmaddr - virt_base);
                uint32_t copy_len = (filesize < vmsize) ? filesize : vmsize;
                if (copy_len > file_size || fileoff > file_size - copy_len) {
                    *err_msg = "segment file data out of bounds";
                    return false;
                }
                if (vmsize > 0u) {
                    if (!exec_in_dram(paddr, vmsize) ||
                        exec_ranges_overlap(paddr, vmsize, (uint32_t)VRAM_BASE, VRAM_SIZE) ||
                        exec_ranges_overlap(paddr, vmsize, self_start, self_size)) {
                        *err_msg = "Mach-O segment overlaps reserved memory";
                        return false;
                    }
                    if (paddr < out->min_paddr) {
                        out->min_paddr = paddr;
                    }
                    if (paddr + vmsize > out->max_paddr) {
                        out->max_paddr = paddr + vmsize;
                    }
                }
                if (out->seg_count >= MACHO_MAX_SEGS) {
                    *err_msg = "too many Mach-O segments";
                    return false;
                }
                macho_seg_t *seg = &out->segs[out->seg_count++];
                m_copy_name(seg->name, lc + 8u);
                seg->paddr = paddr;
                seg->size = vmsize;
            }
        } else if (cmd == LC_UNIXTHREAD) {
            if (cmdsize < 80u || m_read32(lc + 8u) != ARM_THREAD_STATE ||
                m_read32(lc + 12u) != ARM_THREAD_STATE_COUNT) {
                *err_msg = "invalid LC_UNIXTHREAD state";
                return false;
            }
            entry_va = m_read32(lc + 76u);
            has_entry = true;
        }

        off += cmdsize;
    }

    if (virt_base == 0u || out->seg_count == 0u || !has_entry || entry_va < virt_base) {
        *err_msg = "Mach-O missing segments or entry point";
        return false;
    }

    uint32_t entry_phys = phys_base + (entry_va - virt_base);
    if (!exec_in_dram(entry_phys & ~1u, 4u)) {
        *err_msg = "Mach-O entry point outside DRAM";
        return false;
    }

    out->virt_base = virt_base;
    out->entry_phys = entry_phys;

    off = 0u;
    for (uint32_t i = 0u; i < ncmds; i++) {
        const uint8_t *lc = g_macho_cmds + off;
        uint32_t cmd = m_read32(lc + 0u);
        uint32_t cmdsize = m_read32(lc + 4u);

        if (cmd == LC_SEGMENT && !m_is_pagezero(lc + 8u)) {
            uint32_t vmaddr = m_read32(lc + 24u);
            uint32_t vmsize = m_read32(lc + 28u);
            uint32_t fileoff = m_read32(lc + 32u);
            uint32_t filesize = m_read32(lc + 36u);

            uint32_t paddr = phys_base + (vmaddr - virt_base);
            uint32_t copy_len = (filesize < vmsize) ? filesize : vmsize;

            if (copy_len > 0u) {
                if (!m_read_exact(&f, fileoff, (void *)(uintptr_t)paddr, copy_len)) {
                    *err_msg = "failed to read Mach-O segment data";
                    return false;
                }
            }
            if (vmsize > copy_len) {
                m_memzero((uint8_t *)(uintptr_t)paddr + copy_len, vmsize - copy_len);
            }
        }
        off += cmdsize;
    }

    return true;
}
