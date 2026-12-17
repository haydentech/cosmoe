#ifndef TEXT_FILTERS_WINDOW_H
#define TEXT_FILTERS_WINDOW_H

#include "PreferenceListWindow.h"
#include "TextFilters.h"

#define TEXT_FILTERS_CHANGED 'TxCh'

class TextFiltersWindow : public PreferenceListWindow {
public:
                        TextFiltersWindow(BWindow* owner,
                            const TextFilterList& filters);
};

#endif  // TEXT_FILTERS_WINDOW_H
