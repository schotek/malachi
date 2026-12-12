#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Vladislav Janeček
# SPDX-License-Identifier: GPL-3.0-or-later
# Build a binary pacman package of the Omarchy client for the architecture
# of the machine it runs on.
#
# The counterpart of scripts/build-rpm.sh for Omarchy: the Qt Quick client
# of omarchy/ with the daemon and the MCP bridge, linking the system's Qt 6.
# Omarchy installs from a snapshot of Arch (its stable mirror), so the
# package is meant to be built against that same snapshot, as CI does
# (.github/workflows/omarchy.yml).
#
# Run it on Omarchy or an Arch system with that snapshot, as a user other
# than root (makepkg refuses root), with base-devel, go, cmake and Qt 6
# (qt6-base, qt6-declarative, qt6-webengine) installed:
#   ./scripts/build-omarchy.sh      → build/Malachi-Mail-<version>-linux-<arch>-omarchy.pkg.tar.zst
#
# The file is named as every release file (docs/releasing.md §1): the
# git describe version, x64/arm64 and "omarchy" for the distribution; the
# package inside is malachi-omarchy with pacman's version.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

PKG="malachi-omarchy"
TEMPLATE="packaging/omarchy/PKGBUILD.in"
CMAKE_BUILD="$ROOT/build/omarchy/cmake"
STAGE="$ROOT/build/omarchy/stage"
WORK="$ROOT/build/omarchy/pkg"

for tool in makepkg pacman ldd readelf cmake go; do
    if ! command -v "$tool" >/dev/null; then
        echo "$tool is missing; install base-devel, go and cmake" >&2
        exit 1
    fi
done
if [[ "$(id -u)" == 0 ]]; then
    echo "makepkg does not run as root; build as an ordinary user" >&2
    exit 1
fi

# The version pacman sees. pkgver may not contain a hyphen, so `git
# describe` between tags ("0.1.0-34-g0fa6575") becomes the usual VCS form
# "0.1.0.r34.g0fa6575", which vercmp sorts after the tag it follows; a
# "-dirty" suffix becomes ".dirty".
VERSION="$(cat .version 2>/dev/null || git describe --tags --always --dirty | sed 's/^v//')"
PKGVER="$(sed -E 's/-([0-9]+)-g/.r\1.g/; s/-/./g' <<<"$VERSION")"
ARCH="$(uname -m)"
case "$ARCH" in
    x86_64) FILE_ARCH=x64 ;;
    aarch64) FILE_ARCH=arm64 ;;
    *) FILE_ARCH="$ARCH" ;;
esac
# The daemon of the package checks for updates of this package
# (docs/services.md §2.3); the Makefile reads UPDATE_CHANNEL.
case "$FILE_ARCH" in
    x64 | arm64) export UPDATE_CHANNEL="linux-omarchy-$FILE_ARCH" ;;
esac
FILE="Malachi-Mail-${VERSION}-linux-${FILE_ARCH}-omarchy.pkg.tar.zst"

rm -rf "$STAGE" "$WORK"

# The daemon and the bridge, with the version and the update channel.
make VERSION="$VERSION" backend mcp
install -Dm755 build/malachid "$STAGE/usr/bin/malachid"
install -Dm755 build/malachi-mcp "$STAGE/usr/bin/malachi-mcp"

# The app without its tests, installed as the CMake project installs it:
# the binary, the desktop entry, the icon, the catalogs and its licences.
cmake -S omarchy -B "$CMAKE_BUILD" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DMALACHI_VERSION="$VERSION" -DMALACHI_OMARCHY_TESTS=OFF
cmake --build "$CMAKE_BUILD" --target malachi-omarchy -j"$(nproc)"
DESTDIR="$STAGE" cmake --install "$CMAKE_BUILD"

# The licences of the daemon and the bridge beside the app's.
LICENSEDIR="$STAGE/usr/share/licenses/$PKG"
install -Dm644 backend/LICENSE "$LICENSEDIR/LICENSE-backend"
install -Dm644 LICENSING.md "$LICENSEDIR/LICENSING.md"
install -Dm644 THIRD-PARTY-NOTICES.md "$LICENSEDIR/THIRD-PARTY-NOTICES.md"

# The runtime dependencies are the packages owning the libraries the
# binaries link, the counterpart of dpkg-shlibdeps and rpm's ELF scan.
# Only the direct ones (the NEEDED entries of each binary, resolved to a
# path by ldd): ldd alone lists the whole tree, which Qt pulls in itself
# and namcap flags as not needed. glibc stays in the list, as the Arch
# packaging guidelines ask.
mkdir -p "$WORK"
DEPENDS="$(
    for bin in "$STAGE"/usr/bin/*; do
        readelf -d "$bin" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' > "$WORK/needed"
        ldd "$bin" | awk 'NR == FNR { need[$1] = 1; next } ($1 in need) && $3 ~ "^/" { print $3 }' \
            "$WORK/needed" -
    done | sort -u | xargs -r pacman -Qqo | sort -u | sed "s/.*/'&'/" | paste -sd' ' -
)"
rm -f "$WORK/needed"
if [[ -z "$DEPENDS" ]]; then
    echo "found no library dependencies of the binaries" >&2
    exit 1
fi

# Filled in with bash substitution rather than sed, as the rpm spec: the
# staging path is arbitrary text (see scripts/build-deb.sh).
PKGBUILD="$(cat "$TEMPLATE")"
PKGBUILD="${PKGBUILD//@PKGVER@/$PKGVER}"
PKGBUILD="${PKGBUILD//@ARCH@/$ARCH}"
PKGBUILD="${PKGBUILD//@STAGE@/$STAGE}"
PKGBUILD="${PKGBUILD//@DEPENDS@/$DEPENDS}"
printf '%s\n' "$PKGBUILD" > "$WORK/PKGBUILD"

# PKGEXT, PKGDEST and PACKAGER on the command line, not in makepkg.conf:
# the file, its place and the name in the package are this script's
# business, whatever the machine (or the image it runs in) is set up with.
(cd "$WORK" && PKGDEST="$WORK" PKGEXT=.pkg.tar.zst PACKAGER="Malachi Mail" \
    makepkg --force --nodeps --noconfirm)

OUT="$ROOT/build/$FILE"
mv "$WORK/$PKG-$PKGVER-1-$ARCH.pkg.tar.zst" "$OUT"
pacman -Qip "$OUT"
pacman -Qlp "$OUT"
echo "built $OUT"
