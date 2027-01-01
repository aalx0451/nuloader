# nuloader

nuloader is a bootloader for the iPad 2,2.
It consists of a kexec utility named `nuxec` and a loader named `nuloader.bin` installed to `/boot`.

## Configuration

nuloader reads `/loader/loader.conf` and entry files from `/loader/*.conf` from the root HFS+ volume.

`loader.conf`:
```
default   nuloader.conf
timeout   5
editor    yes
```

An entry for iOS:
```
title      iOS
type       xnu

# decrypted and unpacked Mach-O
kernel     /boot/mach_kernel

# raw (defaults to /boot/DeviceTree.bin)
devicetree /boot/DeviceTree.bin

# disable codesigning
options    cs_enforcement_disable=1

# raw iBootIm (lzss, grey or argb)
splash     /boot/applelogo.im
```

Other supported entry types are `raw` (requires `load_addr`, optional `entry`), `dfu`, and `recovery`.
Entries also accept `ramdisk` (prepends `rd=md0`), `debug`, and `quiesce_display`.

## Controls

Volume Up and Volume Down select an entry and cancel the autoboot countdown.
A short Power press boots the selected entry; holding Power opens the boot-args editor.

Built-in entries provide USB kDFU, USB Recovery, and a watchdog reboot.
Inside DFU or Recovery, a short Power press returns to the menu; holding Power reboots.

Inside of a selection menu, USB CDC-ACM shell can be used.

Note: nuloader is not iBoot and does not use any Apple code or binary blobs for booting, so the iBoot version will appear as 'nuloader'.

## Building

nuloader is written in Clang GNU C2y and is guaranteed to build with LLVM/Clang 22.
It uses the Plan 9 `mk` build system, which can be obtained from the plan9port repository.

To build a Debian package in the repository root, run `mk`:
```
mk
sudo dpkg -i nuloader_*.deb
```

Alternatively, run `mk` and `mk install` directly in `nuxec/` and `loader/` (the loader requires `clang`, `ld.lld` or `ld-new`, and `llvm-objcopy`).

The loader builds on generic Linux as well as [on-device](https://github.com/aalx0451/nix-llvm-ios6).

## Licence

nuloader is dedicated to the Public Domain. In jurisdictions that do not recognize the Public Domain, it is licensed under the BSD 0-Clause License.
