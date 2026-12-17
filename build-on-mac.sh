#!/bin/bash
# Build directly in the checkout, including on case-insensitive APFS.
set -eu
cd "$(dirname "$0")"
case ${1:-build} in
    clean|distclean) rm -rf builddir; exit ;;
    build|configure|install|test) ;;
    *) echo "usage: $0 [build|configure|test|install|clean|distclean]" >&2; exit 2 ;;
esac

if command -v brew >/dev/null; then
    opt="$(brew --prefix)/opt"
    export PATH="$opt/bison/bin:$opt/flex/bin:$PATH"
    export PKG_CONFIG_PATH="$opt/icu4c/lib/pkgconfig:$opt/jpeg-turbo/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
fi

if [[ ! -f builddir/build.ninja || ${1:-} == configure ]]; then
    meson setup --reconfigure builddir --prefix="${PREFIX:-/usr/local}"
fi
case ${1:-build} in
    configure) ;;
    install) meson install -C builddir ;;
    test) meson test -C builddir --print-errorlogs ;;
    build) meson compile -C builddir ;;
esac
