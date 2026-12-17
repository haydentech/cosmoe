#include "TextFilters.h"

#include <stdio.h>

#include <algorithm>
#include <regex>
#include <utility>


namespace {

PreferenceListMessageKeys
TextFilterMessageKeys()
{
    PreferenceListMessageKeys keys;
    keys.countKey = "text_filter_count";
    keys.entryKey = "text_filter";
    keys.activeKey = "active";
    keys.nameKey = "name";
    keys.valueKey = "pattern";
    return keys;
}

} // namespace


struct TextFilterEngine::Impl {
    struct CompiledFilter {
        std::regex regex;
        bool hasGroups;
    };

    std::vector<CompiledFilter> filters;
};


TextFilterEngine::TextFilterEngine(const TextFilterList& filters)
    :
    fImpl(new Impl)
{
    for (const TextFilter& filter : filters) {
        if (!filter.active || filter.value.IsEmpty())
            continue;

        try {
            std::regex regex(filter.value.String(),
                std::regex_constants::ECMAScript
                    | std::regex_constants::optimize);
            bool hasGroups = regex.mark_count() > 0;
            fImpl->filters.push_back(
                Impl::CompiledFilter{std::move(regex), hasGroups});
        } catch (const std::regex_error& error) {
            fprintf(stderr, "Ignoring invalid text filter '%s': %s\n",
                filter.value.String(), error.what());
        }
    }
}


TextFilterEngine::~TextFilterEngine()
{
    delete fImpl;
}


bool
TextFilterEngine::HasActiveFilters() const
{
    return fImpl != NULL && !fImpl->filters.empty();
}


void
TextFilterEngine::ApplyLine(const char* text, int32 length,
    std::string& filtered, std::vector<int32>& originalOffsets) const
{
    if (text == NULL || length < 0)
        length = 0;

    std::string line(text != NULL ? text : "", static_cast<size_t>(length));
    filtered = line;
    originalOffsets.resize(line.size());
    for (size_t i = 0; i < line.size(); i++)
        originalOffsets[i] = static_cast<int32>(i);

    if (fImpl == NULL || fImpl->filters.empty() || line.empty())
        return;

    std::vector<std::pair<int32, int32>> ranges;
    for (const Impl::CompiledFilter& filter : fImpl->filters) {
        auto begin = std::sregex_iterator(line.begin(), line.end(),
            filter.regex);
        auto end = std::sregex_iterator();
        for (auto it = begin; it != end; ++it) {
            const std::smatch& match = *it;
            if (!filter.hasGroups) {
                int32 start = static_cast<int32>(match.position());
                int32 finish = start + static_cast<int32>(match.length());
                if (finish > start)
                    ranges.emplace_back(start, finish);
                continue;
            }

            for (size_t group = 1; group < match.size(); group++) {
                if (!match[group].matched)
                    continue;
                int32 start = static_cast<int32>(match.position(group));
                int32 finish = start
                    + static_cast<int32>(match.length(group));
                if (finish > start)
                    ranges.emplace_back(start, finish);
            }
        }
    }

    if (ranges.empty())
        return;

    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<int32, int32>> merged;
    for (const std::pair<int32, int32>& range : ranges) {
        if (!merged.empty() && range.first <= merged.back().second) {
            if (range.second > merged.back().second)
                merged.back().second = range.second;
            continue;
        }
        merged.push_back(range);
    }

    filtered.clear();
    originalOffsets.clear();
    int32 cursor = 0;
    auto appendRange = [&](int32 start, int32 finish) {
        for (int32 i = start; i < finish; i++) {
            filtered.push_back(line[i]);
            originalOffsets.push_back(i);
        }
    };
    for (const std::pair<int32, int32>& range : merged) {
        appendRange(cursor, range.first);
        cursor = range.second;
    }
    appendRange(cursor, static_cast<int32>(line.size()));
}


TextFilterList
DefaultTextFilters()
{
    TextFilterList filters;
    filters.push_back(TextFilter(false, "CVS/SVN keywords",
        "\\$\\w+(:[^\\n$]+)?\\$"));
    filters.push_back(TextFilter(false, "C++ comment", "//.*"));
    filters.push_back(TextFilter(false, "C comment", "/\\*.*?\\*/"));
    filters.push_back(TextFilter(false, "All whitespace",
        "[ \\t\\r\\f\\v]*"));
    filters.push_back(TextFilter(false, "Leading whitespace",
        "^[ \\t\\r\\f\\v]*"));
    filters.push_back(TextFilter(false, "Trailing whitespace",
        "[ \\t\\r\\f\\v]*$"));
    filters.push_back(TextFilter(false, "Script comment", "#.*"));
    return filters;
}


bool
TextFilterListsEqual(const TextFilterList& left, const TextFilterList& right)
{
    if (left.size() != right.size())
        return false;

    for (size_t i = 0; i < left.size(); i++) {
        if (left[i].active != right[i].active
            || left[i].name != right[i].name
            || left[i].value != right[i].value) {
            return false;
        }
    }
    return true;
}


status_t
AddTextFiltersToMessage(BMessage* message, const TextFilterList& filters)
{
    return AddPreferenceListToMessage(message, TextFilterMessageKeys(),
        filters);
}


status_t
ReadTextFiltersFromMessage(const BMessage* message, TextFilterList& filters)
{
    return ReadPreferenceListFromMessage(message, TextFilterMessageKeys(),
        filters);
}
