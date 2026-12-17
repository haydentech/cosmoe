<p align="center">
     <img src="https://cosmoe.org/assets/img/cosmoe_desktop.png" alt="Cosmoe Logo" />
</p>

Welcome to Cosmoe!
https://www.cosmoe.org

Questions?  Suggestions?  Want to contribute?
[Join our Discord!](https://discord.gg/9ggmcsJaW)

WHAT IS COSMOE
--------------
Cosmoe is a C++ library that allows developers to build rich, easy-to-code apps using
the elegant BeOS API.  You can target Linux (both X11 & Wayland), MacOS, Windows, and
Haiku with one codebase.  Proof-of-concept code exists for compiling on BSD.  When
targeting MacOS, you can choose a Mac-native menubar or Cosmoe-native in-window menus
with a simple compile-time flag.

Cosmoe descends from the Haiku operating system, which itself is an open-source
re-implementation of BeOS.  Whereas Haiku is a standalone operating system, Cosmoe
is a class library that runs on all major operating systems and windowing engines.

This project is beta-level software, but is rapidly approaching maturity.
Come join in the project and make it great!


PREREQUISITES
-------------
Your system must have the following installed:

**Required:**
 - gcc or clang compilers
 - meson and ninja
 - bison and flex
 - libpng, libicu, libfreetype, libpango, libfontconfig, libglib development headers/libraries
 - For Linux: libwayland, libpixman, libxkbcommon, libxkbcommon-x11 and associated headers

**Optional, but recommended (for image format support):**
 - libjpeg (Linux) or jpeg-turbo (Mac)
 - libwebp
 - libtiff
 - libraw
 - libicns
 - If these are not installed, the jpeg, webp, tiff, raw, or icns image translators won't be available

Cosmoe has been compiled and successfully tested under the following operating systems:
 - Ubuntu 24.04 and 26.04
 - Arch Linux
 - Fedora Core 40 through 44
 - macOS 14, 15 and 27.2.1 (Apple silicon)
 - WINE 9.0
 - Windows 11

### Linux Prerequisites

On Ubuntu/Debian systems, all prerequisites can be installed with:

```bash
sudo apt install gcc g++ flex bison libpng-dev libjpeg-dev libwebp-dev libtiff-dev libraw-dev libicns-dev libicu-dev libfreetype6-dev libpango1.0-dev libpixman-1-dev libxkbcommon-dev libwayland-dev pkg-config meson libxkbcommon-x11-dev libxcursor-dev libxrandr-dev libfuse3-dev libx11-xcb-dev
```

Under Fedora/Redhat, all prerequisites can be installed with:

```bash
sudo dnf install gcc g++ flex bison libpng-devel libjpeg-devel libwebp-devel libtiff-devel libraw-devel libicns-devel libicu-devel freetype-devel pango-devel libxkbcommon-devel wayland-devel meson libxkbcommon-x11-devel libXcursor-devel libXrandr-devel fuse3-devel libX11-devel
```

Under Arch Linux, all prerequisites can be installed with:
```bash
sudo pacman -S python meson pkg-config libwebp libtiff libraw libicns gcc binutils make flex bison
```

### macOS Prerequisites

<p align="center">
     <img src="https://cosmoe.org/assets/img/cosmoe_mac.png" alt="Mac running several Cosmoe-based apps" />
</p>

On macOS, install prerequisites using [Homebrew](https://brew.sh/):

```bash
# Install Xcode Command Line Tools (if not already installed)
xcode-select --install

# Install Homebrew (if not already installed)
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# Install build dependencies
brew install meson ninja pkg-config bison flex cairo pango libpng jpeg-turbo webp icu4c freetype fontconfig glib
```

### Windows Prerequisites

<p align="center">
     <img src="https://cosmoe.org/assets/img/CosmoeWindows.png" alt="Windows PC running several Cosmoe-based apps" />
</p>

The Windows version is cross-compiled on Linux or WSL, and the resulting binaries can
run in Windows or WINE.

In WSL, install prerequisites and link python

```bash
sudo apt install automake autoconf libtool ruby unzip lzip gperf autopoint 7zip intltool libtool-bin python3-mako libssl-dev libpcre2-dev
sudo ln -s /usr/bin/python3 /usr/local/bin/python
```



LINUX BUILD
-----------
Cosmoe is built and installed with a standard...
```bash
make
make install
``` 

The build objects are placed in "builddir" if you need them.

Programs are installed to `/usr/local/bin`.


MAC BUILD
---------

Run `make` to build directly in the checkout, including on case-insensitive APFS.
Use `make install` to install Cosmoe. Meson generates
a Clang header overlay in `builddir` to distinguish Cosmoe's `String.h` from the SDK's
`string.h` and other headers that differ only by case. To change the install prefix,
run `make configure PREFIX="$HOME/.local"` before building.

Run `make test` to check the library, Cocoa backend loading, shared areas, FIFO
semaphores and image enumeration. In a logged-in desktop session, run
`builddir/src/tests/macos_window_test` to draw a window and exit after its first redraw.
See [Unit testing](UNIT_TESTING.md) to run the kit and kernel suites.

By default, command-line programs go to `/usr/local/bin`, graphical apps to
`/usr/local/Applications` and fonts to `~/Library/Fonts/Cosmoe`. To inspect the bundles
without installing them on the system, run `DESTDIR="$PWD/builddir/stage" make install`.
Staged installs leave the user font directory untouched.


WINDOWS BUILD
-------------

The Windows build is cross-compiled in WSL or Linux.

```bash
make windows-mingw
```

On Windows, apps are not installed yet, and the exe's and dll's are collected
into the win-test-mingw folder after building.


RUNNING COSMOE APPS
-------------------
Apps may be started from the commandline or double-clicked in your desktop environment.

Several sample Cosmoe apps are built by this distribution, including:
- Showcase
- AboutSystem
- Terminal
- StyledEdit
- Mandelbrot
- Network
- GLTeapot
- FontDemo
- Gradients
- Deskbar
- Clock
- Pulse
- ShowImage
- DeskCalc
- Pairs
- DriveUsage
- CharacterMap
- Icon-O-Matic
- Sudoku
- Tracker

Note that not all of them work perfectly at the moment.  I've listed them roughly
in the order of their stability and conformance to their behavior on Haiku.
Showcase (formerly Guido) is my testbed for implementing new BeOS API
functionality, so it's by far the best example of what Cosmoe can accomplish
as a UI library.

You can even test out Cosmoe as a complete desktop (as shown in the image at the
top)...  This will run Cosmoe desktop in a window.  Make sure you have labwc
installed, then run ./start_cosmoe_desktop.sh

To use Cosmoe as your desktop environment:
1. On your login screen, select/enter your user name
2. Select the gear icon
3. Select Cosmoe from the list of available desktop environments


PROBLEMS
--------
Cosmoe is a work in progress.  If Cosmoe fails to compile for you, or
an app crashes or displays incorrect behavior, please file an issue at gitlab.

Please see the TODO file for a list of issues and possible workarounds.


API DOCUMENTATION
-----------------
Since Cosmoe strives to conform to the Be API, the best API documentation to use is the
BeBook, available at several sites online.

https://www.haiku-os.org/legacy-docs/bebook


Acknowledgements
----------------
Thank you to the Haiku team for their work over the years that helped make this possible.
Cosmoe apps compile and run on Haiku too!

<p align="center">
     <img src="https://cosmoe.org/assets/img/ShowcaseHaiku.png" alt="Showcase app on Haiku" />
</p>