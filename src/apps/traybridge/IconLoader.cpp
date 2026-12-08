/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */


#include "IconLoader.h"

#include <dirent.h>
#include <stdio.h>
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


// The size an icon has when its folder does not say: an SVG is drawn at any
// size, an image outside a size folder is as large as it is.
const int kScalableIconSize = 1024;


int
icon_size_of(const std::string& directory)
{
	// A theme keeps its images in folders such as "48x48" or "scalable", and
	// every image in one of those folders is that size.
	std::string::size_type slash = directory.find_last_of('/');
	std::string name = slash == std::string::npos
		? directory : directory.substr(slash + 1);
	if (name == "scalable")
		return kScalableIconSize;

	unsigned width = 0;
	unsigned height = 0;
	if (sscanf(name.c_str(), "%ux%u", &width, &height) == 2)
		return (int)std::min(width, height);

	return 0;
}


bool
icon_file_stem(const char* fileName, std::string& _stem)
{
	std::string file(fileName);
	std::string::size_type dot = file.find_last_of('.');
	if (dot == std::string::npos || dot == 0)
		return false;

	std::string extension = file.substr(dot);
	if (extension != ".png"
#ifdef HAVE_LIBRSVG
		&& extension != ".svg"
#endif
		)
		return false;

	_stem = file.substr(0, dot);
	return true;
}


/*! Every icon a theme folder holds: an icon's name, to the pixel size of each
	image of it, to the image's path. Looking for one name at a time walked the
	whole folder for every name, which made the first icons the Deskbar's search
	menu showed take seconds to find; each folder is listed once instead.
*/
struct ThemeIcons {
	std::map<std::string, std::map<int, std::string> > icons;
};


void
collect_icons(const std::string& directory, int depth, ThemeIcons& icons)
{
	if (depth > 5)
		return;

	GDir* handle = g_dir_open(directory.c_str(), 0, NULL);
	if (handle == NULL)
		return;

	int size = icon_size_of(directory);
	const gchar* entry;
	while ((entry = g_dir_read_name(handle)) != NULL) {
		if (entry[0] == '.')
			continue;

		std::string path = directory + "/" + entry;
		if (g_file_test(path.c_str(), G_FILE_TEST_IS_DIR)) {
			collect_icons(path, depth + 1, icons);
			continue;
		}

		std::string name;
		if (!icon_file_stem(entry, name))
			continue;

		// A folder that holds one size of an icon is listed before the
		// folders that hold the other sizes, so the first image of a size
		// stays the one that is used.
		icons.icons[name].insert(std::make_pair(size, path));
	}
	g_dir_close(handle);
}


const ThemeIcons&
theme_icons(const std::string& directory)
{
	static std::map<std::string, ThemeIcons> themes;

	auto found = themes.find(directory);
	if (found != themes.end())
		return found->second;

	ThemeIcons& icons = themes[directory];
	collect_icons(directory, 0, icons);
	return icons;
}


const std::string*
best_icon_image(const ThemeIcons& icons, const std::string& name, int size)
{
	auto found = icons.icons.find(name);
	if (found == icons.icons.end())
		return NULL;

	const std::map<int, std::string>& images = found->second;
	if (images.empty())
		return NULL;

	// The smallest image at least as large as the icon is drawn, so that it
	// is not blurry; if the theme has none that large, the largest there is.
	auto image = images.lower_bound(size);
	if (image == images.end()) {
		image = images.end();
		--image;
	}

	return &image->second;
}


std::string
find_icon(const char* name, int size)
{
	static std::map<std::string, std::string> cache;
	std::string key = std::string(name) + "@" + std::to_string(size);
	auto found = cache.find(key);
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
				const std::string* image = best_icon_image(
					theme_icons(base + "/" + theme), name, size);
				if (image != NULL) {
					path = *image;
					break;
				}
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
	cache[key] = path;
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
	std::string path = find_icon(name, size);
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