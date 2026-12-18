# Wayland backend plugin for Cosmoe

wayland_backend_sources = files([
    '../WaylandBackend.cpp',
])

shared_module(
    'cosmoe-wayland',
    [wayland_backend_sources, srcs_wayland],
    include_directories: [common_inc],
    dependencies: [
        dependency('wayland-client'),
        dependency('wayland-cursor'),
        dependency('xkbcommon'),
        dependency('cairo'),
        dependency('libpng'),
        dependency('libjpeg'),
        dependency('libwebp'),
        dependency('pango'),
        dependency('pangocairo'),
        dep_epoll_shim,
    ],
    install: true,
    install_rpath: bsd_install_rpath,
    install_dir: dir_lib,
    name_prefix: 'lib',
)
