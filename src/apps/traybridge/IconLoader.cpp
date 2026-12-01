/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */


#include "IconLoader.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#ifdef HAVE_LIBRSVG
#include <librsvg/rsvg.h>
#endif

#include <Bitmap.h>


namespace {

bool
file_exists(const std::string& path)
{
	return g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR);
}


bool
find_icon_in_directory(const std::string& directory, const char* name,
	int depth, std::string& result)
{
	if (depth > 5)
		return false;

	const char* extensions[] = { ".png",
#ifdef HAVE_LIBRSVG
		".svg",
#endif
		NULL };
	for (const char** extension = extensions; *extension != NULL; extension++) {
		std::string candidate = directory + "/" + name + *extension;
		if (file_exists(candidate)) {
			result = candidate;
			return true;
		}
	}

	GDir* handle = g_dir_open(directory.c_str(), 0, NULL);
	if (handle == NULL)
		return false;
	const gchar* entry;
	while ((entry = g_dir_read_name(handle)) != NULL) {
		std::string path = directory + "/" + entry;
		if (g_file_test(path.c_str(), G_FILE_TEST_IS_DIR)
			&& find_icon_in_directory(path, name, depth + 1, result)) {
			g_dir_close(handle);
			return true;
		}
	}
	g_dir_close(handle);
	return false;
}


std::string
find_icon(const char* name)
{
	static std::map<std::string, std::string> cache;
	auto found = cache.find(name);
	if (found != cache.end())
		return found->second;

	std::vector<std::string> bases;
	const char* home = g_get_home_dir();
	if (home != NULL)
		bases.push_back(std::string(home) + "/.icons");
	bases.push_back(std::string(g_get_user_data_dir()) + "/icons");
	for (const gchar* const* dir = g_get_system_data_dirs(); *dir != NULL; dir++)
		bases.push_back(std::string(*dir) + "/icons");

	std::vector<std::string> themes;
	const char* selected = getenv("HOKKU_ICON_THEME");
	if (selected != NULL && selected[0] != '\0')
		themes.push_back(selected);
	else {
		const char* desktop = getenv("XDG_CURRENT_DESKTOP");
		themes.push_back(desktop != NULL && strstr(desktop, "KDE") != NULL
			? "breeze" : "Adwaita");
	}
	themes.push_back("hicolor");
	themes.push_back("breeze");
	themes.push_back("Adwaita");

	std::string path;
	if (name[0] == '/')
		path = file_exists(name) ? name : "";
	else {
		for (const std::string& base : bases) {
			for (const std::string& theme : themes) {
				if (find_icon_in_directory(base + "/" + theme, name, 0, path))
					break;
			}
			if (!path.empty())
				break;
		}
		if (path.empty()) {
			for (const char* extension : { ".png", ".svg" }) {
				std::string candidate = std::string("/usr/share/pixmaps/")
					+ name + extension;
				if (file_exists(candidate)) {
					path = candidate;
					break;
				}
			}
		}
	}
	cache[name] = path;
	return path;
}

} // namespace


namespace IconLoader {


cairo_surface_t*
LoadFile(const char* path, int size)
{
	if (path == NULL || path[0] == '\0')
		return NULL;

#ifdef HAVE_LIBRSVG
	if (g_str_has_suffix(path, ".svg") || g_str_has_suffix(path, ".svgz")) {
		RsvgHandle* handle = rsvg_handle_new_from_file(path, NULL);
		if (handle == NULL)
			return NULL;
		cairo_surface_t* surface = cairo_image_surface_create(
			CAIRO_FORMAT_ARGB32, size, size);
		cairo_t* context = cairo_create(surface);
		RsvgRectangle viewport = { 0, 0, (double)size, (double)size };
		gboolean rendered = rsvg_handle_render_document(handle, context,
			&viewport, NULL);
		cairo_destroy(context);
		g_object_unref(handle);
		if (!rendered) {
			cairo_surface_destroy(surface);
			return NULL;
		}
		return surface;
	}
#endif

	cairo_surface_t* surface = cairo_image_surface_create_from_png(path);
	if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surface);
		return NULL;
	}
	return surface;
}


cairo_surface_t*
LoadNamed(const char* name, int size)
{
	if (name == NULL || name[0] == '\0')
		return NULL;
	std::string path = find_icon(name);
	return path.empty() ? NULL : LoadFile(path.c_str(), size);
}


BBitmap*
MakeBitmap(cairo_surface_t* icon, int size)
{
	if (icon == NULL || size <= 0)
		return NULL;

	cairo_surface_t* target = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
		size, size);
	cairo_t* context = cairo_create(target);
	int width = cairo_image_surface_get_width(icon);
	int height = cairo_image_surface_get_height(icon);
	if (width > 0 && height > 0) {
		double scale = std::min((double)size / width, (double)size / height);
		cairo_save(context);
		cairo_translate(context, (size - width * scale) / 2,
			(size - height * scale) / 2);
		cairo_scale(context, scale, scale);
		cairo_set_source_surface(context, icon, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(context), CAIRO_FILTER_GOOD);
		cairo_paint(context);
		cairo_restore(context);
	}
	cairo_destroy(context);
	cairo_surface_flush(target);

	BBitmap* bitmap = new BBitmap(BRect(0, 0, size - 1, size - 1), B_RGBA32);
	if (bitmap->InitCheck() != B_OK) {
		delete bitmap;
		cairo_surface_destroy(target);
		return NULL;
	}

	const unsigned char* source = cairo_image_surface_get_data(target);
	int sourceStride = cairo_image_surface_get_stride(target);
	uint8* dest = (uint8*)bitmap->Bits();
	int32 destStride = bitmap->BytesPerRow();
	for (int y = 0; y < size; y++) {
		const uint32_t* in = (const uint32_t*)(source + y * sourceStride);
		uint8* out = dest + y * destStride;
		for (int x = 0; x < size; x++) {
			uint32_t pixel = in[x];
			uint32_t alpha = pixel >> 24;
			uint32_t red = (pixel >> 16) & 0xff;
			uint32_t green = (pixel >> 8) & 0xff;
			uint32_t blue = pixel & 0xff;
			if (alpha != 0 && alpha != 255) {
				red = std::min<uint32_t>(255, red * 255 / alpha);
				green = std::min<uint32_t>(255, green * 255 / alpha);
				blue = std::min<uint32_t>(255, blue * 255 / alpha);
			}
			out[x * 4 + 0] = blue;
			out[x * 4 + 1] = green;
			out[x * 4 + 2] = red;
			out[x * 4 + 3] = alpha;
		}
	}
	cairo_surface_destroy(target);
	return bitmap;
}


} // namespace IconLoader