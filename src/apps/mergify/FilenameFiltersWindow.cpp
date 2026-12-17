#include "FilenameFiltersWindow.h"


namespace {

PreferenceListWindowConfig
FilenameFiltersWindowConfig()
{
	PreferenceListWindowConfig config;
	config.title = "Filename Filters";
	config.description = "When performing directory comparisons, you may "
		"filter out files and directories by name.";
	config.hint = "Each pattern is a list of shell style wildcards separated "
		"by spaces.";
	config.nameColumnTitle = "Name";
	config.valueColumnTitle = "Pattern";
	config.newItemName = "New Filter";
	config.addLabel = "Add filter";
	config.removeLabel = "Remove filter";
	config.moveUpLabel = "Move filter up";
	config.moveDownLabel = "Move filter down";
	config.changeMessage = FILENAME_FILTERS_CHANGED;
	config.keys.countKey = "filename_filter_count";
	config.keys.entryKey = "filename_filter";
	config.keys.activeKey = "active";
	config.keys.nameKey = "name";
	config.keys.valueKey = "pattern";
	return config;
}

} // namespace


FilenameFiltersWindow::FilenameFiltersWindow(BWindow* owner,
	const FilenameFilterList& filters)
	:
	PreferenceListWindow(owner, FilenameFiltersWindowConfig(), filters)
{
}
