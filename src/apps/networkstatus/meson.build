app_name = 'networkstatus'
app_srcs = files(
    'NetworkStatus.cpp',
    'NetworkStatusCommon.cpp',
)
app_dependencies = [dep_libbe]
app_include_directories = [common_inc]
app_resource_defs = files(
    'NetworkStatus.rdef',
)

networkstatus_addon_dir = dir_lib / 'addons/Deskbar'
if is_darwin
    networkstatus_addon_suffix = 'dylib'
elif is_windows
    networkstatus_addon_suffix = 'dll'
else
    networkstatus_addon_suffix = 'so'
endif
networkstatus_addon_filename = 'networkstatus.' + networkstatus_addon_suffix
networkstatus_addon_path = networkstatus_addon_dir / networkstatus_addon_filename

app_cpp_args = [
    '-DNETWORKSTATUS_ADDON_PATH="' + networkstatus_addon_path + '"',
]

addon_srcs = files(
    'NetworkStatusCommon.cpp',
    'NetworkStatusView.cpp',
)

addon_resource_defs = files(
    'NetworkStatus.rdef',
    'NetworkStatusIcons.rdef',
)

addon_resources = custom_target('networkstatus addon resources',
    depends : rc_app_dep,
    input : addon_resource_defs,
    output : 'networkstatus_addon.rsrc',
    command : [rc_app, '@INPUT@', '-o', '@OUTPUT@', '-I', '.'],
    build_by_default : true)

if is_darwin
    addon_resources_stub = custom_target('networkstatus addon resources stub',
        output : 'networkstatus_addon_stub.o',
        command : [
            'sh', '-c',
            'echo "void _cosmoe_rsrc_stub_networkstatus_addon(void) {}" | ' +
            ' '.join(cc.cmd_array()) + ' -x c - -c -o @OUTPUT@'
        ],
        build_by_default : true)

    addon_resources_obj = custom_target('networkstatus addon resources object',
        input : addon_resources,
        output : 'networkstatus_addon_rsrc.o',
        depends : addon_resources_stub,
        command : [
            'ld', '-r',
            addon_resources_stub,
            '-sectcreate', '__TEXT', '__rsrc', '@INPUT@',
            '-o', '@OUTPUT@'
        ],
        build_by_default : true)
elif is_elf
    addon_resources_obj = custom_target('networkstatus addon resources object',
        input : addon_resources,
        output : 'networkstatus_addon_rsrc.o',
        command : rsrc_object_command,
        build_by_default : true)
else
    addon_resources_obj = []
endif

addon_objects = is_darwin or is_elf ? [addon_resources_obj] : []

shared_library('networkstatus',
    addon_srcs,
    objects : addon_objects,
    name_prefix : '',
    include_directories : [common_inc],
    dependencies : [dep_libbe, dep_libnetapi],
    install_dir : networkstatus_addon_dir,
    install : true,
    install_rpath : bsd_install_rpath,
)
