#ifndef FILENAME_FILTERS_WINDOW_H
#define FILENAME_FILTERS_WINDOW_H

#include "FilenameFilters.h"
#include "PreferenceListWindow.h"

#define FILENAME_FILTERS_CHANGED 'FlCh'

class FilenameFiltersWindow : public PreferenceListWindow {
public:
						FilenameFiltersWindow(BWindow* owner,
							const FilenameFilterList& filters);
};

#endif	// FILENAME_FILTERS_WINDOW_H
