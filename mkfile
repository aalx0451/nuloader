REV     = `git rev-parse --short HEAD 2>/dev/null || echo 0`
VERSION = `printf '%s' "${VERSION:-0+$REV-1}"`
ARCH    = iphoneos-arm
DEB     = nuloader_${VERSION}_${ARCH}.deb
PKG     = .pkg

NAME    = Polina
SURNAME = Sireneva
EMAIL   = aalx2176@gmail.com

UNAME_S  = `uname -s 2>/dev/null || echo unknown`
MK       = `command -v mk >/dev/null 2>&1 && echo mk || echo 9 mk`
LOADER_CC = `printf '%s' "${LOADER_CC:-clang}"`
NUXEC_CC = `printf '%s' "${NUXEC_CC:-}"`
LD       = `printf '%s' "${LD:-}"`
OBJCOPY  = `printf '%s' "${OBJCOPY:-}"`
LDID     = `printf '%s' "${LDID:-ldid}"`
DPKG_DEB = `printf '%s' "${DPKG_DEB:-dpkg-deb}"`

all:VQ:
	if [ "$UNAME_S" = "Darwin" ] || [ -n "$NUXEC_CC" ]; then
		$MK $DEB
	else
		$MK loader
	fi

deb:VQ: $DEB

loader:VQ:
	printf '\tMK\tloader\n'
	(cd loader && CC="$LOADER_CC" LD="$LD" OBJCOPY="$OBJCOPY" $MK >/dev/null)

$DEB:VQ:
	printf '\tMK\tnuxec\n'
	(cd nuxec && CC="${NUXEC_CC:-clang}" LDID="$LDID" $MK >/dev/null)
	printf '\tMK\tloader\n'
	(cd loader && CC="$LOADER_CC" LD="$LD" OBJCOPY="$OBJCOPY" $MK >/dev/null)
	printf '\tSTAGE\t%s\n' "$PKG"
	ROOT=`pwd`
	rm -rf "$PKG"
	mkdir -p -m 755 "$PKG" "$PKG/DEBIAN" "$PKG/usr/local/bin"
	(cd nuxec && $MK DESTDIR="$ROOT/$PKG" install >/dev/null)
	(cd loader && $MK CONDIR="$ROOT/$PKG/loader" BOOTDIR="$ROOT/$PKG/boot" install >/dev/null)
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
		"$DPKG_DEB" -b "$PKG" "$target" >/dev/null
	elif "$DPKG_DEB" --help 2>&1 | grep -q -- --root-owner-group; then
		"$DPKG_DEB" --root-owner-group -b "$PKG" "$target" >/dev/null
	elif command -v fakeroot >/dev/null 2>&1; then
		fakeroot sh -c 'chown -R 0:0 "$1" && "$2" -b "$1" "$3" >/dev/null' _ "$PKG" "$DPKG_DEB" "$target"
	else
		printf 'error: run as root or install fakeroot\n' >&2
		rm -rf "$PKG"
		exit 1
	fi
	rm -rf "$PKG"

clean:VQ:
	printf '\tCLEAN\n'
	(cd nuxec && $MK clean >/dev/null)
	(cd loader && $MK clean >/dev/null)
	rm -rf "$PKG" nuloader_*.deb
