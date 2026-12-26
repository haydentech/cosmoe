project('cosmoe',
	['c', 'cpp'],
	version: '0.9.0',
	license: 'MIT',
	meson_version: '>=1.1.0',
	default_options: ['cpp_std=c++17']
)

version_cosmoe = meson.project_version()

dir_prefix = get_option('prefix')
dir_bin = dir_prefix / get_option('bindir')
dir_data = dir_prefix / get_option('datadir')
dir_lib = dir_prefix / get_option('libdir')
dir_include = dir_prefix / get_option('includedir')
dir_sysconf = get_option('sysconfdir').startswith('/') ? get_option('sysconfdir') : dir_prefix / get_option('sysconfdir')
dir_localstate = get_option('localstatedir').startswith('/') ? get_option('localstatedir') : dir_prefix / get_option('localstatedir')
dir_cosmoe_data = dir_data / 'cosmoe'

# Platform detection
# When cross-compiling, check target_machine, otherwise use host_machine
build_system = meson.is_cross_build() ? target_machine.system() : host_machine.system()
is_linux = build_system == 'linux'
is_darwin = build_system == 'darwin'
bsd_systems = ['freebsd', 'netbsd', 'openbsd', 'dragonfly']
is_bsd = bsd_systems.contains(build_system)
# MSYS2 reports system as 'msys', 'cygwin', or similar - treat as Windows
is_windows = build_system == 'windows' or build_system.startswith('msys') or build_system == 'cygwin'
# ELF platforms that share the POSIX/X11 build path with Linux
is_elf = is_linux or is_bsd

# FreeBSD base system has its own libbe.so (the boot environment library)
# in /usr/lib. The runtime linker searches /usr/lib before /usr/local/lib,
# so installed Cosmoe binaries must record the install library directory in
# DT_RUNPATH.  Use install_rpath for this: Meson treats third-party library
# directories such as /usr/local/lib as build rpaths and removes them again
# during install, which also removes an rpath that came from link_args.
bsd_install_rpath = is_bsd ? dir_lib : ''

# Host platform define, matching Haiku's HOST_DEFINES behavior.
host_platform_defines = []
if is_linux
	host_platform_defines += '-DHAIKU_HOST_PLATFORM_LINUX'
elif is_darwin
	host_platform_defines += '-DHAIKU_HOST_PLATFORM_DARWIN'
elif is_bsd
	host_platform_defines += '-DHAIKU_HOST_PLATFORM_BSD'
endif

# Add Objective-C/C++ support on macOS for Cocoa backend
if is_darwin
	add_languages('objc', 'objcpp', required: true)
endif

# Backend selection based on platform
# On Linux: Build X11 and optionally Wayland
# On macOS: Build only Cocoa backend
# On Windows: Build only Windows backend
if is_windows
	windows_enabled = true
	cocoa_enabled = false
	wayland_enabled = false
	x11_enabled = false
	message('Windows detected: Building Windows backend only')
elif is_darwin
	windows_enabled = false
	cocoa_enabled = true
	wayland_enabled = false
	x11_enabled = false
	message('macOS detected: Building Cocoa backend only')
elif is_bsd
	windows_enabled = false
	cocoa_enabled = false
	wayland_enabled = get_option('enable_wayland_backend')
	x11_enabled = get_option('enable_x11_backend')
	if wayland_enabled and x11_enabled
		message('BSD detected (' + build_system + '): Building X11 and Wayland backends')
	elif wayland_enabled
		message('BSD detected (' + build_system + '): Building Wayland backend only')
	elif x11_enabled
		message('BSD detected (' + build_system + '): Building X11 backend only')
	else
		warning('BSD detected (' + build_system + ') but the X11 and Wayland backends are disabled')
	endif
else
	windows_enabled = false
	cocoa_enabled = false
	wayland_enabled = get_option('enable_wayland_backend')
	x11_enabled = get_option('enable_x11_backend')

	if (wayland_enabled and not x11_enabled)
		message('Linux detected: Building Wayland backend only')
	elif (x11_enabled and not wayland_enabled)
		message('Linux detected: Building X11 backend only')
	else
		message('Linux detected: Building X11 and Wayland backends')
	endif
endif

unit_tests_enabled = get_option('enable_unit_test_compile')

# Initialize windres to disabler (will be replaced if on Windows)
windres = disabler()

# When cross-compiling to Windows, the .ico files that get embedded in the
# executables are turned into resource objects by windres.
if is_windows
	windres = find_program('windres', required: true)
	message('Found windres tool: ' + windres.full_path())
endif

cc = meson.get_compiler('c')
c_args = cc.get_supported_arguments(
	'-Wall',
	'-Wpointer-arith',
	'-Wcast-align',
	'-Wsign-compare',
	'-Wno-multichar',
	'-Wno-unused-const-variable',
	'-fPIC',
)
add_project_arguments(c_args, language: 'c')


cpp = meson.get_compiler('cpp')
cpp_args = cpp.get_supported_arguments(
	'-Woverloaded-virtual',
	'-Wno-ctor-dtor-privacy',
	'-Wno-unused-private-field',
	'-Wno-vla-cxx-extension',
	'-fexceptions',
)
# Disable non-virtual-dtor warning on Windows due to Windows SDK headers
if not is_windows
	cpp_args += cpp.get_supported_arguments('-Wnon-virtual-dtor')
endif
add_project_arguments([c_args, cpp_args], language: 'cpp')

# Command that turns a .rsrc file into an ELF object with a .cosmoe_rsrc
# section. The helper uses the assembler's .incbin directive, so it works
# with GNU binutils and with BSD toolchains (clang/lld), which have no
# `ld -r -b binary`.
rsrc_embed_elf_script = meson.project_source_root() / 'data/embed-rsrc-elf.sh'
rsrc_embed_elf_cc = ' '.join(cc.cmd_array())
rsrc_object_command = ['sh', rsrc_embed_elf_script, rsrc_embed_elf_cc, '@INPUT@', '@OUTPUT@']

if meson.is_cross_build()
	build_cc = meson.get_compiler('c', native: true)
	build_cpp = meson.get_compiler('cpp', native: true)
	add_project_arguments(build_cc.get_supported_arguments('-Wno-multichar'),
		language: 'c', native: true)
	add_project_arguments(build_cpp.get_supported_arguments('-Wno-multichar'),
		language: 'cpp', native: true)
endif

# Apply host platform defines globally to all compiled languages.
if host_platform_defines.length() > 0
	add_project_arguments(host_platform_defines, language: ['c', 'cpp'])
endif

# On macOS, also set up Objective-C and Objective-C++ compiler args
if is_darwin
	objc = meson.get_compiler('objc')
	add_project_arguments(c_args, language: 'objc')
	
	objcpp = meson.get_compiler('objcpp')
	add_project_arguments([c_args, cpp_args], language: 'objcpp')

	if host_platform_defines.length() > 0
		add_project_arguments(host_platform_defines, language: ['objc', 'objcpp'])
	endif
	
	# Prevent duplicate -lc++ warnings: Objective-C++ automatically links libc++
	# Override the default link argument to avoid duplication
	add_project_link_arguments(['-Wl,-no_warn_duplicate_libraries'], language: ['c', 'cpp', 'objc', 'objcpp'])
	
	# Add rpath to find libraries in the installation prefix
	prefix = get_option('prefix')
	libdir = get_option('libdir')
	if not libdir.startswith('/')
		# libdir is relative to prefix
		full_libdir = prefix / libdir
	else
		# libdir is absolute
		full_libdir = libdir
	endif
	add_project_link_arguments(['-Wl,-rpath,' + full_libdir], language: ['c', 'cpp', 'objc', 'objcpp'])

	# Installs a built executable as a self-contained .app bundle: dylibs copied
	# into Contents/Frameworks, Info.plist, icon, and code signature. Shared by
	# every GUI app so the bundling logic lives in one place.
	macos_app_bundle_script = meson.project_source_root() / 'data/develop/macos-app-bundle.sh'
endif


# On Windows/MSYS2, ensure _WIN32 is defined for MinGW headers
if is_windows
	add_project_arguments(['-D_WIN32', '-DWIN32', '-DUNICODE', '-D_UNICODE'], language: 'c')
	add_project_arguments(['-D_WIN32', '-DWIN32', '-DUNICODE', '-D_UNICODE'], language: 'cpp')

	# Some MinGW toolchains (Fedora's mingw64-win-iconv, for one) declare iconv()
	# with a const input buffer instead of GNU libiconv's char**. win-iconv's
	# header honors ICONV_CONST for exactly this case, and GNU libiconv ignores
	# it, so defining it empty keeps one set of call sites working with both.
	add_project_arguments('-DICONV_CONST=', language: 'cpp')
endif


# On FreeBSD, iconv is part of libc. Other package include paths can make
# <iconv.h> resolve to the GNU libiconv port header, which renames iconv* to
# libiconv*. LIBICONV_PLUG makes that header expose the libc iconv names.
if build_system == 'freebsd'
	add_project_arguments('-DLIBICONV_PLUG', language: ['c', 'cpp'])
endif


public_inc_entries = [
	'build/config_headers',
	'headers',
	'headers/libs/agg',
	'headers/libs/icon',
	'headers/libs/mapm',
	# Wayland headers are included only when the Wayland backend is enabled
	# We'll append them to the list when wayland_enabled is true
	'headers/os/add-ons/registrar',
	'headers/os',
	'headers/os/opengl',
	'headers/os/be_apps/Tracker',
	'headers/os/interface',
	'headers/os/support',
	'headers/os/kernel',
	'headers/os/storage',
	'headers/os/app',
	'headers/os/device',
	'headers/os/locale',
	'headers/os/translation',
	'headers/os/drivers',
	'headers/os/game',
	'headers/os/media',
	'headers/os/package',
	'headers/os/add-ons/file_system',
	'headers/os/add-ons/network_settings',
	'headers/os/mail',
	'headers/os/net',
	'headers/private/app',
	'headers/private/shared',
	'headers/private/interface',
	'headers/private/locale',
	'headers/private/mount',
	'headers/private/preferences',
	'headers/private/storage',
	'headers/private/system',
	'headers/private/net',
	'headers/private/netservices',
	'headers/private/tracker',
	'headers/os/add-ons/graphics',
	'src/kits/interface/textview_support',
	'src/kits/interface/layouter',
	'src/kits/storage/disk_device',
	'src/kits/storage/disk_device/jobs',
	'src/kits/storage',		# For sniffer support
	'headers/libs/wayland/stubs',
	'headers/private',
	'headers/private/input',
	'headers/private/graphics',
	'headers/private/kernel',
	'headers/private/kernel/util',
	'headers/private/libroot',
	'headers/private/media',
	'headers/private/netservices2',
	'headers/private/support',
	'headers/private/print',
	'headers/private/textencoding',
	'headers/posix'
]
if wayland_enabled
	public_inc_entries += [
		'headers/libs/wayland',
		'headers/libs/wayland/shared',
		'headers/libs/wayland/protocol',
	]
endif

public_inc = include_directories(public_inc_entries)
common_inc = [ include_directories('.'), public_inc ]

tracker_inc = include_directories([
	'src/kits/tracker',
	'src/kits/tracker/infowindow',
	'headers/private/tracker',
])

icon_inc = include_directories([
	#  'src/libs/icon/shape',
	'src/libs/icon/flat_icon',
	'src/libs/icon/message',
	'src/libs/icon/generic',
	'src/libs/icon/style',
	'src/libs/icon/transformable',
	'src/libs/icon/transformer',
	'src/libs/icon',
])

agg_inc = include_directories([
	'headers/libs/agg',
])

config_h = configuration_data()

# The tools that run while building are compiled with the build machine's
# headers, so they need their own feature detection: a target without
# <sys/xattr.h> (Windows) would otherwise send Linux sources down the Windows
# path.  The build-machine answers are only needed when cross-compiling.
config_h_build = configuration_data()

# Kept as parallel lists rather than a list of dicts: Meson copies values on
# dict lookup, and the configuration objects here must be mutated in place.
config_headers = [config_h]
config_cpp_compilers = [cpp]
config_c_compilers = [cc]
if meson.is_cross_build()
	config_headers += [config_h_build]
	config_cpp_compilers += [meson.get_compiler('cpp', native: true)]
	config_c_compilers += [meson.get_compiler('c', native: true)]
endif

check_headers = [
	'dirent.h',
	'inttypes.h',
	'ndir.h',
	'stdint.h',
	'stdio.h',
	'stdlib.h',
	'strings.h',
	'string.h',
	'sys/dir.h',
	'sys/ndir.h',
	'sys/stat.h',
	'sys/types.h',
	'unistd.h',
	'sys/xattr.h',
	'sys/extattr.h'
]

foreach i : range(config_headers.length())
	foreach h : check_headers
		if config_cpp_compilers[i].has_header(h)
			config_headers[i].set('HAVE_' + h.underscorify().to_upper(), 1)
		endif
	endforeach
endforeach

optional_libc_funcs = [
	'strlcat',
	'strlcpy',
	'mkostemp',
	'strchrnul',
	'initgroups',
	'posix_fallocate',
	'memfd_create',
	'unreachable',
]

foreach i : range(config_headers.length())
	foreach func : optional_libc_funcs
		if config_c_compilers[i].has_function(func)
			config_headers[i].set('HAVE_' + func.to_upper(), 1)
		endif
	endforeach
endforeach

optional_builtins = {
	'builtin_clz': 'return __builtin_clz(1);',
	'builtin_bswap32': 'return __builtin_bswap32(0);',
	'builtin_popcount': 'return __builtin_popcount(0);',
}
foreach i : range(config_headers.length())
	foreach name, check : optional_builtins
		if config_c_compilers[i].links('int main(void) { @0@ }'.format(check), name: name)
			config_headers[i].set('HAVE_' + name.to_upper(), 1)
		endif
	endforeach
endforeach

foreach config : config_headers
	config.set('_GNU_SOURCE', '1')
	config.set('_ALL_SOURCE', '1')
	config.set('USE_RESIZE_POOL', '1')

	config.set_quoted('PACKAGE_STRING', 'cosmoe @0@'.format(version_cosmoe))
	config.set_quoted('PACKAGE_VERSION', version_cosmoe)
	config.set_quoted('VERSION', version_cosmoe)
	config.set_quoted('PACKAGE_URL', 'https://cosmoe.org')
	config.set_quoted('PACKAGE_BUGREPORT', 'https://gitlab.com/haydentech/cosmoe/-/issues')

	config.set_quoted('PREFIX', dir_prefix)
	config.set_quoted('BINDIR', dir_bin)
	config.set_quoted('DATADIR', dir_data)
	config.set_quoted('LIBDIR', dir_lib)
	config.set_quoted('INCLUDEDIR', dir_include)
	config.set_quoted('SYSCONFDIR', dir_sysconf)
	config.set_quoted('LOCALSTATEDIR', dir_localstate)
	config.set_quoted('COSMOE_DATADIR', dir_cosmoe_data)
endforeach

# Platform-specific dependencies
# xkbcommon is needed on ELF platforms (X11/Wayland)
if is_elf
	dep_xkbcommon = dependency('xkbcommon', version: '>= 0.3.0')
	if dep_xkbcommon.version().version_compare('>= 0.5.0')
		config_h.set('HAVE_XKBCOMMON_COMPOSE', '1')
	endif
	
	dep_wayland_client = dependency('wayland-client', version: '>= 1.22.0', required: wayland_enabled)
else
	# macOS/Windows - xkbcommon not needed, use disabler to make dependencies happy
	dep_xkbcommon = disabler()
	dep_wayland_client = disabler()
endif

# BSD systems need libepoll-shim for epoll, timerfd and eventfd.
if is_bsd and wayland_enabled
	dep_epoll_shim = dependency('epoll-shim', required: false)
	if not dep_epoll_shim.found()
		if not cc.has_header('sys/epoll.h')
			error('Wayland on BSD needs libepoll-shim. Install the libepoll-shim package.')
		endif
		dep_epoll_shim = declare_dependency()
	endif
else
	dep_epoll_shim = declare_dependency()
endif

if is_linux or (is_bsd and wayland_enabled)
	# pixman is only needed for the Wayland backend
	dep_pixman = dependency('pixman-1', version: '>= 0.25.2')
else
	dep_pixman = disabler()
endif

if not is_windows
	dep_libm = cc.find_library('m')
	# FreeBSD and DragonFly keep dlopen in libc; NetBSD and OpenBSD have libdl
	dep_libdl = cc.find_library('dl', required: not is_bsd)
else
	dep_libm = disabler()
	dep_libdl = disabler()
endif

# Thread dependency (winpthreads on Windows, pthread elsewhere)
dep_threads = dependency('threads')

dep_pango = dependency('pango')
dep_pangocairo = dependency('pangocairo')
dep_fontconfig = dependency('fontconfig')
dep_glib = dependency('glib-2.0', version: '>= 2.36')

# ICU dependency handling
if is_darwin
	# On macOS, ICU (icu4c) is keg-only in Homebrew
	# User must set PKG_CONFIG_PATH or we try to find it
	
	message('Looking for ICU on macOS...')
	message('If this fails, run: export PKG_CONFIG_PATH="/opt/homebrew/opt/icu4c/lib/pkgconfig:$PKG_CONFIG_PATH"')
	message('(or /usr/local/opt/icu4c/lib/pkgconfig on Intel Macs)')
	
	# Try with relaxed version requirement
	dep_icu_i18n = dependency('icu-i18n', version: '>= 60.0', required: false)
	dep_icu_uc = dependency('icu-uc', version: '>= 60.0', required: false)
	
	if not dep_icu_i18n.found() or not dep_icu_uc.found()
		# Try to help by checking common Homebrew locations
		homebrew_prefixes = ['/opt/homebrew', '/usr/local']
		icu_hint = ''
		foreach prefix : homebrew_prefixes
			icu_pc_path = prefix / 'opt/icu4c/lib/pkgconfig'
			if run_command('test', '-d', icu_pc_path, check: false).returncode() == 0
				icu_hint = '\n  Found ICU at: ' + icu_pc_path + '\n  Please run: export PKG_CONFIG_PATH="' + icu_pc_path + ':$PKG_CONFIG_PATH"'
				break
			endif
		endforeach
		
		if icu_hint == ''
			error('ICU not found. Please install with: brew install icu4c')
		else
			error('ICU is installed but pkg-config cannot find it.' + icu_hint)
		endif
	endif
	
	dep_icu = [dep_icu_i18n, dep_icu_uc]
	message('Found ICU: i18n=' + dep_icu_i18n.version() + ', uc=' + dep_icu_uc.version())
else
	# Linux typically has newer ICU in standard locations
	dep_icu = [
	  dependency('icu-i18n', version: '>= 72.0'),
	  dependency('icu-uc', version: '>= 72.0'),
	]
endif

deps_cairo_shared = [
	dependency('cairo'),
	dependency('libpng'),
	dep_libm,
]

# Add pixman only when the Wayland backend is built
if is_linux or (is_bsd and wayland_enabled)
  deps_cairo_shared += dep_pixman
endif

if dep_pango.found() and dep_pangocairo.found() and dep_fontconfig.found() and dep_glib.found()
	deps_cairo_shared += [ dep_pango, dep_pangocairo, dep_fontconfig, dep_glib ]
	config_h.set('HAVE_PANGO', '1')
	# The build-machine libbe always links pango, see src/kits/meson.build
	config_h_build.set('HAVE_PANGO', '1')
endif

# JPEG library detection - try multiple names (OPTIONAL)
dep_libjpeg = dependency('libjpeg', required: false)
if not dep_libjpeg.found()
	# Try alternative pkg-config name (jpeg-turbo on some systems)
	dep_libjpeg = dependency('libjpeg-turbo', required: false)
endif
if not dep_libjpeg.found()
	# Fallback to finding library directly
	dep_libjpeg = cc.find_library('jpeg', required: false)
endif

if dep_libjpeg.found()
	deps_cairo_shared += dep_libjpeg
	config_h.set('HAVE_JPEG', '1')
else
	warning('JPEG library not found - JPEG translator will NOT be built. Install with: brew install jpeg-turbo (macOS) or apt install libjpeg-dev (Linux)')
endif

# WebP library detection (OPTIONAL)
dep_webp = dependency('libwebp', required: false)
if dep_webp.found()
	deps_cairo_shared += dep_webp
	config_h.set('HAVE_WEBP', '1')
else
	warning('WebP library not found - WebP translator will NOT be built. Install with: brew install webp (macOS) or apt install libwebp-dev (Linux)')
endif

# ICNS library detection (OPTIONAL)
dep_libicns = dependency('libicns', required: false)
if dep_libicns.found()
	deps_cairo_shared += dep_libicns
	config_h.set('HAVE_ICNS', '1')
else
	warning('ICNS library not found - ICNS translator will NOT be built. Install with: brew install libicns (macOS) or apt install libicns-dev (Linux)')
endif

# TIFF library detection (OPTIONAL)
dep_libtiff = dependency('libtiff', required: false)
if not dep_libtiff.found()
	dep_libtiff = dependency('libtiff-4', required: false)
endif
if dep_libtiff.found()
	deps_cairo_shared += dep_libtiff
	config_h.set('HAVE_TIFF', '1')
else
	warning('TIFF library not found - TIFF translator will NOT be built. Install with: brew install tiff (macOS) or apt install libtiff-dev (Linux)')
endif

# RAW library detection (OPTIONAL)
dep_raw = dependency('libraw', required: false)
if dep_raw.found()
	deps_cairo_shared += dep_raw
	config_h.set('HAVE_LIBRAW', '1')
else
	warning('RAW library not found - RAW translator will NOT be built. Install with: brew install libraw (macOS) or apt install libraw23t64 (Linux)')
endif

# Zlib library detection (REQUIRED for compression support)
dep_zlib = dependency('zlib', required: true)

subdir('src/libs/mapm')
subdir('src/libs/agg')
subdir('src/libs/icon')
subdir('src/system')    # libroot + kernel only (backends moved to src/backends)
subdir('src/kits')      # build-machine libbe, for the tools that run while building
subdir('src/bin')       # rc (build-machine; the installed rc is linked below)

# Build real libbe with embedded resources (after rc is available)

# In a native build the kit sources were already compiled for the bootstrap
# library, so reuse those objects.  In a cross build that library was built for
# the build machine and cannot be reused: libbe compiles the sources itself.
libbe_objects = meson.is_cross_build() ? [] : [lib_libbe_tool.extract_all_objects(recursive: false)]
libbe_sources = []
if meson.is_cross_build()
    libbe_sources = [srcs_libbe]
    if is_windows
        libbe_sources += 'src/kits/libbe_dllmain.cpp'
    endif
endif

# Compile resource files (same for all platforms)
libbe_rsrc = custom_target('libbe_rsrc',
        input: [
            'src/kits/libbe_version.rdef',
            'src/kits/CountryFlags.rdef',
            'src/kits/Icons.rdef',
            'src/kits/LanguageFlags.rdef',
        ],
        output: 'libbe.rsrc',
        command: [rc_app, '-o', '@OUTPUT@', '@INPUT@'],
    )
        
    # Platform-specific resource object creation and library linking
    if is_darwin
        custom_target('libbe_rsrc_o',
            input: libbe_rsrc,
            output: 'libbe_resources.o',
            command: ['sh', '-c', 'echo "int dummy;" > /tmp/empty_$$.c && cc -c /tmp/empty_$$.c -o /tmp/empty_$$.o && ld -r -o @OUTPUT@ -sectcreate __TEXT __rsrc @INPUT@ /tmp/empty_$$.o && rm /tmp/empty_$$.c /tmp/empty_$$.o'],
        )
        
        # Build real libbe with resources embedded
        lib_libbe = shared_library(
            'be',
            libbe_sources,
            objects: libbe_objects,
            include_directories: [common_inc, tracker_inc],
            dependencies: [deps_libbe, deps_cairo_shared, deps_libbe_private],
			link_with: [lib_localestub],
            link_whole: [lib_libroot],
            link_args: ['-Wl,-sectcreate,__TEXT,__rsrc,' + meson.current_build_dir() / 'libbe.rsrc'],
            link_depends: [libbe_rsrc],
            install_dir: dir_lib,
            install: true,
        )
        
        dep_libbe = declare_dependency(
			link_with: [lib_libbe, lib_localestub, lib_macmain_export],
            dependencies: deps_libbe,
        )
    elif is_elf
        # On Linux and BSD, embed the full .rsrc file (with RS magic header)
        libbe_resources_obj = custom_target('libbe_resources_obj',
            input: libbe_rsrc,
            output: 'libbe_rsrc.o',
			command: rsrc_object_command,
        )
        
        # Build real libbe with resources embedded
        lib_libbe = shared_library(
            'be',
            libbe_sources,
            objects: libbe_objects + [libbe_resources_obj],
            include_directories: [common_inc, tracker_inc],
            dependencies: [deps_libbe, deps_cairo_shared, deps_libbe_private],
			link_with: [lib_localestub],
            link_whole: [lib_libroot],
            install_dir: dir_lib,
            install_rpath: bsd_install_rpath,
            install: true,
        )
        
        dep_libbe = declare_dependency(
			link_with: [lib_libbe, lib_localestub],
            dependencies: deps_libbe,
        )
    elif is_windows
        # Windows: Use objcopy to embed resources in PE/COFF format
        # Use full .rsrc file (with RS magic header) so ResourceFile can find it
        libbe_resources_obj = custom_target('libbe_resources_obj',
            input: libbe_rsrc,
            output: 'libbe_rsrc.o',
            command: [
                'sh', '-c',
                'objcopy -I binary -O pe-x86-64 -B i386:x86-64 ' +
                '--rename-section .data=.cosmoe_rsrc,alloc,load,readonly,data,contents ' +
                '"$1" "$2"',
                '--', '@INPUT@', '@OUTPUT@'
            ],
        )
        
        # Build real libbe.dll with resources embedded
        lib_libbe = shared_library(
            'be',
            libbe_sources,
            objects: libbe_objects + [libbe_resources_obj],
            include_directories: [common_inc, tracker_inc],
            dependencies: [deps_libbe, deps_libbe_private],
			link_with: [lib_localestub],
            link_whole: [lib_libroot],
            c_args: ['-DBUILDING_LIBBE'],
            cpp_args: ['-DBUILDING_LIBBE'],
            link_args: ['-Wl,--export-all-symbols', '-Wl,--enable-auto-import', '-Wl,--enable-runtime-pseudo-reloc'],
            install_dir: get_option('libdir'),
            install: true,
        )
        
        dep_libbe = declare_dependency(
			link_with: [lib_libbe, lib_localestub],
            dependencies: deps_libbe,
        )
    endif

	# Build Game Kit as standalone library (libgame), dependent on real libbe
	if get_option('enable_libgame')
		lib_libgame = shared_library(
			'game',
			srcs_game,
			include_directories: [common_inc, tracker_inc],
			dependencies: [dep_libbe],
			install_dir: dir_lib,
			install_rpath: bsd_install_rpath,
			install: true,
		)

		dep_libgame = declare_dependency(
			link_with: [lib_libgame],
			dependencies: [dep_libbe],
		)
	endif

# Now build everything else with the real libbe

# Build libtracker with real libbe (not bootstrap)
subdir('src/kits/tracker')

# Build network libraries with real libbe
subdir('src/kits/network')

# BGLView (libopengl) with real libbe
subdir('src/kits/opengl')

# Build bin tools with real libbe (they were skipped in src/bin to avoid bootstrap)

# The installed rc, linked against the real libbe: this is the one users and
# the makefile-engine run.  In a cross build it is a target binary; the rc that
# compiles resources during the build itself is the build-machine one from
# src/bin/rc, which is why both exist.
executable(
    'rc',
    srcs_rc,
    lfiles,
    bfiles,
    dependencies: dep_libbe,
    include_directories: [common_inc, include_directories('src/bin/rc')],
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'xres',
    'src/bin/xres.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'listres',
    'src/bin/listres.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'catattr',
    'src/bin/catattr.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'copyattr',
    'src/bin/copyattr.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'listattr',
    'src/bin/listattr.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
	'addattr',
	['src/bin/addattr/addAttr.cpp', 'src/bin/addattr/main.cpp'],
	dependencies: dep_libbe,
	include_directories: common_inc,
	install: true,
	install_rpath: bsd_install_rpath,
	install_dir: get_option('bindir'),
)

executable(
    'hey',
    'src/bin/hey.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'message',
    'src/bin/message.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'setcontrollook',
    'src/bin/setcontrollook.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

# Install-time tool: it fills in the MIME database on the machine doing the
# install, so it is built for the build machine.
mime_db_builder_tool = executable(
	'mime_db_builder',
	'src/bin/mime_db_builder.cpp',
	dependencies: [dep_libbe_tool],
	include_directories: common_inc,
	native: meson.is_cross_build(),
	install: false,
)

executable(
	'mimeset',
	[
		'src/bin/mimeset.cpp',
		'src/kits/storage/mime/AppMetaMimeCreator.cpp',
		'src/kits/storage/mime/MimeEntryProcessor.cpp',
		'src/kits/storage/mime/MimeInfoUpdater.cpp',
	],
	dependencies: dep_libbe,
	include_directories: common_inc,
	install: true,
	install_rpath: bsd_install_rpath,
	install_dir: get_option('bindir'),
)


executable(
    'finddir',
    'src/bin/finddir.c',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'findpaths',
    'src/bin/findpaths.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'roster',
    'src/bin/roster.cpp',
    dependencies: dep_libbe,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
    'mkdepend',
    [
        'src/bin/mkdepend/args.c',
        'src/bin/mkdepend/getargs.c',
        'src/bin/mkdepend/main.c',
        'src/bin/mkdepend/nodes.c',
        'src/bin/mkdepend/reader.c',
        'src/bin/mkdepend/util.c',
    ],
    include_directories: [common_inc, include_directories('src/bin/mkdepend')],
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: get_option('bindir'),
)

executable(
	'collectcatkeys',
	[
		'src/tools/locale/collectcatkeys.cpp',
		'src/tools/locale/PlainTextCatalog.cpp',
		'src/tools/locale/Catalog.cpp',
		'src/tools/locale/CatalogData.cpp',
		'src/kits/locale/HashMapCatalog.cpp',
		'src/kits/tracker/RegExp.cpp',
	],
	dependencies: dep_libbe,
	include_directories: [include_directories('src/kits/tracker'), common_inc],
	cpp_args: [
		'-D_HAIKU_BUILD_DONT_REMAP_FD_FUNCTIONS',
		'-DB_AVOID_TRANSLATION_MACROS',
		'-DB_TRANSLATE_NOCOLLECT(x)=x',
		'-DB_TRANSLATE_MARK(x)=x',
		'-DDefaultCatalog=ToolsDefaultCatalog',
	],
	install: true,
	install_rpath: bsd_install_rpath,
)

linkcatkeys_sources = [
	'src/tools/locale/linkcatkeys.cpp',
	'src/tools/locale/PlainTextCatalog.cpp',
	'src/tools/locale/DefaultCatalog.cpp',
	'src/tools/locale/Catalog.cpp',
	'src/tools/locale/CatalogData.cpp',
	'src/kits/locale/HashMapCatalog.cpp',
]
linkcatkeys_cpp_args = [
	'-D_HAIKU_BUILD_DONT_REMAP_FD_FUNCTIONS',
	'-DB_AVOID_TRANSLATION_MACROS',
	'-DB_TRANSLATE_NOCOLLECT(x)=x',
	'-DB_TRANSLATE_MARK(x)=x',
	'-DDefaultCatalog=ToolsDefaultCatalog',
]

linkcatkeys = executable(
	'linkcatkeys',
	linkcatkeys_sources,
	dependencies: dep_libbe,
	include_directories: common_inc,
	cpp_args: linkcatkeys_cpp_args,
	install: true,
	install_rpath: bsd_install_rpath,
)

# Catalogs are linked at install time, which a cross build cannot do with the
# target binary.  Native builds are their own build machine, so they reuse the
# installed tool.
if meson.is_cross_build()
	# BCatalog, BCatalogData and BHashMapCatalog come from the build-machine
	# libbe; only the plain-text and default catalog classes are tool-specific
	# (the latter renamed by ToolsDefaultCatalog, see linkcatkeys_cpp_args).
	# The entries the target tool lists for the other classes would define them
	# a second time.
	linkcatkeys_tool = executable(
		'linkcatkeys-build',
		[
			'src/tools/locale/linkcatkeys.cpp',
			'src/tools/locale/PlainTextCatalog.cpp',
			'src/tools/locale/DefaultCatalog.cpp',
		],
		dependencies: [dep_libbe_tool],
		include_directories: common_inc,
		cpp_args: linkcatkeys_cpp_args,
		native: true,
		install: false,
	)
else
	linkcatkeys_tool = linkcatkeys
endif

executable(
	'dumpcatalog',
	'src/bin/locale/dumpcatalog.cpp',
	dependencies: dep_libbe,
	include_directories: common_inc,
	install: true,
	install_rpath: bsd_install_rpath,
	install_dir: get_option('bindir'),
)

# getarch - Shell script for makefile-engine compatibility
install_data(
	'src/bin/getarch',
	install_dir: get_option('bindir'),
	install_mode: 'rwxr-xr-x',  # Make it executable
)

# Cosmoe desktop support for Wayland on Linux/BSD
if (is_linux or is_bsd) and wayland_enabled
    cosmoe_desktop_conf = configuration_data()
    cosmoe_desktop_conf.set('COSMOE_DESKTOP_EXEC',
        dir_bin / 'cosmoe-desktop.sh')
    cosmoe_desktop_entry = configure_file(
        input: 'cosmoe.desktop.in',
        output: 'cosmoe.desktop',
        configuration: cosmoe_desktop_conf,
    )

    # Display managers only look in /usr/share/wayland-sessions, so system
    # prefixes install there. Any other prefix keeps the file inside it, so
    # that a non-root install doesn't fail halfway through.
    install_prefix = get_option('prefix')
    if install_prefix == '/usr' or install_prefix == '/usr/local'
        if is_linux
            wayland_sessions_dir = '/usr/share/wayland-sessions'
        else
            wayland_sessions_dir = '/usr/local/share/wayland-sessions'
        endif
    else
        wayland_sessions_dir = get_option('datadir') / 'wayland-sessions'
    endif
    install_data(
        cosmoe_desktop_entry,
        install_dir: wayland_sessions_dir,
    )

    install_data(
        'cosmoe-desktop.sh',
        install_dir: get_option('bindir'),
        install_mode: 'rwxr-xr-x',
    )
endif

# vicn2icns - Convert VICN resources to macOS .icns format (macOS only)
if is_darwin
    dep_libpng = dependency('libpng')
    vicn2icns_prog = executable(
        'vicn2icns',
        'src/bin/vicn2icns.cpp',
        dependencies: [dep_libbe, dep_libpng],
        include_directories: common_inc,
        install: true,
        install_dir: get_option('bindir'),
    )
else
    # On non-Darwin platforms, set to disabler so apps can conditionally use it
    vicn2icns_prog = disabler()
endif

# vicn2png - Convert VICN resources to PNG icons for X11/Wayland
if is_linux or is_bsd
    dep_libpng = dependency('libpng')
    vicn2png_prog = executable(
        'vicn2png',
        'src/bin/vicn2png.cpp',
        dependencies: [dep_libbe, dep_libpng],
        include_directories: common_inc,
        install: true,
        install_dir: get_option('bindir'),
    )
else
    # On non-Linux platforms, set to disabler so apps can conditionally use it
    vicn2png_prog = disabler()
endif

# vicn2ico - Convert VICN resources to .ico format (Windows only)
# Runs during the build, so it links the build-machine libbe, not the target.
if is_windows
    vicn2ico_prog = executable(
        'vicn2ico',
        'src/bin/vicn2ico.cpp',
        dependencies: [dep_libbe_tool],
        include_directories: common_inc,
		cpp_args: c_args + cpp_args,
        native: meson.is_cross_build(),
        install: false,
    )
else
    # On non-Windows platforms, set to disabler so apps can conditionally use it
    vicn2ico_prog = disabler()
endif

subdir('src/backends')  # backend plugins (X11, Wayland, Windows, Cocoa) — built after libbe

subdir('src/tools')     # test framework (uses real libbe)

# Before the apps: their install scripts type each app with mimeset, which
# needs the system MIME database (the ELF executable sniffer rule) in place.
subdir('data')
if get_option('enable_apps')
  subdir('src/apps')
  subdir('src/preferences')
endif
subdir('src/add-ons')
if unit_tests_enabled
  subdir('src/tests')
endif
subdir('headers')
subdir('src/servers/app/fonts')  # Font installation

configure_file(input : 'config.h.meson',
    output : 'config.h',
    configuration : config_h)

if meson.is_cross_build()
    # Feature header for the build-machine tools; forced in with -include, so it
    # is seen before the target's config.h (see src/kits/meson.build).
    configure_file(input : 'config.h.meson',
        output : 'config_build.h',
        configuration : config_h_build)
endif

# Provide the configured Cosmoe library directory to the Linux dynamic linker.
# /etc/ld.so.conf.d is intentionally absolute: Meson adds DESTDIR for staged installs.
if is_linux
    cosmoe_ldsoconf = configuration_data()
    cosmoe_ldsoconf.set('LIBDIR', dir_lib)
    configure_file(
        input: 'data/cosmoe.conf.in',
        output: 'cosmoe.conf',
        configuration: cosmoe_ldsoconf,
        install: true,
        install_dir: '/etc/ld.so.conf.d'
    )
endif

# Clean up stale libbe.so from /usr/local/lib if installing to a different directory
# This prevents the dynamic linker from finding an outdated library.
# Staged (DESTDIR) installs are for packaging and must not touch the host.
if dir_lib != '/usr/local/lib'
    meson.add_install_script('sh', '-c',
        'if [ "$MESON_INSTALL_DESTDIR_PREFIX" = "$MESON_INSTALL_PREFIX" ] ' +
        '&& [ -f /usr/local/lib/libbe.so ]; then ' +
        'echo "Removing stale libbe.so from /usr/local/lib (now installing to ' + dir_lib + ')"; ' +
        'rm -f /usr/local/lib/libbe.so /usr/local/lib/libbe.so.*; ' +
        'fi')
endif

# Refresh the Linux shared-library cache after a local install. Staged installs
# are for packaging and must not modify the host cache.
if is_linux
	meson.add_install_script('sh', '-c',
		'if [ "$MESON_INSTALL_DESTDIR_PREFIX" = "$MESON_INSTALL_PREFIX" ]; then ' +
		'if command -v ldconfig >/dev/null 2>&1; then ' +
		'if [ "$(id -u)" -eq 0 ]; then ldconfig; ' +
		'elif command -v sudo >/dev/null 2>&1; then sudo ldconfig; ' +
		'else echo "Run sudo ldconfig to refresh the shared-library cache." >&2; fi; ' +
		'else echo "ldconfig is unavailable; the shared-library cache was not refreshed." >&2; fi; ' +
		'fi')
endif


