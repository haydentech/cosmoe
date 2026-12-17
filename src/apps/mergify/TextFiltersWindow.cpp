#include "TextFiltersWindow.h"


namespace {

PreferenceListWindowConfig
TextFiltersWindowConfig()
{
    PreferenceListWindowConfig config;
    config.title = "Text Filters";
    config.description = "When performing file comparisons, you may ignore "
        "certain types of changes. Each pattern here is a python regular expression which replaces matching "
        "text with the empty string before comparison is performed. If the expression contains groups, only the groups are replaced.";
    config.nameColumnTitle = "Name";
    config.valueColumnTitle = "Pattern";
    config.newItemName = "New Filter";
    config.addLabel = "Add filter";
    config.removeLabel = "Remove filter";
    config.moveUpLabel = "Move filter up";
    config.moveDownLabel = "Move filter down";
    config.changeMessage = TEXT_FILTERS_CHANGED;
    config.keys.countKey = "text_filter_count";
    config.keys.entryKey = "text_filter";
    config.keys.activeKey = "active";
    config.keys.nameKey = "name";
    config.keys.valueKey = "pattern";
    return config;
}

} // namespace


TextFiltersWindow::TextFiltersWindow(BWindow* owner,
    const TextFilterList& filters)
    :
    PreferenceListWindow(owner, TextFiltersWindowConfig(), filters)
{
}
