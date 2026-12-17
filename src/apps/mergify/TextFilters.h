#ifndef TEXT_FILTERS_H
#define TEXT_FILTERS_H

#include "PreferenceList.h"

#include <Message.h>
#include <String.h>

#include <stdint.h>
#include <string>
#include <vector>


typedef PreferenceListItem TextFilter;
typedef PreferenceListItemList TextFilterList;


TextFilterList  DefaultTextFilters();
bool            TextFilterListsEqual(const TextFilterList& left,
                    const TextFilterList& right);

// Compiled active text filters. Matching text is removed from each line
// before comparison; line breaks are never removed.
class TextFilterEngine {
public:
                    TextFilterEngine(const TextFilterList& filters);
                    ~TextFilterEngine();

    bool            HasActiveFilters() const;
    void            ApplyLine(const char* text, int32 length,
                        std::string& filtered,
                        std::vector<int32>& originalOffsets) const;

private:
                    TextFilterEngine(const TextFilterEngine&);
    TextFilterEngine&   operator=(const TextFilterEngine&);

    struct Impl;
    Impl*           fImpl;
};


status_t        AddTextFiltersToMessage(BMessage* message,
                    const TextFilterList& filters);
status_t        ReadTextFiltersFromMessage(const BMessage* message,
                    TextFilterList& filters);

#endif  // TEXT_FILTERS_H
