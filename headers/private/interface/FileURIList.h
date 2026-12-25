/*
 * Copyright 2026, Hokku contributors
 * Distributed under the terms of the MIT License.
 *
 * Hokku: local paths from the file lists other Linux applications hand
 * over when files are copied or dragged: "text/uri-list" (RFC 2483) and
 * GNOME's "x-special/gnome-copied-files" ("copy" or "cut", then a URI a
 * line). Header-only, so libbe and the backend plugins share it.
 */
#ifndef _HOKKU_FILE_URI_LIST_H
#define _HOKKU_FILE_URI_LIST_H

#include <ctype.h>
#include <stdlib.h>

#include <sstream>
#include <string>
#include <vector>


namespace BPrivate {


// "file:///home/x/a%20b.png" (or "file://host/...") as a local path; ""
// for anything else
inline std::string
path_for_file_uri(std::string uri)
{
	while (!uri.empty() && (uri[uri.size() - 1] == '\r'
			|| uri[uri.size() - 1] == '\n' || uri[uri.size() - 1] == ' '))
		uri.erase(uri.size() - 1);
	if (uri.compare(0, 7, "file://") != 0)
		return "";
	std::string rest = uri.substr(7);
	size_t slash = rest.find('/');
	if (slash == std::string::npos)
		return "";
	rest = rest.substr(slash);
	std::string path;
	for (size_t i = 0; i < rest.size(); i++) {
		if (rest[i] == '%' && i + 2 < rest.size()
			&& isxdigit((unsigned char)rest[i + 1])
			&& isxdigit((unsigned char)rest[i + 2])) {
			path += (char)strtol(rest.substr(i + 1, 2).c_str(), NULL, 16);
			i += 2;
		} else
			path += rest[i];
	}
	return path;
}


// The local files of a URI list (one URI a line, '#' comments; other
// lines, such as gnome-copied-files' "copy", are skipped)
inline std::vector<std::string>
paths_for_uri_list(const char* data, size_t length)
{
	std::vector<std::string> paths;
	if (data == NULL)
		return paths;
	std::istringstream lines(std::string(data, length));
	std::string line;
	while (std::getline(lines, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		std::string path = path_for_file_uri(line);
		if (!path.empty())
			paths.push_back(path);
	}
	return paths;
}


}	// namespace BPrivate


#endif	// _HOKKU_FILE_URI_LIST_H
