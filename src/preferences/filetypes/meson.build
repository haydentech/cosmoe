app_name = 'FileTypes'
linux_desktop_id = 'x-vnd.Haiku-FileTypes'
linux_desktop_categories = 'Settings;Utility;'

if is_linux or is_bsd
    meson.add_install_script(
        'sh', linux_desktop_entry_install_script,
        get_option('prefix'),
        linux_desktop_id,
        app_name,
        app_name,
        app_name.to_lower(),
        linux_desktop_categories)
endif

app_srcs = [
    'ApplicationTypeWindow.cpp',
    'ApplicationTypesWindow.cpp',
    'AttributeListView.cpp',
    'AttributeWindow.cpp',
    'DropTargetListView.cpp',
    'ExtensionWindow.cpp',
    'FileTypeWindow.cpp',
    'FileTypes.cpp',
    'FileTypesWindow.cpp',
    'IconView.cpp',
    'MimeTypeListView.cpp',
    'NewFileTypeWindow.cpp',
    'PreferredAppMenu.cpp',
    'LabelledStringView.cpp',
    'TypeListWindow.cpp',
]

app_resource_defs = [
    app_name + '.rdef',
    app_name + '.icons.rdef',
]

app_resources = custom_target('filetypes resources',
    depends : rc_app_dep,
    input : app_resource_defs,
    output : app_name + '.rsrc',
    command : [rc_app, '@INPUT@', '-o', '@OUTPUT@', '-I', '.'],
    build_by_default : true)

if is_darwin
    app_resources_stub = custom_target('filetypes resources stub',
        output : app_name + '_stub.o',
        command : [
            'sh', '-c',
            'echo "void _cosmoe_rsrc_stub_@0@(void) {}" | '.format(app_name) +
            ' '.join(cc.cmd_array()) + ' -x c - -c -o @OUTPUT@'
        ],
        build_by_default : true)

    app_resources_obj = custom_target(app_name + ' resources object',
        input : app_resources,
        output : app_name + '_rsrc.o',
        depends : app_resources_stub,
        command : [
            'ld', '-r',
            app_resources_stub,
            '-sectcreate', '__TEXT', '__rsrc', '@INPUT@',
            '-o', '@OUTPUT@'
        ],
        build_by_default : true)
elif is_elf
    app_resources_obj = custom_target(app_name + ' resources object',
        input : app_resources,
        output : app_name + '_rsrc.o',
        command : rsrc_object_command,
        build_by_default : true)
else
    app_resources_obj = custom_target(app_name + ' resources object',
        input : app_resources,
        output : app_name + '_rsrc.o',
        command : [
            'sh', '-c',
            'objcopy -I binary -O pe-x86-64 -B i386:x86-64 ' +
            '--rename-section .data=.cosmoe_rsrc ' +
            '"$1" "$2"',
            '--', '@INPUT@', '@OUTPUT@'
        ],
        build_by_default : true)

    app_ico = custom_target('filetypes ico',
        input : app_resources,
        output : app_name + '.ico',
        depends : [vicn2ico_prog],
        command : [vicn2ico_prog, '@INPUT@', '@OUTPUT@'],
        build_by_default : true)

    app_rc = custom_target('filetypes rc',
        output : app_name + '.rc',
        input : app_ico,
        capture : true,
        command : ['echo', 'IDI_ICON1 ICON "' + app_name + '.ico"'],
        build_by_default : true)

    app_icon_obj = custom_target('filetypes icon object',
        input : app_rc,
        output : app_name + '_icon.o',
        depends : [app_ico],
        command : [
            'sh', '-c',
            'cd "$(dirname "$1")" && "' + windres.full_path() + '" "$(basename "$1")" -o "$(basename "$2")"',
            '--', '@INPUT@', '@OUTPUT@'
        ],
        build_by_default : true)
endif

executable(
    app_name,
    app_srcs,
    objects: is_windows ? [app_resources_obj, app_icon_obj] : [app_resources_obj],
    dependencies: [dep_libbe, dep_libtracker, dep_libicon],
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
    link_args: is_windows ? ['-Wl,--disable-stdcall-fixup', '-Wl,--enable-auto-import', '-Wl,--no-insert-timestamp', '-static-libgcc', '-static-libstdc++', '-lmsvcrt'] : [],
    win_subsystem: is_windows ? 'windows' : 'console',
)

# macOS: Create .icns file from VICN resource and install the app as a bundle
if is_darwin
    custom_target(app_name + ' icns',
        input : app_resources,
        output : app_name + '.icns',
        depends : [vicn2icns_prog],
        command : [vicn2icns_prog, '@INPUT@', '@OUTPUT@'],
        build_by_default : true)

    meson.add_install_script(
        'sh', macos_app_bundle_script,
        app_name,
        get_option('prefix'),
        meson.current_build_dir() / (app_name + '.icns'),
        version_cosmoe)
endif

if is_linux or is_bsd
    meson.add_install_script(
        'sh', mimeset_install_script,
        meson.global_build_root() / 'mimeset',
        meson.global_build_root(),
        dir_bin,
        dir_cosmoe_data / 'mime_db',
        app_name)

    meson.add_install_script('sh', '-c', '''
        RSRC_FILE="''' + meson.current_build_dir() + '/' + app_name + '''.rsrc"
\t\tICON_DIR="$DESTDIR''' + dir_data + '''/icons"
\t\tAPP_NAME_LOWER="''' + app_name.to_lower() + '''"

        "''' + meson.global_build_root() + '''/vicn2png" \\
            "${RSRC_FILE}" \\
            "${ICON_DIR}" \\
            "${APP_NAME_LOWER}"

        if command -v gtk-update-icon-cache >/dev/null 2>&1; then
            gtk-update-icon-cache -f -t "${ICON_DIR}/hicolor" 2>/dev/null || true
        fi
    ''')
endif
