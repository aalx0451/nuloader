#include <exec.h>
#include <hw_regs.h>
#include <io.h>
#include <macho.h>

#include <stddefer.h>
#include <string.h>

constexpr uint32_t MH_MAGIC_32 = 0xfeed'faceu;
constexpr uint32_t CPU_TYPE_ARM = 12u;
constexpr uint32_t MH_EXECUTE = 2u;

constexpr uint32_t LC_SEGMENT = 0x1u;
constexpr uint32_t LC_UNIXTHREAD = 0x5u;
constexpr uint32_t ARM_THREAD_STATE = 1u;
constexpr uint32_t ARM_THREAD_STATE_COUNT = 17u;

constexpr uint32_t MACHO_CMDS_CAP = 16384u;
constexpr uint32_t READ_CHUNK_SIZE = 256u * 1024u;
constexpr uint32_t DRAM_END = 0xa000'0000u;
constexpr uint32_t RESERVED_TOP_SIZE = DRAM_END - (uint32_t)VRAM_BASE;

[[gnu::section(".noinit")]] static uint8_t g_macho_cmds[MACHO_CMDS_CAP];

static inline uint32_t le32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static bool macho_fail(const char **err_msg, const char *msg)
{
    if (err_msg != nullptr)
        *err_msg = msg;
    return false;
}

static bool m_read_src(fs_file_t *f, const uint8_t *mem, uint32_t off, void *dst, uint32_t len)
{
    if (mem != nullptr) {
        if (len > 0u)
            memcpy(dst, mem + off, len);
        return true;
    }
    if (!io_fs_seek(f, (uint64_t)off))
        return false;

    auto out = (uint8_t *)dst;
    for (uint32_t rem = len; rem > 0u;) {
        uint32_t chunk = (rem > READ_CHUNK_SIZE) ? READ_CHUNK_SIZE : rem, got = 0u;
        if (!io_fs_read(f, out, chunk, &got) || got == 0u || got > chunk)
            return false;
        out += got;
        rem -= got;
    }
    return true;
}

static bool is_pagezero_seg(const uint8_t *segname)
{
    static constexpr char PZ[] = "__PAGEZERO";
    constexpr size_t PZ_LEN = sizeof(PZ) - 1u;
    return memcmp(segname, PZ, PZ_LEN) == 0 && segname[PZ_LEN] == '\0';
}

static bool macho_load_common(fs_file_t *f,
                              const uint8_t *mem,
                              uint32_t file_size,
                              uint32_t phys_base,
                              macho_image_t *out,
                              const char **err_msg)
{
    memset_explicit(out, 0, (uint32_t)sizeof(*out));
    out->phys_base = phys_base;
    out->min_paddr = 0xffff'ffffu;

    if (file_size < 28u)
        return macho_fail(err_msg, "invalid Mach-O file size");

    uint8_t hdr[28];
    if (!m_read_src(f, mem, 0u, hdr, sizeof(hdr)))
        return macho_fail(err_msg, "failed to read Mach-O header");

    uint32_t magic = le32(hdr + 0u), cputype = le32(hdr + 4u), filetype = le32(hdr + 12u);
    uint32_t ncmds = le32(hdr + 16u), sizeofcmds = le32(hdr + 20u);

    if (magic != MH_MAGIC_32 || cputype != CPU_TYPE_ARM || filetype != MH_EXECUTE)
        return macho_fail(err_msg, "unsupported Mach-O header");
    if (sizeofcmds == 0u || sizeofcmds > MACHO_CMDS_CAP || 28u + sizeofcmds > file_size)
        return macho_fail(err_msg, "Mach-O load commands out of bounds");
    if (!m_read_src(f, mem, 28u, g_macho_cmds, sizeofcmds))
        return macho_fail(err_msg, "failed to read Mach-O load commands");

    uint32_t self_start = (uint32_t)exec_self_start();
    uint32_t self_size = (uint32_t)(exec_self_end() - exec_self_start());
    uint32_t virt_base = 0xffff'ffffu, entry_va = 0u;
    bool has_virt_base = false, has_entry = false;

    for (uint32_t i = 0u, off = 0u; i < ncmds; i++) {
        if (off + 8u > sizeofcmds)
            return macho_fail(err_msg, "truncated Mach-O load command");

        const uint8_t *lc = g_macho_cmds + off;
        uint32_t cmd = le32(lc + 0u), cmdsize = le32(lc + 4u);
        if (cmdsize < 8u || cmdsize > sizeofcmds - off)
            return macho_fail(err_msg, "invalid Mach-O load command size");

        if (cmd == LC_SEGMENT) {
            if (cmdsize < 56u)
                return macho_fail(err_msg, "invalid LC_SEGMENT size");
            if (!is_pagezero_seg(lc + 8u)) {
                uint32_t base = le32(lc + 24u) & 0xfff0'0000u;
                if (base == 0u)
                    return macho_fail(err_msg, "invalid Mach-O virt_base");
                if (!has_virt_base || base < virt_base) {
                    virt_base = base;
                    has_virt_base = true;
                }
            }
        }
        off += cmdsize;
    }
    if (!has_virt_base || virt_base == 0u)
        return macho_fail(err_msg, "Mach-O missing segments or entry point");

    struct {
        uint32_t fileoff;
        uint32_t copy_len;
    } seg_src[MACHO_MAX_SEGS];

    for (uint32_t i = 0u, off = 0u; i < ncmds; i++) {
        const uint8_t *lc = g_macho_cmds + off;
        uint32_t cmd = le32(lc + 0u), cmdsize = le32(lc + 4u);

        if (cmd == LC_SEGMENT) {
            if (!is_pagezero_seg(lc + 8u)) {
                uint32_t vmaddr = le32(lc + 24u), vmsize = le32(lc + 28u);
                uint32_t fileoff = le32(lc + 32u), filesize = le32(lc + 36u);

                if (vmaddr < virt_base || (vmaddr - virt_base) > 0xffff'ffffu - phys_base)
                    return macho_fail(err_msg, "segment vmaddr out of range");

                uint32_t paddr = phys_base + (vmaddr - virt_base);
                uint32_t copy_len = (filesize < vmsize) ? filesize : vmsize;
                if (copy_len > file_size || fileoff > file_size - copy_len)
                    return macho_fail(err_msg, "segment file data out of bounds");

                if (vmsize > 0u) {
                    if (!exec_in_dram(paddr, vmsize) ||
                        exec_ranges_overlap(
                            paddr, vmsize, (uint32_t)VRAM_BASE, RESERVED_TOP_SIZE) ||
                        exec_ranges_overlap(paddr, vmsize, self_start, self_size) ||
                        (mem != nullptr &&
                         exec_ranges_overlap(paddr, vmsize, (uint32_t)(uintptr_t)mem, file_size))) {
                        return macho_fail(err_msg, "Mach-O segment overlaps reserved memory");
                    }
                    for (uint32_t prev = 0u; prev < out->seg_count; prev++) {
                        if (out->segs[prev].size > 0u &&
                            exec_ranges_overlap(
                                paddr, vmsize, out->segs[prev].paddr, out->segs[prev].size)) {
                            return macho_fail(err_msg, "Mach-O segments overlap");
                        }
                    }
                    if (paddr < out->min_paddr)
                        out->min_paddr = paddr;
                    if (paddr + vmsize > out->max_paddr)
                        out->max_paddr = paddr + vmsize;
                }
                if (out->seg_count >= MACHO_MAX_SEGS)
                    return macho_fail(err_msg, "too many Mach-O segments");

                uint32_t idx = out->seg_count++;
                seg_src[idx].fileoff = fileoff;
                seg_src[idx].copy_len = copy_len;
                memcpy(out->segs[idx].name, lc + 8u, 16u);
                out->segs[idx].paddr = paddr;
                out->segs[idx].size = vmsize;
            }
        } else if (cmd == LC_UNIXTHREAD) {
            if (cmdsize < 80u || le32(lc + 8u) != ARM_THREAD_STATE ||
                le32(lc + 12u) != ARM_THREAD_STATE_COUNT)
                return macho_fail(err_msg, "invalid LC_UNIXTHREAD state");
            entry_va = le32(lc + 76u);
            has_entry = true;
        }
        off += cmdsize;
    }

    if (out->seg_count == 0u || out->min_paddr >= out->max_paddr || !has_entry ||
        entry_va < virt_base || (entry_va - virt_base) > 0xffff'ffffu - phys_base) {
        return macho_fail(err_msg, "Mach-O missing segments or entry point");
    }

    uint32_t entry_phys = phys_base + (entry_va - virt_base);
    uint32_t entry_addr = entry_phys & ~1u;
    uint32_t entry_width = (entry_phys & 1u) ? 2u : 4u;
    if (((entry_phys & 1u) == 0u) && ((entry_phys & 3u) != 0u))
        return macho_fail(err_msg, "Mach-O ARM entry not 4-byte aligned");

    bool entry_in_seg = false;
    for (uint32_t i = 0u; i < out->seg_count; i++) {
        uint32_t s = out->segs[i].paddr, sz = out->segs[i].size;
        if (sz >= entry_width && entry_addr >= s && entry_addr - s <= sz - entry_width) {
            entry_in_seg = true;
            break;
        }
    }
    if (!entry_in_seg || !exec_in_dram(entry_addr, entry_width))
        return macho_fail(err_msg, "Mach-O entry point outside loaded segments");

    out->virt_base = virt_base;
    out->entry_phys = entry_phys;

    for (uint32_t i = 0u; i < out->seg_count; i++) {
        uint32_t paddr = out->segs[i].paddr, vmsize = out->segs[i].size,
                 copy_len = seg_src[i].copy_len;
        if (copy_len > 0u &&
            !m_read_src(f, mem, seg_src[i].fileoff, (void *)(uintptr_t)paddr, copy_len))
            return macho_fail(err_msg, "failed to read Mach-O segment data");
        if (vmsize > copy_len)
            memset_explicit((uint8_t *)(uintptr_t)paddr + copy_len, 0, vmsize - copy_len);
    }
    return true;
}

bool macho_load(const char *path, uint32_t phys_base, macho_image_t *out, const char **err_msg)
{
    fs_file_t f;
    if (!io_fs_open(&f, path))
        return macho_fail(err_msg, "failed to open Mach-O kernel");
    defer io_fs_close(&f);

    if (f.size < 28ull || f.size > 0xffff'ffffull)
        return macho_fail(err_msg, "invalid Mach-O file size");
    return macho_load_common(&f, nullptr, (uint32_t)f.size, phys_base, out, err_msg);
}

bool macho_load_mem(const void *buf,
                    uint32_t buf_size,
                    uint32_t phys_base,
                    macho_image_t *out,
                    const char **err_msg)
{
    if (buf == nullptr)
        return macho_fail(err_msg, "null Mach-O buffer");
    return macho_load_common(nullptr, (const uint8_t *)buf, buf_size, phys_base, out, err_msg);
}
