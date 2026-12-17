#ifndef FILENAME_FILTERS_H
#define FILENAME_FILTERS_H

#include <Message.h>
#include <String.h>

#include <vector>


struct FilenameFilter {
						FilenameFilter();
						FilenameFilter(bool active, const char* name,
							const char* pattern);

	bool				active;
	BString				name;
	BString				pattern;
};

typedef std::vector<FilenameFilter> FilenameFilterList;


FilenameFilterList	DefaultFilenameFilters();

// Each pattern is a list of shell-style wildcards separated by spaces.
bool				WildcardMatch(const char* pattern, const char* text);
bool				FilenameFilterMatches(const FilenameFilter& filter,
						const char* fileName);
bool				FilenameFiltersExclude(const FilenameFilterList& filters,
						const char* fileName);

status_t			AddFilenameFiltersToMessage(BMessage* message,
						const FilenameFilterList& filters);
status_t			ReadFilenameFiltersFromMessage(const BMessage* message,
						FilenameFilterList& filters);

#endif	// FILENAME_FILTERS_H
