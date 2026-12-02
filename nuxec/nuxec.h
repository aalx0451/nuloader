#pragma once

#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <stdint.h>

typedef struct {
    uint32_t phys_base; // from IODeviceTree:/chosen/memory-map (Kernel-__TEXT)
    uint32_t mem_size;
    uint32_t vram_addr; // from IODeviceTree:/vram
    uint32_t vram_size;
    uint32_t load_addr;
} hw_layout_t;

typedef struct {
    mach_port_t ktask;
    vm_address_t kbase;
    vm_address_t wake_hook;
    hw_layout_t hw;
} nuxec_ctx_t;

// IOPMLib
typedef mach_port_t io_connect_t;
typedef kern_return_t IOReturn;

io_connect_t IOPMFindPowerManagement(mach_port_t master_port);
IOReturn IOPMSchedulePowerEvent(CFDateRef time_to_wake, CFStringRef my_id, CFStringRef type);
IOReturn IOPMSleepSystem(io_connect_t pm_port);

// IOKitLib
typedef mach_port_t io_object_t;
typedef io_object_t io_registry_entry_t;

kern_return_t IOKitWaitQuiet(mach_port_t master_port, mach_timespec_t *wait_time);
kern_return_t IOServiceClose(io_connect_t connect);
kern_return_t IOMasterPort(mach_port_t bootstrap_port, mach_port_t *master_port);
io_registry_entry_t IORegistryEntryFromPath(mach_port_t master_port, const char *path);
CFTypeRef IORegistryEntryCreateCFProperty(io_registry_entry_t entry,
                                          CFStringRef key,
                                          CFAllocatorRef allocator,
                                          uint32_t options);
kern_return_t IOObjectRelease(io_object_t object);

typedef struct {
    uint32_t addr;
    uint32_t size;
} dt_region_t;

static inline dt_region_t dt_read_region(mach_port_t master, const char *path, CFStringRef key)
{
    dt_region_t reg = {};
    io_registry_entry_t entry = IORegistryEntryFromPath(master, path);
    if (!entry)
        return reg;

    CFTypeRef prop = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (prop) {
        if (CFGetTypeID(prop) == CFDataGetTypeID() &&
            CFDataGetLength((CFDataRef)prop) >= (CFIndex)sizeof(reg)) {
            CFDataGetBytes((CFDataRef)prop, CFRangeMake(0, sizeof(reg)), (UInt8 *)&reg);
        }
        CFRelease(prop);
    }
    IOObjectRelease(entry);
    return reg;
}
