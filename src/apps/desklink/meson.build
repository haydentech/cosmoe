app_name = 'desklink'
app_srcs = files(
    'desklink.cpp',
    'desklink_common.cpp',
)
app_dependencies = [dep_libbe]
app_include_directories = [common_inc]
app_resource_defs = files(
    'desklink.rdef',
)

desklink_addon_dir = dir_lib / 'addons/Deskbar'
if is_darwin
    desklink_addon_suffix = 'dylib'
elif is_windows
    desklink_addon_suffix = 'dll'
else
    desklink_addon_suffix = 'so'
endif
desklink_addon_filename = 'desklink.' + desklink_addon_suffix
desklink_addon_path = desklink_addon_dir / desklink_addon_filename

app_cpp_args = [
    '-DDESKLINK_ADDON_PATH="' + desklink_addon_path + '"',
]

addon_srcs = files(
    'MediaReplicant.cpp',
    'MixerControl.cpp',
    'VolumeControl.cpp',
    'VolumeWindow.cpp',
    'desklink_common.cpp',
)

addon_resource_defs = files(
    'desklink.rdef',
    'SpeakerBox.rdef',
)

addon_resources = custom_target('desklink addon resources',
    depends : rc_app_dep,
    input : addon_resource_defs,
    output : 'desklink_addon.rsrc',
    command : [rc_app, '@INPUT@', '-o', '@OUTPUT@', '-I', '.'],
    build_by_default : true)

if is_darwin
    addon_resources_stub = custom_target('desklink addon resources stub',
        output : 'desklink_addon_stub.o',
        command : [
            'sh', '-c',
            'echo "void _cosmoe_rsrc_stub_desklink_addon(void) {}" | ' +
            ' '.join(cc.cmd_array()) + ' -x c - -c -o @OUTPUT@'
        ],
        build_by_default : true)

    addon_resources_obj = custom_target('desklink addon resources object',
        input : addon_resources,
        output : 'desklink_addon_rsrc.o',
        depends : addon_resources_stub,
        command : [
            'ld', '-r',
            addon_resources_stub,
            '-sectcreate', '__TEXT', '__rsrc', '@INPUT@',
            '-o', '@OUTPUT@'
        ],
        build_by_default : true)
elif is_elf
    addon_resources_obj = custom_target('desklink addon resources object',
        input : addon_resources,
        output : 'desklink_addon_rsrc.o',
        command : rsrc_object_command,
        build_by_default : true)
else
    addon_resources_obj = []
endif

addon_objects = is_darwin or is_elf ? [addon_resources_obj] : []

shared_library('desklink',
    addon_srcs,
    objects : addon_objects,
    name_prefix : '',
    include_directories : [common_inc],
    dependencies : [dep_libbe],
    install_dir : desklink_addon_dir,
    install : true,
    install_rpath : bsd_install_rpath,
)
