ifeq ($(shell id -u),0)
ifeq ($(filter deb rpm,$(MAKECMDGOALS)),)
$(error Do not run this Makefile as root. Meson will request elevated privileges if needed.)
endif
endif

# Detect operating system
UNAME_S := $(shell uname -s)

# Detect if we're on macOS
ifeq ($(UNAME_S),Darwin)
    USE_BUILD_SCRIPT := yes
    BUILD_SCRIPT := ./build-on-mac.sh
else
    USE_BUILD_SCRIPT := no
endif

# Detect if we're cross-compiling for Windows from WSL
# Check if /mnt/c exists (WSL) and if windows-cross.txt exists
# On Linux, however, you must explicitly use "make windows" to cross build for Windows
ifeq ($(shell test -d /mnt/c && echo yes),yes)
    BUILDDIR := builddir-windows
    CROSS_FILE := --cross-file cross-mxe.ini
else
    BUILDDIR := builddir
    CROSS_FILE :=
endif

# Debian package staging build. This deliberately uses a separate build directory
# and DESTDIR so no project files are installed into the live system.
DEB_BUILDDIR := builddir-deb
DEB_DESTDIR := $(CURDIR)/debian/tmp
DEB_MULTIARCH := $(shell dpkg-architecture -qDEB_HOST_MULTIARCH)
RPM_TOPDIR := $(CURDIR)/rpm/build
RPM_SPEC := $(CURDIR)/rpm/cosmoe.spec
RPM_VERSION := $(shell sed -nE "s/^\s*version:\s*'([^']+)'.*/\1/p" meson.build)


ifeq ($(USE_BUILD_SCRIPT),yes)
build:
	$(BUILD_SCRIPT)

configure:
	@echo "Configuration is handled automatically by $(BUILD_SCRIPT)"

install:
	$(BUILD_SCRIPT) install

clean:
	$(BUILD_SCRIPT) clean

distclean:
	$(BUILD_SCRIPT) distclean
else
build: configure
	ninja -C $(BUILDDIR)

configure:
	$(PKG_CONFIG_SETUP) meson setup $(CROSS_FILE) $(BUILDDIR) --reconfigure

install: configure
	ninja -C $(BUILDDIR) install

clean:
	rm -rf $(BUILDDIR)
	rm -rf $(DEB_BUILDDIR) $(DEB_DESTDIR)
	rm -rf $(RPM_TOPDIR) rpm/packages

distclean: clean
	@echo "Distclean complete (builddir removed)"
endif

ifeq ($(COSMOE_DEBIAN_RULES),1)
deb:
	rm -rf $(DEB_BUILDDIR) $(DEB_DESTDIR)
	meson setup $(DEB_BUILDDIR) --prefix=/usr --libdir=lib/$(DEB_MULTIARCH) \
		-Denable_unit_test_compile=false
	ninja -C $(DEB_BUILDDIR)
	DESTDIR=$(DEB_DESTDIR) ninja -C $(DEB_BUILDDIR) install
else
deb:
	rm -rf debian/packages
	saved=$$(mktemp); \
	cp debian/changelog "$$saved"; \
	restore() { cp "$$saved" debian/changelog; rm -f "$$saved"; }; \
	trap restore EXIT; \
	date_rev=$$(date +%Y%m%d); \
	pkg_rev=$$(sed -nE '1s/^cosmoe \([^)]*-([0-9]+)\) .*/\1/p' debian/changelog); \
	test -n "$$pkg_rev" || { echo "debian/changelog has no integer revision to stamp" >&2; exit 1; }; \
	sed -E -i "1s/^(cosmoe \\([^)]*-)([0-9]+)(\\) .*)$$/\\1\\2.$$date_rev\\3/" debian/changelog; \
	grep -Eq "^cosmoe \\([^)]*-$$pkg_rev.$$date_rev\\) " debian/changelog \
		|| { echo "Failed to stamp Debian package revision" >&2; exit 1; }; \
	dpkg-buildpackage -us -uc -b; \
	mkdir -p debian/packages; \
	mv ../cosmoe*.deb debian/packages/
endif

rpm:
	@command -v rpmbuild >/dev/null 2>&1 || { \
		echo "rpmbuild is required; run this target on Fedora or install rpm-build." >&2; \
		exit 1; \
	}
	test -n "$(RPM_VERSION)" || { echo "Could not determine the Meson project version." >&2; exit 1; }
	rm -rf $(RPM_TOPDIR) rpm/packages
	mkdir -p $(RPM_TOPDIR)/BUILD $(RPM_TOPDIR)/BUILDROOT $(RPM_TOPDIR)/RPMS \
		$(RPM_TOPDIR)/SOURCES rpm/packages
	tar --exclude-vcs --exclude-vcs-ignores --exclude='src/apps/chart' \
		--create \
		--transform 's,^,cosmoe-$(RPM_VERSION)/,' \
		--file=$(RPM_TOPDIR)/SOURCES/cosmoe-$(RPM_VERSION).tar .
	tar --append --dereference \
		--transform 's,^,cosmoe-$(RPM_VERSION)/,' \
		--file=$(RPM_TOPDIR)/SOURCES/cosmoe-$(RPM_VERSION).tar src/apps/chart
	gzip -n $(RPM_TOPDIR)/SOURCES/cosmoe-$(RPM_VERSION).tar
	rpmbuild -bb $(RPM_SPEC) \
		--define "_topdir $(RPM_TOPDIR)" \
		--define "_sourcedir $(RPM_TOPDIR)/SOURCES" \
		--define "_rpmdir $(CURDIR)/rpm/packages"

# Build a NoCloud seed ISO for a minimal Ubuntu Cosmoe test installation.
# The image script stages only the runtime packages produced by `make deb`.
image: deb
	@hash="$${COSMOE_PASSWORD_HASH:-}"; \
	if [ -z "$$hash" ]; then \
		command -v openssl >/dev/null 2>&1 || { \
			echo "openssl is required to generate the development image password hash." >&2; \
			exit 1; \
		}; \
		hash="$$(openssl passwd -6 cosmoe)"; \
	fi; \
	COSMOE_PASSWORD_HASH="$$hash" bash image/build-seed.sh

# Windows cross-compilation using MXE on Linux or WSL.
windows:
	@echo "Configuring for Windows cross-compilation using MXE..."
	meson setup --cross-file cross-mxe.ini $(BUILDDIR)-windows --reconfigure
	@echo "Building Windows binaries..."
	ninja -C $(BUILDDIR)-windows
	@echo ""
	@echo "Windows build complete! Build artifacts are in $(BUILDDIR)-windows/"
	./collect-windows-binaries.sh
	@echo "Windows apps and libraries collected into win-test/ directory"

windows-clean:
	rm -rf $(BUILDDIR)-windows
	rm -rf win-test
	@echo "Windows build directory and win-test directory removed"

# Windows cross-compilation using a distribution-provided MinGW-w64 toolchain.
# bootstrap-mingw-toolchain.py downloads Fedora's mingw64-* packages and unpacks
# them into $(WINDOWS_MINGW_TOOLCHAIN), so unlike "windows" this needs no local
# MXE tree and no root. It keeps its own build and collection directories so the
# two toolchains' runtime DLLs never mix. Point WINDOWS_MINGW_CROSS_FILE at a
# cross file to use a toolchain that is already installed instead.
WINDOWS_MINGW_BUILDDIR := builddir-windows-mingw
WINDOWS_MINGW_TOOLCHAIN := mingw64-toolchain
WINDOWS_MINGW_CROSS_FILE ?= $(WINDOWS_MINGW_TOOLCHAIN)/cross-mingw.ini
WINDOWS_MINGW_OUTPUT := win-test-mingw
WINDOWS_MINGW_BOOTSTRAP_ARGS ?=

windows-mingw:
	@if [ "$(origin WINDOWS_MINGW_CROSS_FILE)" = "file" ]; then \
		echo "Preparing the MinGW-w64 toolchain..."; \
		./bootstrap-mingw-toolchain.py $(WINDOWS_MINGW_TOOLCHAIN) $(WINDOWS_MINGW_BOOTSTRAP_ARGS) || exit 1; \
	fi
	@if [ -f $(WINDOWS_MINGW_BUILDDIR)/build.ninja ] && [ "$(WINDOWS_MINGW_CROSS_FILE)" -nt $(WINDOWS_MINGW_BUILDDIR)/build.ninja ]; then \
		echo "Cross file is newer than $(WINDOWS_MINGW_BUILDDIR); reconfiguring from scratch"; \
		rm -rf $(WINDOWS_MINGW_BUILDDIR); \
	fi
	@echo "Configuring for Windows cross-compilation using MinGW-w64..."
	meson setup --cross-file $(WINDOWS_MINGW_CROSS_FILE) $(WINDOWS_MINGW_BUILDDIR) --reconfigure
	@echo "Building Windows binaries..."
	ninja -C $(WINDOWS_MINGW_BUILDDIR)
	@echo ""
	@echo "Windows build complete! Build artifacts are in $(WINDOWS_MINGW_BUILDDIR)/"
	./collect-windows-binaries.sh $(WINDOWS_MINGW_BUILDDIR) $(WINDOWS_MINGW_CROSS_FILE) $(WINDOWS_MINGW_OUTPUT)
	@echo "Windows apps and libraries collected into $(WINDOWS_MINGW_OUTPUT)/ directory"

windows-mingw-clean:
	rm -rf $(WINDOWS_MINGW_BUILDDIR)
	rm -rf $(WINDOWS_MINGW_OUTPUT)
	@echo "MinGW build directory and $(WINDOWS_MINGW_OUTPUT) directory removed"

# Stage a Windows development tree (headers, import libraries and the
# makefile-engine) so apps in other directories can be cross-built with their
# own `make windows`.  Meson's install step is enough: none of it runs on the
# target.
WINDOWS_SDK_DIR := sdk-windows

windows-mingw-sdk: windows-mingw
	rm -rf $(CURDIR)/$(WINDOWS_SDK_DIR)
	DESTDIR=$(CURDIR)/$(WINDOWS_SDK_DIR) meson install -C $(WINDOWS_MINGW_BUILDDIR) --no-rebuild
	@echo "Windows development tree staged in $(WINDOWS_SDK_DIR)/usr/local"
	@echo "Cross-build an app with: make windows COSMOE_INSTALL_ROOT=$(CURDIR)/$(WINDOWS_SDK_DIR)/usr/local COSMOE_WINDOWS_CROSS_FILE=$(CURDIR)/$(WINDOWS_MINGW_CROSS_FILE)"

windows-mingw-sdk-clean:
	rm -rf $(WINDOWS_SDK_DIR)

.PHONY: build configure install clean distclean deb rpm image windows windows-clean \
	windows-mingw windows-mingw-clean windows-mingw-sdk windows-mingw-sdk-clean