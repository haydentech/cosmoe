app_name = 'Mergify'
linux_desktop_id = 'x-vnd.Cosmoe-Mergify'
linux_desktop_categories = 'Development;Graphics;'

app_srcs = files(
    'app.cpp',
    'mergeapp.cpp',
	'mergewindow.cpp',
	'mergefile.cpp',
    'mergefolder.cpp',
    'OverviewMapView.cpp',
    'IconTab.cpp',
    'IconTabView.cpp',
    'IconOutlineListView.cpp',
	'PreferenceList.cpp',
	'PreferenceListWindow.cpp',
	'FilenameFilters.cpp',
	'FilenameFiltersWindow.cpp',
	'TextFilters.cpp',
	'TextFiltersWindow.cpp',
 	    'VectorImageButton.cpp',
    'FindHelpers.cpp'
)

app_resource_defs = files(
    app_name + '.rdef'
)

app_dependencies = [dep_libbe, dep_libtracker]
app_include_directories = [common_inc, tracker_inc]
app_uses_artwork_resources = true
