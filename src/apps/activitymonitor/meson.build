app_name = 'ActivityMonitor'
linux_desktop_id = 'x-vnd.Haiku-ActivityMonitor'
linux_desktop_categories = 'System;Monitor;'

# System data is read from Linux /proc or FreeBSD sysctl.
app_enabled = is_linux or build_system == 'freebsd'

app_srcs = files(
    'ActivityMonitor.cpp',
    'ActivityView.cpp',
    'ActivityWindow.cpp',
    'DataSource.cpp',
    'SettingsWindow.cpp',
    'SystemInfo.cpp',
    'SystemInfoHandler.cpp',
)

app_resource_defs = files(
    app_name + '.rdef'
)

app_dependencies = dep_libbe
app_include_directories = common_inc
