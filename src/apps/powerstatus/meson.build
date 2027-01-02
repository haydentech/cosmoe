app_name = 'powerstatus'
app_srcs = files(
    'PowerStatus.cpp',
    'PowerStatusCommon.cpp',
)
app_dependencies = [dep_libbe]
app_include_directories = [common_inc]
app_resource_defs = files(
    'PowerStatus.rdef',
)

powerstatus_addon_dir = dir_lib / 'addons/Deskbar'
if is_darwin
    powerstatus_addon_suffix = 'dylib'
elif is_windows
    powerstatus_addon_suffix = 'dll'
else
    powerstatus_addon_suffix = 'so'
endif
powerstatus_addon_filename = 'powerstatus.' + powerstatus_addon_suffix
powerstatus_addon_path = powerstatus_addon_dir / powerstatus_addon_filename

app_cpp_args = [
    '-DPOWERSTATUS_ADDON_PATH="' + powerstatus_addon_path + '"',
]

addon_srcs = files(
    'BatteryBackend.cpp',
    'PowerStatusCommon.cpp',
    'PowerStatusView.cpp',
)

addon_resource_defs = files(
    'PowerStatus.rdef',
)

addon_resources = custom_target('powerstatus addon resources',
    depends : rc_app_dep,
    input : addon_resource_defs,
    output : 'powerstatus_addon.rsrc',
    command : [rc_app, '@INPUT@', '-o', '@OUTPUT@', '-I', '.'],
    build_by_default : true)

if is_darwin
    addon_resources_stub = custom_target('powerstatus addon resources stub',
        output : 'powerstatus_addon_stub.o',
        command : [
            'sh', '-c',
            'echo "void _cosmoe_rsrc_stub_powerstatus_addon(void) {}" | ' +
            ' '.join(cc.cmd_array()) + ' -x c - -c -o @OUTPUT@'
        ],
        build_by_default : true)

    addon_resources_obj = custom_target('powerstatus addon resources object',
        input : addon_resources,
        output : 'powerstatus_addon_rsrc.o',
        depends : addon_resources_stub,
        command : [
            'ld', '-r',
            addon_resources_stub,
            '-sectcreate', '__TEXT', '__rsrc', '@INPUT@',
            '-o', '@OUTPUT@'
        ],
        build_by_default : true)
elif is_elf
    addon_resources_obj = custom_target('powerstatus addon resources object',
        input : addon_resources,
        output : 'powerstatus_addon_rsrc.o',
        command : rsrc_object_command,
        build_by_default : true)
else
    addon_resources_obj = []
endif

addon_objects = is_darwin or is_elf ? [addon_resources_obj] : []

shared_library('powerstatus',
    addon_srcs,
    objects : addon_objects,
    name_prefix : '',
    include_directories : [common_inc],
    dependencies : [dep_libbe],
    install_dir : powerstatus_addon_dir,
    install : true,
    install_rpath : bsd_install_rpath,
)
