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
the elegant BeOS API.  You can target Linux (both X11 & Wayland), MacOS, Windows,
FreeBSD (both X11 & Wayland), and Haiku with one codebase.  When targeting MacOS or
Windows, you get OS-native menus (which you can opt out of easily, if you so choose).

Cosmoe descends from the Haiku operating system, which itself is an open-source
re-implementation of BeOS.  Whereas Haiku is a standalone operating system, Cosmoe
is a class library that runs on all major operating systems and windowing engines.

This project is beta-level software, but is rapidly approaching maturity.
Come join in the project and make it great!

BUILDING COSMOE
---------------
See [COMPILING.md](COMPILING.md) for the prerequisites and build instructions for
Linux, macOS, BSD, and Windows.

INSTALLING COSMOE
---------------
See [INSTALLING.md](INSTALLING.md) for instruction on how to install Cosmoe .deb or
.rpm packages.  For systems other than Ubuntu and Fedora, Cosmoe must be built from
source.

RUNNING COSMOE APPS
-------------------
Cosmoe apps may be started from the commandline or double-clicked in your desktop
environment.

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

in the order of their stability and conformance to their behavior on Haiku.
Showcase is our testbed for implementing BeOS API functionality, so it's by far
the best example of what Cosmoe can accomplish as a UI library.

RUNNING COSMOE DESKTOP
----------------------
Cosmoe provides a complete desktop environment on Linux and FreeBSD.

To use Cosmoe as your desktop environment:
1. On your login screen, select/enter your user name
2. Select the gear icon
3. Select Cosmoe from the list of available desktop environments

To quickly test Cosmoe desktop from your existing enviroment, but launching it
in a window, run start_cosmoe_desktop.sh


PROBLEMS
--------
Cosmoe is a work in progress.  If Cosmoe fails to compile for you, or
an app crashes or displays incorrect behavior, please [file an issue](https://github.com/haydentech/cosmoe/issues).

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
