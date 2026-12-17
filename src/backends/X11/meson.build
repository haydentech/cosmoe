# X11 backend plugin for Cosmoe

x11_sources = files([
    'window.c',
])

x11_backend_sources = files([
    'X11Backend.cpp',
])

# Check for XRandR support
xrandr_dep = dependency('xrandr', required: false)
x11_backend_cflags = []
if xrandr_dep.found()
    x11_backend_cflags += ['-DHAVE_XRANDR']
endif

shared_module(
    'cosmoe-x11',
    [x11_backend_sources, x11_sources],
    include_directories: [include_directories('.'), common_inc, include_directories('../../../headers/libs/wayland')],
    dependencies: [
        dependency('x11'),
        dependency('xcursor'),
        dependency('x11-xcb'),
        dependency('xfixes'),
        dependency('xkbcommon'),
        dependency('xkbcommon-x11'),
        dependency('cairo'),
        dependency('cairo-xlib'),
        xrandr_dep,
    ],
    c_args: x11_backend_cflags,
    cpp_args: x11_backend_cflags,
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: dir_lib,
    name_prefix: 'lib',
)
