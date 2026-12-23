NAME = Mergify
TYPE = APP
APP_MIME_SIG = application/x-vnd.Cosmoe-Mergify

SRCS = \
	mergewindow.cpp \
	mergefile.cpp \
	mergefolder.cpp \
	OverviewMapView.cpp \
	IconTab.cpp \
	IconTabView.cpp \
	IconOutlineListView.cpp \
	PreferenceList.cpp \
	PreferenceListWindow.cpp \
	FilenameFilters.cpp \
	FilenameFiltersWindow.cpp \
	TextFilters.cpp \
	TextFiltersWindow.cpp \
	mergeapp.cpp \
	app.cpp \
	VectorImageButton.cpp \
	FindHelpers.cpp

RDEFS = Mergify.rdef
LIBS = be tracker shared columnlistview localestub $(STDCPPLIBS)
APP_ICON = $(firstword $(RSRCS))
MAC_BUILD_SUBDIR = cosmoe/src/apps/mergify
MAC_STAGED_DIRECTORIES = ../../../data:cosmoe/data

CXXFLAGS += -std=c++17

DEVEL_DIRECTORY := \
	$(shell findpaths -r "makefile_engine" B_FIND_PATH_DEVELOP_DIRECTORY)

SYSTEM_INCLUDE_PATHS += /boot/system/develop/headers/private/shared
SYSTEM_INCLUDE_PATHS += /boot/system/develop/headers/private/tracker
SYSTEM_INCLUDE_PATHS += /boot/system/develop/headers/private/interface
SYSTEM_INCLUDE_PATHS += .

# 	Specify the codes for languages you are going to support in this
# 	application. The default "en" one must be provided too. "make catkeys"
# 	will recreate only the "locales/en.catkeys" file. Use it as a template
# 	for creating catkeys for other languages. All localization files must be
# 	placed in the "locales" subdirectory.
LOCALES = be ca cs da de el en_GB en eo es fi fr fur hr hu id it ja ko lt nb nl pl pt pt_BR ro ru sk sv th tr uk zh_Hans zh_Hant

include $(DEVEL_DIRECTORY)/etc/makefile-engine
