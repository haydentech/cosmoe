COMPILING COSMOE
================
This file explains how to install the prerequisites and build Cosmoe on each
platform.  See [README.md](README.md) for an overview of the project.

Cosmoe has been compiled and successfully tested under the following operating systems:
 - Ubuntu 24.04 and 26.04
 - Arch Linux
 - Fedora Core 40 through 44
 - macOS 14 through 27
 - WINE 9.0
 - Windows 11
 - FreeBSD 14.4

COMMON PREREQUISITES
--------------------
Your system must have the following installed:

**Required:**
 - gcc or clang compilers
 - meson and ninja
 - bison and flex
 - libpng, libicu, libfreetype, libpango, libfontconfig, libglib development headers/libraries
 - For Linux or FreeBSD: libwayland, libpixman, libxkbcommon, libxkbcommon-x11 and associated headers
 - For FreeBSD: gmake

**Optional, but recommended for expanded image translator support:**
 - libjpeg (Linux) or jpeg-turbo (Mac)
 - libwebp
 - libtiff
 - libraw
 - libicns
 - If these are not installed, the jpeg, webp, tiff, raw, or icns image translators won't be available


LINUX
-----

### Linux Prerequisites

On Ubuntu/Debian systems, install prerequisites with:

```bash
sudo apt install gcc g++ flex bison libpng-dev libjpeg-dev libwebp-dev libtiff-dev libraw-dev libicns-dev libicu-dev libfreetype6-dev libpango1.0-dev libpixman-1-dev libxkbcommon-dev libwayland-dev pkg-config meson libxkbcommon-x11-dev libxcursor-dev libxrandr-dev libfuse3-dev libx11-xcb-dev
```

Under Fedora/Redhat, install prerequisites with:

```bash
sudo dnf install gcc g++ flex bison libpng-devel libjpeg-devel libwebp-devel libtiff-devel libraw-devel libicns-devel libicu-devel freetype-devel pango-devel libxkbcommon-devel wayland-devel meson libxkbcommon-x11-devel libXcursor-devel libXrandr-devel fuse3-devel libX11-devel
```

Under Arch Linux, install prerequisites with:
```bash
sudo pacman -S python meson pkg-config libwebp libtiff libraw libicns gcc binutils make flex bison
```

### Linux Build
Cosmoe is built and installed with a standard...
```bash
make
make install
```

The build objects are placed in "builddir" if you need them.

Programs are installed to `/usr/local/bin`.


MACOS
-----

<p align="center">
     <img src="https://cosmoe.org/assets/img/cosmoe_mac.png" alt="Mac running several Cosmoe-based apps" />
</p>

### macOS Prerequisites

On macOS, install prerequisites using [Homebrew](https://brew.sh/):

```bash
# Install Xcode Command Line Tools (if not already installed)
xcode-select --install

# Install Homebrew (if not already installed)
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# Install build dependencies
brew install meson ninja pkg-config cairo pango libpng jpeg-turbo webp icu4c freetype fontconfig glib
```

### macOS Build
The Mac build and install is also performed with ```make``` and ```make install```.

Since the build requires a case-sensitive volume, ```make``` creates a suitable disk image and
does the compilation there.  You may notice this volume mounted in the Finder.

Command-line programs are installed to `/usr/local/bin` and graphical programs are installed to
`/usr/local/Applications`.  Fonts are installed to `~/Library/Fonts/Cosmoe`.


BSD
---

<p align="center">
     <img src="https://cosmoe.org/assets/img/cosmoe_freebsd.png" alt="Cosmoe desktop running on FreeBSD 14.4" />
</p>

### BSD Prerequisites

Under FreeBSD 14.4, prerequisites can be installed with:

```sh
sudo pkg install gcc bison labwc bzip2 libxkbcommon icu cairo pango pkgconf gmake meson \
	ninja git png jpeg-turbo tiff libraw freetype2 fontconfig glib libepoll-shim \
	wayland pixman xorgproto libX11 libXext libXrender libXfixes libXcursor libxcb \
	libzip fusefs-libs3 expat webp
```

### BSD Build
The BSD build and install is performed with ```gmake``` and ```gmake install```.
By default, it is installed to /usr/local so that it doesn't collide with BSD's own libbe.so.


WINDOWS
-------

<p align="center">
     <img src="https://cosmoe.org/assets/img/CosmoeWindows.png" alt="Windows PC running several Cosmoe-based apps" />
</p>

### Windows Prerequisites

The Windows version is cross-compiled on Linux or WSL, and the resulting binaries can
run in Windows or WINE.

In WSL, install prerequisites and link python

```bash
sudo apt install automake autoconf libtool ruby unzip lzip gperf autopoint 7zip intltool libtool-bin python3-mako libssl-dev libpcre2-dev
sudo ln -s /usr/bin/python3 /usr/local/bin/python
```

### Windows Build

The Windows build is cross-compiled in WSL or Linux.

```bash
make windows-mingw
```

On Windows, apps are not installed yet, and the exe's and dll's are collected
into the win-test-mingw folder after building.

To build an app that uses the makefile-engine for Windows, run this in the app's
directory:

```bash
make windows
```

That cross-builds the app with MinGW-w64, the same way `make windows`
cross-builds Cosmoe itself, and leaves the executable in an
`objects.windows-*` directory.  A Windows build installs nothing, so first
stage the Windows development tree (headers, import libraries and the
makefile-engine) from the Cosmoe directory:

```bash
make windows-mingw-sdk
```

and point the app build at it:

```bash
make windows \
    COSMOE_INSTALL_ROOT=/path/to/cosmoe/sdk-windows/usr/local \
    COSMOE_WINDOWS_CROSS_FILE=/path/to/cosmoe/cross-mingw.ini
```

The cross file is the same one the Cosmoe build uses; without it,
`WINDOWS_CROSS_PREFIX` (default `x86_64-w64-mingw32-`) selects the toolchain.
`COSMOE_WINDOWS_INCLUDE_ROOT` and `COSMOE_WINDOWS_LIB_ROOT` override the
headers and import libraries separately.  DLLs must sit next to the generated
`.exe` or be on `PATH` when it runs.
