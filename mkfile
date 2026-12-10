REV     = `git rev-parse --short HEAD 2>/dev/null || echo 0`
VERSION = 0+$REV-1
ARCH    = iphoneos-arm
DEB     = nuloader_${VERSION}_${ARCH}.deb
PKG     = .pkg

NAME    = Polina
SURNAME = Sireneva
EMAIL   = aalx2176@gmail.com

all:VQ: $DEB

$DEB:VQ:
	printf '\tMK\tnuxec\n'
	(cd nuxec && mk >/dev/null)
	printf '\tMK\tloader\n'
	(cd loader && mk >/dev/null)
	printf '\tSTAGE\t%s\n' "$PKG"
	ROOT=`pwd`
	rm -rf "$PKG"
	mkdir -p -m 755 "$PKG" "$PKG/DEBIAN" "$PKG/usr/local/bin"
	(cd nuxec && mk DESTDIR="$ROOT/$PKG" install >/dev/null)
	(cd loader && mk CONDIR="$ROOT/$PKG/loader" BOOTDIR="$ROOT/$PKG/boot" install >/dev/null)
	printf '%s\n' \
		"Package: nuloader" \
		"Name: nuloader" \
		"Version: $VERSION" \
		"Architecture: $ARCH" \
		"Section: System" \
		"Priority: optional" \
		"Maintainer: $NAME $SURNAME <$EMAIL>" \
		"Description: Bootloader for the iPad 2,2" \
		" nuloader is a bootloader for the iPad 2,2." \
		" It consists of a kexec utility named nuxec and a loader named nuloader.bin" \
		" installed to /boot." \
		>"$PKG/DEBIAN/control"
	printf '%s\n' \
		"/loader/loader.conf" \
		"/loader/nuloader.conf" \
		>"$PKG/DEBIAN/conffiles"
	chmod 644 "$PKG/DEBIAN/control" "$PKG/DEBIAN/conffiles"
	printf '\tDPKG\t%s\n' "$target"
	if [ "`id -u`" -eq 0 ]; then
		chown -R 0:0 "$PKG"
		dpkg-deb -b "$PKG" "$target" >/dev/null
	elif dpkg-deb --help 2>&1 | grep -q -- --root-owner-group; then
		dpkg-deb --root-owner-group -b "$PKG" "$target" >/dev/null
	elif command -v fakeroot >/dev/null 2>&1; then
		fakeroot sh -c 'chown -R 0:0 "$1" && dpkg-deb -b "$1" "$2" >/dev/null' _ "$PKG" "$target"
	else
		printf 'error: run as root or install fakeroot\n' >&2
		rm -rf "$PKG"
		exit 1
	fi
	rm -rf "$PKG"

clean:VQ:
	printf '\tCLEAN\n'
	(cd nuxec && mk clean >/dev/null)
	(cd loader && mk clean >/dev/null)
	rm -rf "$PKG" nuloader_*.deb
