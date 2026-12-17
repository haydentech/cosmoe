#include "FilenameFilters.h"

#include <ctype.h>
#include <string.h>

#include <string>


namespace {

const size_t kMaxPatternExpansions = 256;

char
FoldCase(char c)
{
	if (c >= 'A' && c <= 'Z')
		return c - 'A' + 'a';
	return c;
}


bool
MatchWildcard(const char* pattern, const char* text)
{
	while (*pattern != '\0') {
		if (*pattern == '*') {
			while (*pattern == '*')
				pattern++;
			if (*pattern == '\0')
				return true;
			for (const char* candidate = text;; candidate++) {
				if (MatchWildcard(pattern, candidate))
					return true;
				if (*candidate == '\0')
					break;
			}
			return false;
		}

		if (*pattern == '?') {
			if (*text == '\0')
				return false;
			pattern++;
			text++;
			continue;
		}

		if (*pattern == '[') {
			const char* close = strchr(pattern + 1, ']');
			if (close != NULL) {
				const char* classStart = pattern + 1;
				bool negate = false;
				if (*classStart == '!' || *classStart == '^') {
					negate = true;
					classStart++;
				}
				bool matched = false;
				char value = *text;
				for (const char* cursor = classStart;
					cursor < close && value != '\0';) {
					char low = *cursor++;
					if (cursor < close && *cursor == '-'
						&& cursor + 1 < close) {
						cursor++;
						char high = *cursor++;
						char folded = FoldCase(value);
						if (FoldCase(low) <= folded && folded <= FoldCase(high))
							matched = true;
					} else if (value != '\0'
						&& FoldCase(value) == FoldCase(low)) {
						matched = true;
					}
				}
				if (value == '\0' || matched == negate)
					return false;
				pattern = close + 1;
				text++;
				continue;
			}
		}

		if (*text == '\0' || FoldCase(*pattern) != FoldCase(*text))
			return false;
		pattern++;
		text++;
	}

	return *text == '\0';
}


void
ExpandBraces(const std::string& pattern, std::vector<std::string>& expanded)
{
	if (expanded.size() >= kMaxPatternExpansions)
		return;

	size_t open = pattern.find('{');
	while (open != std::string::npos) {
		int depth = 0;
		size_t close = std::string::npos;
		for (size_t i = open; i < pattern.size(); i++) {
			if (pattern[i] == '{')
				depth++;
			else if (pattern[i] == '}') {
				depth--;
				if (depth == 0) {
					close = i;
					break;
				}
			}
		}
		if (close == std::string::npos)
			break;

		std::string prefix = pattern.substr(0, open);
		std::string content = pattern.substr(open + 1, close - open - 1);
		std::string suffix = pattern.substr(close + 1);

		std::vector<std::string> alternatives;
		depth = 0;
		size_t start = 0;
		for (size_t i = 0; i < content.size(); i++) {
			if (content[i] == '{')
				depth++;
			else if (content[i] == '}')
				depth--;
			else if (content[i] == ',' && depth == 0) {
				alternatives.push_back(content.substr(start, i - start));
				start = i + 1;
			}
		}
		alternatives.push_back(content.substr(start));

		for (const std::string& alternative : alternatives) {
			ExpandBraces(prefix + alternative + suffix, expanded);
			if (expanded.size() >= kMaxPatternExpansions)
				break;
		}
		return;
	}

	expanded.push_back(pattern);
}


bool
MatchToken(const char* token, size_t length, const char* text)
{
	std::vector<std::string> expanded;
	ExpandBraces(std::string(token, length), expanded);
	for (const std::string& pattern : expanded) {
		if (MatchWildcard(pattern.c_str(), text))
			return true;
	}
	return false;
}


bool
MatchPatternList(const char* patterns, const char* text)
{
	if (patterns == NULL || text == NULL)
		return false;

	const char* cursor = patterns;
	while (*cursor != '\0') {
		while (*cursor != '\0' && isspace((unsigned char)*cursor))
			cursor++;
		if (*cursor == '\0')
			break;
		const char* start = cursor;
		while (*cursor != '\0' && !isspace((unsigned char)*cursor))
			cursor++;
		if (MatchToken(start, static_cast<size_t>(cursor - start), text))
			return true;
	}
	return false;
}

}	// namespace


FilenameFilter::FilenameFilter()
	:
	active(false),
	name(),
	pattern()
{
}


FilenameFilter::FilenameFilter(bool active, const char* name, const char* pattern)
	:
	active(active),
	name(name != NULL ? name : ""),
	pattern(pattern != NULL ? pattern : "")
{
}


FilenameFilterList
DefaultFilenameFilters()
{
	FilenameFilterList filters;
	filters.push_back(FilenameFilter(true, "Backups",
		"*#* #*#*~* *~ *.{orig,bak,swp}"));
	filters.push_back(FilenameFilter(true, "OS-specific metadata",
		"._* .DS_Store .Spotlight-V100 .Trashes Thumbs.db Desktop.ini"));
	filters.push_back(FilenameFilter(true, "Version Control",
		".MTN .bzr .svn .hg .fslckout _FOSSIL_ .fos CVS _darcs .git .svn .osc"));
	filters.push_back(FilenameFilter(true, "Binaries",
		"*.{pyc,a,obj,o,so,la,lib,dll,exe}"));
	filters.push_back(FilenameFilter(false, "Media",
		"*.{jpg,gif,png,bmp,wav,mp3,ogg,flac,avi,mpg,xcf,xpm}"));
	filters.push_back(FilenameFilter(true, "Cosmoe Build Dir", "builddir*"));
	return filters;
}


bool
WildcardMatch(const char* pattern, const char* text)
{
	if (pattern == NULL || text == NULL)
		return false;

	std::vector<std::string> expanded;
	ExpandBraces(pattern, expanded);
	for (const std::string& candidate : expanded) {
		if (MatchWildcard(candidate.c_str(), text))
			return true;
	}
	return false;
}


bool
FilenameFilterMatches(const FilenameFilter& filter, const char* fileName)
{
	if (!filter.active || fileName == NULL || fileName[0] == '\0')
		return false;

	return MatchPatternList(filter.pattern.String(), fileName);
}


bool
FilenameFiltersExclude(const FilenameFilterList& filters, const char* fileName)
{
	for (const FilenameFilter& filter : filters) {
		if (FilenameFilterMatches(filter, fileName))
			return true;
	}
	return false;
}


status_t
AddFilenameFiltersToMessage(BMessage* message, const FilenameFilterList& filters)
{
	if (message == NULL)
		return B_BAD_VALUE;

	status_t status = message->AddInt32("filename_filter_count",
		static_cast<int32>(filters.size()));
	for (size_t i = 0; status == B_OK && i < filters.size(); i++) {
		BMessage entry;
		status = entry.AddBool("active", filters[i].active);
		if (status == B_OK)
			status = entry.AddString("name", filters[i].name.String());
		if (status == B_OK)
			status = entry.AddString("pattern", filters[i].pattern.String());
		if (status == B_OK)
			status = message->AddMessage("filename_filter", &entry);
	}
	return status;
}


status_t
ReadFilenameFiltersFromMessage(const BMessage* message,
	FilenameFilterList& filters)
{
	if (message == NULL)
		return B_BAD_VALUE;

	int32 count;
	if (message->FindInt32("filename_filter_count", &count) != B_OK)
		return B_ENTRY_NOT_FOUND;
	if (count < 0)
		count = 0;

	filters.clear();
	for (int32 i = 0; i < count; i++) {
		BMessage entry;
		if (message->FindMessage("filename_filter", i, &entry) != B_OK)
			break;
		const char* name = NULL;
		const char* pattern = NULL;
		bool active = false;
		if (entry.FindString("name", &name) != B_OK
			|| entry.FindString("pattern", &pattern) != B_OK) {
			continue;
		}
		entry.FindBool("active", &active);
		filters.push_back(FilenameFilter(active, name, pattern));
	}
	return B_OK;
}
