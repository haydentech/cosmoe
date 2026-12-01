/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */
#ifndef ICON_LOADER_H
#define ICON_LOADER_H


#include <cairo.h>
#include <glib.h>


class BBitmap;


namespace IconLoader {

cairo_surface_t* LoadFile(const char* path, int size);
cairo_surface_t* LoadNamed(const char* name, int size);
BBitmap* MakeBitmap(cairo_surface_t* icon, int size);

} // namespace IconLoader


#endif // ICON_LOADER_H