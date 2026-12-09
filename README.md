# nuloader

nuloader is a simple utility for changing XNU execution arguments.
It features its own kexec utility named `nuxec` and a loader named `nuloader.bin` installed to `/boot`.

nuloader reads configurations from `/loader`, e.g. for iOS:
```
title      iOS
type       xnu
kernel     /boot/mach_kernel
devicetree /boot/DeviceTree.bin
# log everything
options    -v io=0xffff cs_debug=1 cs_enforcement_disable=1
```

Additional supported flags include `type raw` (e.g. for booting iBSS) and `ramdisk /path/to/ramdisk.dmg`.

Note: nuloader is not iBoot and does not use any Apple code for booting, so the iBoot version will appear as 'nuloader'.

## Licence

nuloader is in the Public Domain and is licensed under the BSD 0-Clause Licence.
