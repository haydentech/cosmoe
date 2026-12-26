app_name = 'Bluetooth'
linux_desktop_id = 'x-vnd.Haiku-BluetoothPrefs'
linux_desktop_categories = 'Settings;Utility;'

meson.add_install_script(
    'sh', linux_desktop_entry_install_script,
    get_option('prefix'),
    linux_desktop_id,
    app_name,
    app_name,
    app_name.to_lower(),
    linux_desktop_categories)

app_srcs = files(
    'BluetoothBackend.cpp',
    'BluetoothDeviceView.cpp',
    'BluetoothMain.cpp',
    'BluetoothSettings.cpp',
    'BluetoothSettingsView.cpp',
    'BluetoothWindow.cpp',
    'DeviceClass.cpp',
    'DeviceListItem.cpp',
    'ExtendedLocalDeviceView.cpp',
    'InquiryPanel.cpp',
    'PairingAgent.cpp',
    'PairingDialog.cpp',
    'RemoteDevicesView.cpp',
)

app_resource_defs = files(
    app_name + '.rdef'
)

app_resources = custom_target('bluetooth resources',
    depends : rc_app_dep,
    input : app_resource_defs,
    output : app_name + '.rsrc',
    command : [rc_app, '@INPUT@', '-o', '@OUTPUT@', '-I', '.'],
    build_by_default : true)

app_resources_obj = custom_target('bluetooth resources object',
    input : app_resources,
    output : app_name + '_rsrc.o',
    command : rsrc_object_command,
    build_by_default : true)

app_dependencies = [dep_libbe]
if is_linux
    app_dependencies += [
        dependency('gio-2.0', version: '>= 2.44'),
        dependency('glib-2.0', version: '>= 2.36'),
    ]
endif

executable(
    app_name,
    app_srcs,
    objects: [app_resources_obj],
    dependencies: app_dependencies,
    include_directories: common_inc,
    install: true,
    install_rpath: bsd_install_rpath,
)

meson.add_install_script(
    'sh', mimeset_install_script,
    meson.global_build_root() / 'mimeset',
    meson.global_build_root(),
    dir_bin,
    dir_cosmoe_data / 'mime_db',
    app_name)

meson.add_install_script('sh', '-c', '''
    RSRC_FILE="''' + meson.current_build_dir() + '/' + app_name + '''.rsrc"
    ICON_DIR="$DESTDIR''' + dir_data + '''/icons"
    APP_NAME_LOWER="''' + app_name.to_lower() + '''"

    "''' + meson.global_build_root() + '''/vicn2png" \\
        "${RSRC_FILE}" \\
        "${ICON_DIR}" \\
        "${APP_NAME_LOWER}"

    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -f -t "${ICON_DIR}/hicolor" 2>/dev/null || true
    fi
''')
