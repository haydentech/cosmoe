/*
 * Copyright © 2008 Kristian Høgsberg
 * Copyright © 2012-2013 Collabora, Ltd.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "config.h"

#include <stdbool.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>
#include <assert.h>
#include <time.h>
#include <cairo.h>
#include <sys/mman.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <sys/eventfd.h>
#include <stdbool.h>


#include <xkbcommon/xkbcommon.h>
#ifdef HAVE_XKBCOMMON_COMPOSE
#include <xkbcommon/xkbcommon-compose.h>
#endif
#include <wayland-cursor.h>

/* Wayland pointer buttons use the Linux input event codes. */
#ifndef BTN_LEFT
#define BTN_LEFT 0x110
#endif
#ifndef BTN_RIGHT
#define BTN_RIGHT 0x111
#endif
#include <wayland-client.h>
#include "shared/cairo-util.h"
#include "shared/helpers.h"
#include "shared/xalloc.h"
#include <zalloc.h>
#include "xdg-shell-client-protocol.h"
#include "protocol/xdg-decoration-unstable-v1-client-protocol.h"
#include "protocol/wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"
#include "protocol/wlr-layer-shell-unstable-v1-client-protocol.h"
#include "color-management-v1-client-protocol.h"
#include "text-cursor-position-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "pointer-constraints-unstable-v1-client-protocol.h"
#include "relative-pointer-unstable-v1-client-protocol.h"
#include "tablet-unstable-v2-client-protocol.h"
#include "shared/os-compatibility.h"
#include "shared/string-helpers.h"
#include "matrix.h"

enum {
	COSMOE_WINDOW_FLAG_NOT_MOVABLE = 0x00000001,
	COSMOE_WINDOW_FLAG_NOT_RESIZABLE = 0x00000002,
	COSMOE_WINDOW_FLAG_NOT_CLOSABLE = 0x00000020,
	COSMOE_WINDOW_FLAG_NOT_ZOOMABLE = 0x00000040
};

enum {
	COSMOE_WINDOW_LOOK_DESKTOP = 4,
	COSMOE_WINDOW_FEEL_MODAL_APP = 1,
	COSMOE_WINDOW_FEEL_MODAL_SUBSET = 2,
	COSMOE_WINDOW_FEEL_MODAL_ALL = 3,
	COSMOE_WINDOW_FEEL_FLOATING_APP = 4,
	COSMOE_WINDOW_FEEL_DESKTOP = 1024
};

#include "window.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "CosmoeBackendAPI.h"

#define ZWP_RELATIVE_POINTER_MANAGER_V1_VERSION 1
#define ZWP_POINTER_CONSTRAINTS_V1_VERSION 1
#define ZWLR_FOREIGN_TOPLEVEL_MANAGER_V1_VERSION 3

#define DEFAULT_XCURSOR_SIZE 32
#define CUSTOM_CURSOR_BASE 1000
#define MAX_CUSTOM_CURSORS 256

/* Forward declarations for listeners */
static const struct xdg_popup_listener xdg_popup_listener;
static const struct zwlr_layer_surface_v1_listener layer_surface_listener;

#define COSMOE_PANEL_NAMESPACE "cosmoe-panel"

static int window_uses_panel_flags(uint32_t flags);
static uint32_t window_panel_placement_from_flags(uint32_t flags);
static void window_apply_panel_state(struct window *window);
static void window_apply_desktop_state(struct window *window);
static void window_destroy_layer_surface(struct window *window);
void window_show(struct window *window);
void window_hide(struct window *window);
static void window_apply_decoration_mode(struct window *window);
static void window_sync_parent(struct window *window);
static void display_notify_screen_change(struct display *display,
	struct output *changedOutput);

struct shm_pool;

struct global {
	uint32_t name;
	char *interface;
	uint32_t version;
	struct wl_list link;
};

struct display {
	struct wl_display *display;
	struct wl_registry *registry;
	struct wl_compositor *compositor;
	struct wl_subcompositor *subcompositor;
	struct zwlr_foreign_toplevel_manager_v1 *foreign_toplevel_manager;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct wl_shm *shm;
	struct wl_data_device_manager *data_device_manager;
	struct text_cursor_position *text_cursor_position;
	struct zwp_text_input_manager_v3 *text_input_manager;
	struct xdg_wm_base *xdg_shell;
	struct zxdg_decoration_manager_v1 *decoration_manager;
	struct xx_color_manager_v4 *color_manager;
	struct zwp_tablet_manager_v2 *tablet_manager;
	struct zwp_relative_pointer_manager_v1 *relative_pointer_manager;
	struct zwp_pointer_constraints_v1 *pointer_constraints;
	uint32_t serial;

	uint32_t color_manager_features;
	uint32_t color_manager_rendering_intents;

	int display_fd;
	bool display_fd_was_read;
	uint32_t display_fd_events;
	struct task display_task;

	int epoll_fd;
	struct wl_list deferred_list;

	int running;

	struct wl_list global_list;
	struct wl_list foreign_toplevel_list;
	struct wl_list foreign_app_list;
	struct wl_list window_list;
	struct wl_list input_list;
	struct wl_list output_list;
	/* the screen while there is no output (see display_get_screen_dimensions) */
	struct rectangle last_screen;
	struct wl_list popup_callback_data_list;
	struct wl_list deferred_widget_deletion_list;
	struct wl_list deferred_window_deletion_list;

	struct theme *theme;

	struct wl_cursor_theme *cursor_theme;
	struct wl_cursor **cursors;

	display_output_handler_t output_configure_handler;
	display_global_handler_t global_handler;
	display_global_handler_t global_handler_remove;
	display_app_watcher_t app_watcher;
	void *app_watcher_user_data;

	void *user_data;
	int32_t backend_port;
	int32_t app_port;
	int32_t next_foreign_team_id;
	uint32_t next_foreign_toplevel_id;
	int32_t next_window_info_id;

	struct xkb_context *xkb_context;

	/* A hack to get text extents for tooltips */
	cairo_surface_t *dummy_surface;
	void *dummy_surface_data;

	int data_device_manager_version;
	struct wp_viewporter *viewporter;
	struct wp_fractional_scale_manager_v1 *fractional_scale_manager;

	/* Clipboard change notification */
	display_clipboard_change_handler_t clipboard_change_handler;
	void *clipboard_change_user_data;
	bool clipboard_owned;
	bool clipboard_lost;
};

struct foreign_app {
	struct wl_list link;
	int32_t team_id;
	int32_t ref_count;
	char *identifier;
	char *app_id;
	char *title;
};

struct foreign_toplevel {
	struct display *display;
	struct zwlr_foreign_toplevel_handle_v1 *handle;
	struct foreign_app *app;
	int32_t info_id;
	char *fallback_id;
	char *title;
	char *app_id;
	bool is_minimized;
	bool announced;
	struct wl_list link;
};

static void display_clear_foreign_toplevel_state(struct display *display,
	bool notify_watcher);

static void
replace_owned_string(char **slot, const char *value)
{
	char *copy = NULL;

	if (value != NULL && value[0] != '\0') {
		copy = strdup(value);
		if (copy == NULL)
			return;
	}

	free(*slot);
	*slot = copy;
}

static void
display_notify_app_watcher(struct display *display, int32_t event,
	int32_t team_id)
{
	if (display->app_watcher == NULL)
		return;

	display->app_watcher(display, event, team_id,
		display->app_watcher_user_data);
}

static void
foreign_app_destroy(struct foreign_app *app)
{
	if (app == NULL)
		return;

	wl_list_remove(&app->link);
	free(app->identifier);
	free(app->app_id);
	free(app->title);
	free(app);
}

static struct foreign_app *
display_find_foreign_app_by_identifier(struct display *display,
	const char *identifier)
{
	struct foreign_app *app;

	if (identifier == NULL || identifier[0] == '\0')
		return NULL;

	wl_list_for_each(app, &display->foreign_app_list, link) {
		if (strcmp(app->identifier, identifier) == 0)
			return app;
	}

	return NULL;
}

static struct foreign_app *
display_find_foreign_app_by_team(struct display *display, int32_t team_id)
{
	struct foreign_app *app;

	wl_list_for_each(app, &display->foreign_app_list, link) {
		if (app->team_id == team_id)
			return app;
	}

	return NULL;
}

static struct foreign_app *
display_get_or_create_foreign_app(struct display *display,
	const char *identifier)
{
	struct foreign_app *app;

	app = display_find_foreign_app_by_identifier(display, identifier);
	if (app != NULL)
		return app;

	app = zalloc(sizeof(*app));
	if (app == NULL)
		return NULL;

	app->identifier = strdup(identifier);
	if (app->identifier == NULL) {
		free(app);
		return NULL;
	}

	app->team_id = display->next_foreign_team_id--;
	wl_list_insert(display->foreign_app_list.prev, &app->link);
	return app;
}

static char *
foreign_toplevel_make_fallback_id(struct display *display)
{
	char buffer[64];

	snprintf(buffer, sizeof(buffer), "wayland-toplevel-%u",
		(unsigned int)display->next_foreign_toplevel_id++);
	return strdup(buffer);
}

static const char *
foreign_toplevel_identifier(const struct foreign_toplevel *toplevel)
{
	if (toplevel->app_id != NULL && toplevel->app_id[0] != '\0')
		return toplevel->app_id;

	return toplevel->fallback_id;
}

static void
foreign_app_update_metadata(struct foreign_app *app,
	const struct foreign_toplevel *toplevel)
{
	const char *name = NULL;

	if (toplevel->app_id != NULL && toplevel->app_id[0] != '\0')
		replace_owned_string(&app->app_id, toplevel->app_id);

	if (toplevel->title != NULL && toplevel->title[0] != '\0')
		name = toplevel->title;
	else if (app->app_id != NULL && app->app_id[0] != '\0')
		name = app->app_id;
	else if (app->identifier != NULL && app->identifier[0] != '\0')
		name = app->identifier;

	if (name != NULL)
		replace_owned_string(&app->title, name);
}

static void
foreign_toplevel_detach_app(struct foreign_toplevel *toplevel,
	bool notify_watcher)
{
	struct foreign_app *app;

	if (toplevel == NULL || toplevel->app == NULL)
		return;

	app = toplevel->app;
	toplevel->app = NULL;
	if (--app->ref_count > 0)
		return;

	if (notify_watcher) {
		display_notify_app_watcher(toplevel->display,
			DISPLAY_APP_WATCH_QUIT, app->team_id);
	}

	foreign_app_destroy(app);
}

static void
foreign_toplevel_sync_app(struct foreign_toplevel *toplevel)
{
	struct foreign_app *app;
	const char *identifier;

	if (toplevel == NULL)
		return;

	identifier = foreign_toplevel_identifier(toplevel);
	if (identifier == NULL || identifier[0] == '\0')
		return;

	app = display_get_or_create_foreign_app(toplevel->display, identifier);
	if (app == NULL)
		return;

	if (toplevel->app != app) {
		foreign_toplevel_detach_app(toplevel, true);
		toplevel->app = app;
		if (app->ref_count++ == 0) {
			display_notify_app_watcher(toplevel->display,
				DISPLAY_APP_WATCH_LAUNCHED, app->team_id);
		}
	}

	foreign_app_update_metadata(app, toplevel);
}

static void
foreign_toplevel_destroy(struct foreign_toplevel *toplevel,
	bool notify_watcher)
{
	if (toplevel == NULL)
		return;

	foreign_toplevel_detach_app(toplevel, notify_watcher);
	if (toplevel->handle != NULL)
		zwlr_foreign_toplevel_handle_v1_destroy(toplevel->handle);
	wl_list_remove(&toplevel->link);
	free(toplevel->fallback_id);
	free(toplevel->title);
	free(toplevel->app_id);
	free(toplevel);
}

static void
foreign_toplevel_handle_title(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle, const char *title)
{
	struct foreign_toplevel *toplevel = data;
	(void)handle;

	replace_owned_string(&toplevel->title, title);
}

static void
foreign_toplevel_handle_app_id(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle, const char *app_id)
{
	struct foreign_toplevel *toplevel = data;
	(void)handle;

	replace_owned_string(&toplevel->app_id, app_id);
}

static void
foreign_toplevel_handle_output_enter(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle, struct wl_output *output)
{
	(void)data;
	(void)handle;
	(void)output;
}

static void
foreign_toplevel_handle_output_leave(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle, struct wl_output *output)
{
	(void)data;
	(void)handle;
	(void)output;
}

static void
foreign_toplevel_handle_state(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle, struct wl_array *state)
{
	struct foreign_toplevel *toplevel = data;
	uint32_t *entry;

	(void)handle;

	toplevel->is_minimized = false;
	wl_array_for_each(entry, state) {
		if (*entry == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED) {
			toplevel->is_minimized = true;
			break;
		}
	}
}

static void
foreign_toplevel_handle_done(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	struct foreign_toplevel *toplevel = data;
	(void)handle;

	toplevel->announced = true;
	foreign_toplevel_sync_app(toplevel);
}

static void
foreign_toplevel_handle_closed(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	struct foreign_toplevel *toplevel = data;
	(void)handle;

	foreign_toplevel_destroy(toplevel, true);
}

static void
foreign_toplevel_handle_parent(void *data,
	struct zwlr_foreign_toplevel_handle_v1 *handle,
	struct zwlr_foreign_toplevel_handle_v1 *parent)
{
	(void)data;
	(void)handle;
	(void)parent;
}

static const struct zwlr_foreign_toplevel_handle_v1_listener
foreign_toplevel_listener = {
	.title = foreign_toplevel_handle_title,
	.app_id = foreign_toplevel_handle_app_id,
	.output_enter = foreign_toplevel_handle_output_enter,
	.output_leave = foreign_toplevel_handle_output_leave,
	.state = foreign_toplevel_handle_state,
	.done = foreign_toplevel_handle_done,
	.closed = foreign_toplevel_handle_closed,
	.parent = foreign_toplevel_handle_parent,
};

static void
foreign_toplevel_manager_handle_toplevel(void *data,
	struct zwlr_foreign_toplevel_manager_v1 *manager,
	struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	struct display *display = data;
	struct foreign_toplevel *toplevel;

	(void)manager;

	toplevel = zalloc(sizeof(*toplevel));
	if (toplevel == NULL) {
		zwlr_foreign_toplevel_handle_v1_destroy(handle);
		return;
	}
	toplevel->info_id = display->next_window_info_id--;

	toplevel->display = display;
	toplevel->handle = handle;
	toplevel->fallback_id = foreign_toplevel_make_fallback_id(display);
	if (toplevel->fallback_id == NULL) {
		zwlr_foreign_toplevel_handle_v1_destroy(handle);
		free(toplevel);
		return;
	}

	wl_list_insert(display->foreign_toplevel_list.prev, &toplevel->link);
	zwlr_foreign_toplevel_handle_v1_add_listener(handle,
		&foreign_toplevel_listener, toplevel);
}

static void
foreign_toplevel_manager_handle_finished(void *data,
	struct zwlr_foreign_toplevel_manager_v1 *manager)
{
	struct display *display = data;
	(void)manager;

	display->foreign_toplevel_manager = NULL;
	display_clear_foreign_toplevel_state(display, true);
}

static const struct zwlr_foreign_toplevel_manager_v1_listener
foreign_toplevel_manager_listener = {
	.toplevel = foreign_toplevel_manager_handle_toplevel,
	.finished = foreign_toplevel_manager_handle_finished,
};

static void
display_clear_foreign_toplevel_state(struct display *display,
	bool notify_watcher)
{
	struct foreign_toplevel *toplevel;
	struct foreign_toplevel *toplevel_tmp;
	struct foreign_app *app;
	struct foreign_app *app_tmp;

	wl_list_for_each_safe(toplevel, toplevel_tmp,
		&display->foreign_toplevel_list, link) {
		foreign_toplevel_destroy(toplevel, notify_watcher);
	}

	wl_list_for_each_safe(app, app_tmp, &display->foreign_app_list, link)
		foreign_app_destroy(app);
}

struct tablet {
	struct zwp_tablet_v2 *tablet;
	char *name;
	int32_t vid;
	int32_t pid;

	void *user_data;

	struct wl_list link;
};

struct tablet_tool {
	struct zwp_tablet_tool_v2 *tool;
	struct input *input;
	void *user_data;
	struct wl_list link;
	struct tablet *current_tablet;
	struct window *focus;
	struct widget *focus_widget;
	uint32_t enter_serial;
	uint32_t cursor_serial;
	int current_cursor;
	struct wl_surface *cursor_surface;
	uint32_t cursor_anim_start;
	struct wl_callback *cursor_frame_cb;

	enum zwp_tablet_tool_v2_type type;
	uint64_t serial;
	uint64_t hwid;

	double sx, sy;
};

struct window_output {
	struct output *output;
	struct wl_list link;
};

struct toysurface {
	/*
	 * Prepare the surface for drawing. Ensure there is a surface
	 * of the right size available for rendering, and return it.
	 * dx,dy are the x,y of wl_surface.attach.
	 * width,height are the new buffer size.
	 * If flags has SURFACE_HINT_RESIZE set, the user is
	 * doing continuous resizing.
	 * Returns the Cairo surface to draw to.
	 */
	cairo_surface_t *(*prepare)(struct toysurface *base, int dx, int dy,
				    int32_t width, int32_t height, uint32_t flags,
				    enum wl_output_transform buffer_transform, int32_t buffer_scale);

	/*
	 * Post the surface to the server, returning the server allocation
	 * rectangle. The Cairo surface from prepare() must be destroyed
	 * after calling this.
	 */
	void (*swap)(struct toysurface *base,
		     enum wl_output_transform buffer_transform, int32_t buffer_scale,
		     struct rectangle *server_allocation);

	/*
	 * Destroy the toysurface, including the Cairo surface, any
	 * backing storage, and the Wayland protocol objects.
	 */
	void (*destroy)(struct toysurface *base);
};

struct surface {
	struct window *window;

	struct wl_surface *surface;
	struct wl_subsurface *subsurface;
	int synchronized;
	int synchronized_default;
	struct toysurface *toysurface;
	struct widget *widget;
	int redraw_needed;
	struct wl_callback *frame_cb;
	uint32_t last_time;

	struct xx_color_management_surface_v4 *cm_surface;

	struct rectangle allocation;
	struct rectangle server_allocation;

	struct wl_region *input_region;
	struct wl_region *opaque_region;

	enum window_buffer_type buffer_type;
	enum wl_output_transform buffer_transform;
	int32_t buffer_scale;
	int32_t scale_percent;
	int32_t preferred_scale_percent;

	cairo_surface_t *cairo_surface;

	struct wl_list link;
	struct wp_viewport *viewport;
	struct wp_fractional_scale_v1 *fractional_scale;
};

struct window {
	struct display *display;
	struct wl_list window_output_list;
	/* a popup's parent, and where the compositor placed it (relative to
	 * the parent's window geometry, once popup_placed): it may have
	 * flipped or slid it from where we asked */
	struct window *popup_parent;
	int popup_x, popup_y;
	bool popup_placed;
	char *title;
	char *appid;
	struct rectangle saved_allocation;
	struct rectangle min_allocation;
	struct rectangle max_allocation;
	struct rectangle pending_allocation;
	struct rectangle last_geometry;
	int x, y;
	uint32_t cosmoe_flags;
	uint32_t panel_placement;
	uint32_t look;
	uint32_t feel;
	int desktop_mode;
	int always_on_top;
	int redraw_inhibited;
	int redraw_needed;
	int redraw_task_scheduled;
	struct task redraw_task;
	struct task close_task;
	int resize_needed;
	int custom;
	int hidden;   /* 1 = no xdg_surface/toplevel, not visible */
	int focused;

	int resizing;

	int fullscreen;
	int maximized;

	window_key_handler_t key_handler;
	window_text_input_handler_t text_input_handler;
	pthread_mutex_t text_input_lock;
	bool text_input_want_enabled;
	uint32_t text_input_enable_serial;
	bool text_input_caret_valid;
	int32_t text_input_caret_x;
	int32_t text_input_caret_y;
	int32_t text_input_caret_width;
	int32_t text_input_caret_height;
	window_keyboard_focus_handler_t keyboard_focus_handler;
	void (*focus_handler)(struct window* window, bool focused, void* user_data);
	void *focus_user_data;
	window_data_handler_t data_handler;
	window_drop_handler_t drop_handler;
	window_drag_end_handler_t drag_end_handler;
	window_close_handler_t close_handler;
	window_screen_handler_t screen_handler;
	window_fullscreen_handler_t fullscreen_handler;
	window_output_handler_t output_handler;
	window_state_changed_handler_t state_changed_handler;

	window_locked_pointer_motion_handler_t locked_pointer_motion_handler;

	struct surface *main_surface;
	struct zwlr_layer_surface_v1 *layer_surface;
	/* configured: it has been configured, so it was shown; lost: the
	 * compositor dropped it with its output, to make again on another */
	int layer_surface_configured;
	int layer_surface_lost;
	struct xdg_surface *xdg_surface;
	struct xdg_toplevel *xdg_toplevel;
	struct zxdg_toplevel_decoration_v1 *xdg_toplevel_decoration;
	uint32_t decoration_mode;
	struct xdg_popup *xdg_popup;
	struct menu *popup_menu;
	struct popup_callback_data *popup_callback_data;
	struct wl_seat *popup_grab_seat;
	uint32_t popup_grab_serial;

	struct window *parent;
	struct window *last_parent;

	struct window_frame *frame;

	/* struct surface::link, contains also main_surface */
	struct wl_list subsurface_list;

	struct zwp_relative_pointer_v1 *relative_pointer;
	struct zwp_locked_pointer_v1 *locked_pointer;
	bool pointer_locked;
	locked_pointer_locked_handler_t pointer_locked_handler;
	locked_pointer_unlocked_handler_t pointer_unlocked_handler;
	confined_pointer_confined_handler_t pointer_confined_handler;
	confined_pointer_unconfined_handler_t pointer_unconfined_handler;

	struct zwp_confined_pointer_v1 *confined_pointer;
	struct widget *confined_widget;
	bool confined;

	void *user_data;
	struct wl_list link;
	struct wl_list delete_link;
	void (*move_handler)(struct window* window, int x, int y, void* user_data);
	void *move_user_data;
	void (*move_start_handler)(struct window* window, void* user_data);
	void *move_start_user_data;

	int32_t token;  /* BWindow object token for PortLink window identification */
	struct widget *topview_widget;
};

static int
window_is_modal(const struct window *window)
{
	return window->feel == COSMOE_WINDOW_FEEL_MODAL_APP
		|| window->feel == COSMOE_WINDOW_FEEL_MODAL_SUBSET
		|| window->feel == COSMOE_WINDOW_FEEL_MODAL_ALL;
}

static int
window_has_visible_modal_child(struct window *window)
{
	struct window *candidate;

	if (window == NULL)
		return 0;

	wl_list_for_each(candidate, &window->display->window_list, link) {
		if (candidate->parent == window && !candidate->hidden
			&& candidate->feel == COSMOE_WINDOW_FEEL_MODAL_APP)
			return 1;
	}

	return 0;
}


struct widget {
	struct window *window;
	struct surface *surface;
	struct tooltip *tooltip;
	struct wl_list child_list;
	struct wl_list link;
	struct wl_list delete_link;
	struct rectangle allocation;
	widget_resize_handler_t resize_handler;
	widget_redraw_handler_t redraw_handler;
	widget_enter_handler_t enter_handler;
	widget_leave_handler_t leave_handler;
	widget_motion_handler_t motion_handler;
	widget_idle_handler_t idle_handler;
	widget_button_handler_t button_handler;
	widget_touch_down_handler_t touch_down_handler;
	widget_touch_up_handler_t touch_up_handler;
	widget_touch_motion_handler_t touch_motion_handler;
	widget_touch_frame_handler_t touch_frame_handler;
	widget_touch_cancel_handler_t touch_cancel_handler;
	widget_axis_handler_t axis_handler;
	widget_pointer_frame_handler_t pointer_frame_handler;
	widget_axis_source_handler_t axis_source_handler;
	widget_axis_stop_handler_t axis_stop_handler;
	widget_axis_discrete_handler_t axis_discrete_handler;
	widget_tablet_tool_motion_handler_t tablet_tool_motion_handler;
	widget_tablet_tool_up_handler_t tablet_tool_up_handler;
	widget_tablet_tool_down_handler_t tablet_tool_down_handler;
	widget_tablet_tool_pressure_handler_t tablet_tool_pressure_handler;
	widget_tablet_tool_distance_handler_t tablet_tool_distance_handler;
	widget_tablet_tool_tilt_handler_t tablet_tool_tilt_handler;
	widget_tablet_tool_rotation_handler_t tablet_tool_rotation_handler;
	widget_tablet_tool_slider_handler_t tablet_tool_slider_handler;
	widget_tablet_tool_wheel_handler_t tablet_tool_wheel_handler;
	widget_tablet_tool_proximity_in_handler_t tablet_tool_prox_in_handler;
	widget_tablet_tool_proximity_out_handler_t tablet_tool_prox_out_handler;
	widget_tablet_tool_button_handler_t tablet_tool_button_handler;
	widget_tablet_tool_frame_handler_t tablet_tool_frame_handler;
	void *user_data;
	int opaque;
	int tooltip_count;
	int default_cursor;
	int default_tablet_cursor;
	/* If this is set to false then no cairo surface will be
	 * created before redrawing the surface. This is useful if the
	 * redraw handler is going to do completely custom rendering
	 * such as using EGL directly */
	int use_cairo;
	int viewport_dest_width;
	int viewport_dest_height;
};

struct touch_point {
	int32_t id;
	float x, y;
	struct widget *widget;
	struct wl_list link;
};

struct input {
	struct display *display;
	struct wl_seat *seat;
	struct wl_pointer *pointer;
	struct wl_keyboard *keyboard;
	struct wl_touch *touch;
	struct wl_list touch_point_list;
	/* the touch point acting as the left mouse button (see
	 * touch_emulate_down()), if touch_emulating, and the widget it
	 * pressed: kept apart from focus_widget, which belongs to the real
	 * pointer (compositors send it a leave when the screen is touched) */
	bool touch_emulating;
	int32_t touch_emulated_id;
	struct widget *touch_emulated_widget;
	float touch_emulated_x, touch_emulated_y;
	/* where the finger came down, and the button pressed for it: none
	 * until it moves, lifts or is held (see touch_emulate_down()) */
	float touch_start_x, touch_start_y;
	uint32_t touch_start_time;
	uint32_t touch_pressed_button;
	struct toytimer touch_hold_timer;
	struct window *pointer_focus;
	struct window *keyboard_focus;
	/* Toplevel that lost keyboard focus while the pointer was already
	 * outside every client surface. Cleared if focus returns before the
	 * pending queue is drained. A server-side titlebar drag does this;
	 * hovering the titlebar does not, because keyboard focus stays. */
	struct window *menu_dismiss_window;
	struct window *touch_focus;
	struct window *locked_window;
	struct window *confined_window;
	int current_cursor;
	uint32_t cursor_anim_start;
	struct wl_callback *cursor_frame_cb;
	uint32_t cursor_timer_start;
	uint32_t cursor_anim_current;
	struct toytimer cursor_timer;
	bool cursor_timer_running;
	struct wl_surface *pointer_surface;
	bool pointer_surface_has_role;
	int hotspot_x, hotspot_y;
	uint32_t modifiers;
	uint32_t pointer_enter_serial;
	uint32_t drag_serial;
	struct window *drag_origin;
	uint32_t cursor_serial;
	uint32_t pending_axis_source;
	uint32_t pending_axis_time;
	float sx, sy;
	struct wl_list link;
	uint8_t pending_axis_mask;
	uint8_t pending_axis_discrete_mask;
	bool pending_axis_source_valid;
	wl_fixed_t pending_axis_value[2];
	int32_t pending_axis_discrete[2];

	struct widget *focus_widget;
	struct widget *grab;
	uint32_t grab_button;

	struct wl_data_device *data_device;
	struct data_offer *drag_offer;
	struct data_offer *selection_offer;
	uint32_t touch_grab;
	int32_t touch_grab_id;
	float drag_x, drag_y;
	struct window *drag_focus;
	uint32_t drag_enter_serial;

	struct {
		struct xkb_keymap *keymap;
		struct xkb_state *state;
#ifdef HAVE_XKBCOMMON_COMPOSE
		struct xkb_compose_table *compose_table;
		struct xkb_compose_state *compose_state;
#endif
		xkb_mod_mask_t control_mask;
		xkb_mod_mask_t alt_mask;
		xkb_mod_mask_t shift_mask;
	} xkb;

	int32_t repeat_rate_sec;
	int32_t repeat_rate_nsec;
	int32_t repeat_delay_sec;
	int32_t repeat_delay_nsec;

	struct toytimer repeat_timer;
	uint32_t repeat_sym;
	uint32_t repeat_key;
	uint32_t repeat_time;
	int seat_version;

	struct toytimer idle_timer;
	bool idle_timer_running;

	struct zwp_tablet_seat_v2 *tablet_seat;
	struct wl_list tablet_list;
	struct wl_list tablet_tool_list;

	struct zwp_text_input_v3 *text_input;
	struct window *text_input_window;
	bool text_input_enabled;
	uint32_t text_input_enable_serial;
	bool text_input_caret_sent_valid;
	int32_t text_input_caret_sent_x;
	int32_t text_input_caret_sent_y;
	int32_t text_input_caret_sent_width;
	int32_t text_input_caret_sent_height;
	char *pending_preedit;
	bool pending_preedit_valid;
	int32_t pending_cursor_begin;
	int32_t pending_cursor_end;
	char *pending_commit;
	bool pending_commit_valid;
};

static void
display_input_add_text_input(struct display *display, struct input *input);

static void
reset_pending_text_input(struct input *input)
{
	free(input->pending_preedit);
	input->pending_preedit = NULL;
	input->pending_preedit_valid = false;
	free(input->pending_commit);
	input->pending_commit = NULL;
	input->pending_commit_valid = false;
	input->pending_cursor_begin = 0;
	input->pending_cursor_end = 0;
}

static void
text_input_apply(struct input *input, struct window *window, bool want,
	uint32_t serial, bool caretValid, int32_t x, int32_t y, int32_t width,
	int32_t height)
{
	struct zwp_text_input_v3 *text_input = input->text_input;

	if (text_input == NULL || input->text_input_window != window)
		return;

	if (!want) {
		if (input->text_input_enabled) {
			zwp_text_input_v3_disable(text_input);
			zwp_text_input_v3_commit(text_input);
			input->text_input_enabled = false;
			reset_pending_text_input(input);
		}
		input->text_input_caret_sent_valid = false;
		return;
	}

	if (input->text_input_enabled
		&& serial != input->text_input_enable_serial) {
		zwp_text_input_v3_disable(text_input);
		zwp_text_input_v3_commit(text_input);
		input->text_input_enabled = false;
		reset_pending_text_input(input);
		input->text_input_caret_sent_valid = false;
	}

	if (!input->text_input_enabled) {
		zwp_text_input_v3_enable(text_input);
		zwp_text_input_v3_set_content_type(text_input,
			ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE,
			ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
		if (caretValid) {
			zwp_text_input_v3_set_cursor_rectangle(text_input, x, y,
				width, height);
			input->text_input_caret_sent_x = x;
			input->text_input_caret_sent_y = y;
			input->text_input_caret_sent_width = width;
			input->text_input_caret_sent_height = height;
			input->text_input_caret_sent_valid = true;
		} else {
			input->text_input_caret_sent_valid = false;
		}
		zwp_text_input_v3_commit(text_input);
		input->text_input_enabled = true;
		input->text_input_enable_serial = serial;
	} else if (caretValid
		&& (!input->text_input_caret_sent_valid
			|| input->text_input_caret_sent_x != x
			|| input->text_input_caret_sent_y != y
			|| input->text_input_caret_sent_width != width
			|| input->text_input_caret_sent_height != height)) {
		zwp_text_input_v3_set_cursor_rectangle(text_input, x, y, width,
			height);
		zwp_text_input_v3_commit(text_input);
		input->text_input_caret_sent_x = x;
		input->text_input_caret_sent_y = y;
		input->text_input_caret_sent_width = width;
		input->text_input_caret_sent_height = height;
		input->text_input_caret_sent_valid = true;
	}
}

static void
window_process_text_input(struct window *window)
{
	bool want;
	uint32_t serial;
	bool caretValid;
	int32_t x, y, width, height;
	struct input *input;

	if (window == NULL || window->display == NULL)
		return;

	pthread_mutex_lock(&window->text_input_lock);
	want = window->text_input_want_enabled;
	serial = window->text_input_enable_serial;
	caretValid = window->text_input_caret_valid;
	x = window->text_input_caret_x;
	y = window->text_input_caret_y;
	width = window->text_input_caret_width;
	height = window->text_input_caret_height;
	pthread_mutex_unlock(&window->text_input_lock);

	wl_list_for_each(input, &window->display->input_list, link) {
		if (input->text_input != NULL && input->text_input_window == window)
			text_input_apply(input, window, want, serial, caretValid, x, y,
				width, height);
	}
}

static void
text_input_handle_enter(void *data, struct zwp_text_input_v3 *text_input,
	struct wl_surface *surface)
{
	struct input *input = data;
	(void)text_input;
	struct window *window = surface != NULL
		? wl_surface_get_user_data(surface) : NULL;

	input->text_input_window = window;
	input->text_input_enabled = false;
	input->text_input_enable_serial = 0;
	input->text_input_caret_sent_valid = false;
	reset_pending_text_input(input);

	if (window != NULL)
		window_process_text_input(window);
}

static void
text_input_handle_leave(void *data, struct zwp_text_input_v3 *text_input,
	struct wl_surface *surface)
{
	struct input *input = data;
	(void)surface;

	if (input->text_input_enabled) {
		zwp_text_input_v3_disable(text_input);
		zwp_text_input_v3_commit(text_input);
		input->text_input_enabled = false;
	}
	input->text_input_window = NULL;
	input->text_input_enable_serial = 0;
	input->text_input_caret_sent_valid = false;
	reset_pending_text_input(input);
}

static void
text_input_handle_preedit_string(void *data,
	struct zwp_text_input_v3 *text_input, const char *text,
	int32_t cursor_begin, int32_t cursor_end)
{
	struct input *input = data;
	(void)text_input;

	free(input->pending_preedit);
	input->pending_preedit = strdup(text != NULL ? text : "");
	input->pending_preedit_valid = true;
	input->pending_cursor_begin = cursor_begin;
	input->pending_cursor_end = cursor_end;
}

static void
text_input_handle_commit_string(void *data,
	struct zwp_text_input_v3 *text_input, const char *text)
{
	struct input *input = data;
	(void)text_input;

	free(input->pending_commit);
	input->pending_commit = strdup(text != NULL ? text : "");
	input->pending_commit_valid = true;
}

static void
text_input_handle_delete_surrounding_text(void *data,
	struct zwp_text_input_v3 *text_input, uint32_t before_length,
	uint32_t after_length)
{
	/* Surrounding text is not sent in v1, so ignore this request. */
	(void)data;
	(void)text_input;
	(void)before_length;
	(void)after_length;
}

static void
text_input_handle_done(void *data, struct zwp_text_input_v3 *text_input,
	uint32_t serial)
{
	struct input *input = data;
	struct window *window = input->text_input_window;
	(void)serial;

	if (window != NULL && input->text_input_enabled
		&& window->text_input_handler != NULL) {
		if (input->pending_commit_valid && input->pending_commit != NULL
			&& input->pending_commit[0] != '\0') {
			cosmoe_text_input_event event = {};
			event.type = COSMOE_TEXT_INPUT_COMMIT;
			event.text = input->pending_commit;
			window->text_input_handler(window, &event,
				window->user_data);
		}
		if (input->pending_preedit_valid && input->pending_preedit != NULL) {
			cosmoe_text_input_event event = {};
			event.type = COSMOE_TEXT_INPUT_PREEDIT;
			event.text = input->pending_preedit;
			event.cursor_begin = input->pending_cursor_begin;
			event.cursor_end = input->pending_cursor_end;
			window->text_input_handler(window, &event,
				window->user_data);
		}
	}

	reset_pending_text_input(input);
}

static const struct zwp_text_input_v3_listener text_input_listener = {
	text_input_handle_enter,
	text_input_handle_leave,
	text_input_handle_preedit_string,
	text_input_handle_commit_string,
	text_input_handle_delete_surrounding_text,
	text_input_handle_done,
};

static void
display_input_add_text_input(struct display *display, struct input *input)
{
	if (display->text_input_manager == NULL || input->text_input != NULL)
		return;

	input->text_input = zwp_text_input_manager_v3_get_text_input(
		display->text_input_manager, input->seat);
	if (input->text_input != NULL) {
		zwp_text_input_v3_add_listener(input->text_input,
			&text_input_listener, input);
	}
}

static void
display_process_text_input(struct display *display)
{
	struct window *window;

	wl_list_for_each(window, &display->window_list, link)
		window_process_text_input(window);
}


static struct wl_data_source *drag_source;
static struct wl_surface *drag_icon_surface;
static struct wl_buffer *drag_icon_buffer;
static struct shm_pool *drag_icon_pool;
static int32_t drag_icon_hotspot_x;
static int32_t drag_icon_hotspot_y;
static struct window *drag_source_window;

static void drag_icon_destroy(void);

static void
drag_source_target(void *data, struct wl_data_source *source,
	const char *mime_type)
{
	(void)data;
	(void)source;
	(void)mime_type;
}

static void
drag_source_send(void *data, struct wl_data_source *source,
	const char *mime_type, int32_t fd)
{
	/* Same-process drops use the BMessage retained by the interface kit.
	 * Still complete the Wayland transfer so the compositor recognizes this
	 * as a valid drag source. */
	(void)data;
	(void)source;
	(void)mime_type;
	close(fd);
}

static void
drag_source_finish(void)
{
	struct window *window = drag_source_window;

	drag_icon_destroy();
	drag_source_window = NULL;

	/* The compositor consumes the pointer events for the drag, so the
	 * originating window never sees the button release that ended it. */
	if (window != NULL && window->drag_end_handler != NULL)
		window->drag_end_handler(window, window->user_data);
}

static void
drag_source_cancelled(void *data, struct wl_data_source *source)
{
	(void)data;
	if (drag_source == source)
		drag_source = NULL;
	drag_source_finish();
	wl_data_source_destroy(source);
}

static void
drag_source_drop_performed(void *data, struct wl_data_source *source)
{
	(void)data;
	(void)source;
}

static void
drag_source_finished(void *data, struct wl_data_source *source)
{
	(void)data;
	if (drag_source == source)
		drag_source = NULL;
	drag_source_finish();
	wl_data_source_destroy(source);
}

static void
drag_source_action(void *data, struct wl_data_source *source,
	uint32_t dnd_action)
{
	(void)data;
	(void)source;
	(void)dnd_action;
}

static const struct wl_data_source_listener drag_source_listener = {
	.target = drag_source_target,
	.send = drag_source_send,
	.cancelled = drag_source_cancelled,
	.dnd_drop_performed = drag_source_drop_performed,
	.dnd_finished = drag_source_finished,
	.action = drag_source_action
};

struct output {
	struct display *display;
	struct wl_output *output;
	uint32_t server_output_id;
	struct rectangle allocation;
	struct wl_list link;
	int transform;
	int scale;
	int configure_pending;
	char *make;
	char *model;

	display_output_handler_t destroy_handler;
	void *user_data;
};

struct window_frame {
	struct widget *widget;
	struct widget *child;
	struct frame *frame;

	uint32_t last_time;
	uint32_t did_double, double_click;
	int32_t last_id, double_id;
};

struct menu {
	void *user_data;
	struct window *window;
	struct widget *widget;
	struct input *input;
	struct frame *frame;
	const char **entries;
	uint32_t time;
	int current;
	int count;
	int release_count;
	menu_func_t func;
};

struct popup_callback_data {
	struct wl_list link;
	struct window *window;
	struct menu *menu;
};

static struct popup_callback_data *
window_get_popup_callback_data(struct window *window)
{
	struct popup_callback_data *popup_callback_data;

	if (window == NULL)
		return NULL;

	popup_callback_data = window->popup_callback_data;
	if (popup_callback_data != NULL) {
		popup_callback_data->window = window;
		return popup_callback_data;
	}

	popup_callback_data = zalloc(sizeof *popup_callback_data);
	if (popup_callback_data == NULL)
		return NULL;

	popup_callback_data->window = window;
	wl_list_insert(window->display->popup_callback_data_list.prev,
		&popup_callback_data->link);
	window->popup_callback_data = popup_callback_data;

	return popup_callback_data;
}

static void
window_detach_popup_callback_data(struct window *window)
{
	if (window == NULL || window->popup_callback_data == NULL)
		return;

	window->popup_callback_data->window = NULL;
	window->popup_callback_data->menu = NULL;
	window->popup_callback_data = NULL;
}

struct tooltip {
	struct widget *parent;
	struct widget *widget;
	char *entry;
	struct toytimer timer;
	float x, y;
};

struct shm_pool {
	struct wl_shm_pool *pool;
	size_t size;
	size_t used;
	void *data;
};

struct cm_image_description {
	struct xx_image_description_v4 *image_desc;
	enum cm_image_desc_status {
		CM_IMAGE_DESC_NOT_CREATED = 0,
		CM_IMAGE_DESC_READY,
		CM_IMAGE_DESC_FAILED,
	} status;
};

struct custom_cursor {
	bool in_use;
	struct wl_buffer* buffer;
	struct wl_shm_pool* pool;
	void* data;
	size_t size;
	int32_t width;
	int32_t height;
	int32_t hotspot_x;
	int32_t hotspot_y;
	struct wl_cursor_image image;
	struct wl_cursor_image* images[1];
	struct wl_cursor cursor;
};

static struct display* s_custom_cursor_display = NULL;
static struct custom_cursor s_custom_cursors[MAX_CUSTOM_CURSORS];

static const struct render_intent_info
render_intent_info_table[] = {
        {
                .intent = RENDER_INTENT_PERCEPTUAL,
                .protocol_intent = XX_COLOR_MANAGER_V4_RENDER_INTENT_PERCEPTUAL,
                .desc = "Perceptual",
        },
        {
                .intent = RENDER_INTENT_RELATIVE,
                .protocol_intent = XX_COLOR_MANAGER_V4_RENDER_INTENT_RELATIVE,
				.desc = "Media-relative colorimetric",
		},
        {
                .intent = RENDER_INTENT_RELATIVE_BPC,
                .protocol_intent = XX_COLOR_MANAGER_V4_RENDER_INTENT_RELATIVE_BPC,
                .desc = "Media-relative colorimetric + black point compensation",
        },
        {
                .intent = RENDER_INTENT_SATURATION,
				.protocol_intent = XX_COLOR_MANAGER_V4_RENDER_INTENT_SATURATION,
                .desc = "Saturation",
         },
        {
                .intent = RENDER_INTENT_ABSOLUTE,
                .protocol_intent = XX_COLOR_MANAGER_V4_RENDER_INTENT_ABSOLUTE,
                .desc = "ICC-absolute colorimetric",
        },
};

enum {
	CURSOR_DEFAULT = 100,
	CURSOR_UNSET
};

static const cairo_user_data_key_t shm_surface_data_key;

//#define DEBUG

#ifdef DEBUG

static void
debug_print(void *proxy, int line, const char *func, const char *fmt, ...)
__attribute__ ((format (printf, 4, 5)));

static void
debug_print(void *proxy, int line, const char *func, const char *fmt, ...)
{
	va_list ap;
	struct timeval tv;

	gettimeofday(&tv, NULL);
	fprintf(stderr, "%8ld.%03ld ",
		(long)tv.tv_sec & 0xffff, (long)tv.tv_usec / 1000);

	if (proxy)
		fprintf(stderr, "%s@%d ",
			wl_proxy_get_class(proxy), wl_proxy_get_id(proxy));

	/*fprintf(stderr, __FILE__ ":%d:%s ", line, func);*/
	fprintf(stderr, "%s ", func);

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

#define DBG(fmt, ...) \
	debug_print(NULL, __LINE__, __func__, fmt, ##__VA_ARGS__)

#define DBG_OBJ(obj, fmt, ...) \
	debug_print(obj, __LINE__, __func__, fmt, ##__VA_ARGS__)

#else

#define DBG(...) do {} while (0)
#define DBG_OBJ(...) do {} while (0)

#endif

static void
cm_image_desc_ready(void *data, struct xx_image_description_v4 *xx_image_description_v4,
		    uint32_t identity)
{
	struct cm_image_description *cm_image_desc = data;

	cm_image_desc->status = CM_IMAGE_DESC_READY;
}

static void
cm_image_desc_failed(void *data, struct xx_image_description_v4 *xx_image_description_v4,
		     uint32_t cause, const char *msg)
{
	struct cm_image_description *cm_image_desc = data;

	fprintf(stderr, "failed to create image description: %u - %s\n",
		cause, msg);

	cm_image_desc->status = CM_IMAGE_DESC_FAILED;
}

static const struct xx_image_description_v4_listener cm_image_desc_listener = {
	.ready = cm_image_desc_ready,
	.failed = cm_image_desc_failed,
};

const struct render_intent_info *
render_intent_info_from(enum render_intent intent)
{
	unsigned int i;

	for (i = 0; i < ARRAY_LENGTH(render_intent_info_table); i++)
		if (render_intent_info_table[i].intent == intent)
			return &render_intent_info_table[i];

	return NULL;
}

bool
widget_set_image_description_icc(struct widget *widget, int icc_fd,
				 uint32_t length, uint32_t offset,
				 enum render_intent intent, char **err_msg)
{
	struct xx_image_description_creator_icc_v4 *icc_creator;
	struct display *display = widget->window->display;
	struct surface *surface = widget->surface;
	struct xx_color_manager_v4 *color_manager_wrapper;
	struct wl_event_queue *queue;
	struct cm_image_description cm_image_desc;
	const struct render_intent_info *intent_info;
	int ret = 0;

	if (!display->color_manager) {
		str_printf(err_msg,
			   "%s extension not supported by the Wayland " \
			   "compositor, ignoring image color profile.",
			   xx_color_manager_v4_interface.name);
		return false;
	}

	if (!((display->color_manager_features >> XX_COLOR_MANAGER_V4_FEATURE_ICC_V2_V4) & 1)) {
		str_printf(err_msg,
			   "Wayland compositor does not support creating image " \
			   "descriptions from ICC files, ignoring color profile.");
		return false;
	}

	intent_info = render_intent_info_from(intent);

	if (!((display->color_manager_rendering_intents >> intent_info->protocol_intent) & 1)) {
		str_printf(err_msg,
			   "Wayland compositor does not support creating image " \
			   "descriptions with the following rendering intent: %s. " \
			   "Ignoring color profile.", intent_info->desc);
		return false;
	}

	color_manager_wrapper = wl_proxy_create_wrapper(display->color_manager);
	queue = wl_display_create_queue(display->display);
	wl_proxy_set_queue((struct wl_proxy *)color_manager_wrapper, queue);

	/* Create ICC image description creator and set the ICC file. */
	icc_creator = xx_color_manager_v4_new_icc_creator(color_manager_wrapper);
	wl_proxy_wrapper_destroy(color_manager_wrapper);
	xx_image_description_creator_icc_v4_set_icc_file(icc_creator,
							 icc_fd, offset, length);

	/* Create the image description. It will also destroy the ICC creator. */
	cm_image_desc.status = CM_IMAGE_DESC_NOT_CREATED;
	cm_image_desc.image_desc = xx_image_description_creator_icc_v4_create(icc_creator);
	xx_image_description_v4_add_listener(cm_image_desc.image_desc,
					     &cm_image_desc_listener, &cm_image_desc);

	/* Wait until compositor creates the image description or gracefully
	 * fail to do that. */
	while (ret != -1 && cm_image_desc.status == CM_IMAGE_DESC_NOT_CREATED)
		ret = wl_display_dispatch_queue(display->display, queue);
	if (ret == -1) {
		xx_image_description_v4_destroy(cm_image_desc.image_desc);
		wl_event_queue_destroy(queue);
		str_printf(err_msg,
			   "Disconnected from the Wayland compositor, " \
			   "wl_display_dispatch() failed: %s", strerror(errno));
		return false;
	}

	/* Gracefully failed to create image description. Error already printed
	 * in the handler. */
	if (cm_image_desc.status == CM_IMAGE_DESC_FAILED) {
		xx_image_description_v4_destroy(cm_image_desc.image_desc);
		wl_event_queue_destroy(queue);
		str_printf(err_msg,
			   "Image description creation gracefully failed.");
		return false;
	}
	assert(cm_image_desc.status == CM_IMAGE_DESC_READY);

	if (!surface->cm_surface)
		surface->cm_surface =
			xx_color_manager_v4_get_surface(display->color_manager,
							surface->surface);

	xx_color_management_surface_v4_set_image_description(surface->cm_surface,
							     cm_image_desc.image_desc,
							     intent_info->protocol_intent);

	xx_image_description_v4_destroy(cm_image_desc.image_desc);
	wl_event_queue_destroy(queue);

	return true;
}

static int32_t
scale_percent_clamp(int32_t scale_percent)
{
	if (scale_percent < 100)
		return 100;
	if (scale_percent > 400)
		return 400;
	return scale_percent;
}

static int32_t
scale_percent_to_wayland_buffer_scale(int32_t scale_percent)
{
	scale_percent = scale_percent_clamp(scale_percent);
	return (scale_percent + 99) / 100;
}

static int32_t
buffer_scale_clamp(int32_t scale)
{
	/* wl_surface.set_buffer_scale() rejects 0 with a protocol error, which
	 * drops the whole connection, so never pass a raw scale through. The
	 * upper bound matches the display scale paths. */
	if (scale < 1)
		return 1;
	if (scale > 4)
		return 4;
	return scale;
}

static int32_t
scale_size_up(int32_t size, int32_t scale_percent)
{
	int64_t scaled = (int64_t)size * scale_percent + 50;
	int32_t result = (int32_t)(scaled / 100);
	return result > 0 ? result : 1;
}

static int32_t
scale_size_down(int32_t size, int32_t scale_percent)
{
	int64_t scaled = (int64_t)size * 100 + scale_percent / 2;
	int32_t result = (int32_t)(scaled / scale_percent);
	return result > 0 ? result : 1;
}

static void
surface_to_buffer_size (enum wl_output_transform buffer_transform, int32_t scale_percent, int32_t *width, int32_t *height)
{
	int32_t tmp;
	scale_percent = scale_percent_clamp(scale_percent);

	switch (buffer_transform) {
	case WL_OUTPUT_TRANSFORM_90:
	case WL_OUTPUT_TRANSFORM_270:
	case WL_OUTPUT_TRANSFORM_FLIPPED_90:
	case WL_OUTPUT_TRANSFORM_FLIPPED_270:
		tmp = *width;
		*width = *height;
		*height = tmp;
		break;
	default:
		break;
	}

	*width = scale_size_up(*width, scale_percent);
	*height = scale_size_up(*height, scale_percent);
}

static void
buffer_to_surface_size (enum wl_output_transform buffer_transform, int32_t scale_percent, int32_t *width, int32_t *height)
{
	int32_t tmp;
	scale_percent = scale_percent_clamp(scale_percent);

	switch (buffer_transform) {
	case WL_OUTPUT_TRANSFORM_90:
	case WL_OUTPUT_TRANSFORM_270:
	case WL_OUTPUT_TRANSFORM_FLIPPED_90:
	case WL_OUTPUT_TRANSFORM_FLIPPED_270:
		tmp = *width;
		*width = *height;
		*height = tmp;
		break;
	default:
		break;
	}

	*width = scale_size_down(*width, scale_percent);
	*height = scale_size_down(*height, scale_percent);
}

struct shm_surface_data {
	struct wl_buffer *buffer;
	struct shm_pool *pool;
};

struct wl_buffer *
display_get_buffer_for_surface(struct display *display,
			       cairo_surface_t *surface)
{
	struct shm_surface_data *data;

	data = cairo_surface_get_user_data(surface, &shm_surface_data_key);

	return data->buffer;
}

static void
shm_pool_destroy(struct shm_pool *pool);

static void
shm_surface_data_destroy(void *p)
{
	struct shm_surface_data *data = p;

	wl_buffer_destroy(data->buffer);
	if (data->pool)
		shm_pool_destroy(data->pool);

	free(data);
}

static struct wl_shm_pool *
make_shm_pool(struct display *display, int size, void **data)
{
	struct wl_shm_pool *pool;
	int fd;

	fd = os_create_anonymous_file(size);
	if (fd < 0) {
		fprintf(stderr, "creating a buffer file for %d B failed: %s\n",
			size, strerror(errno));
		return NULL;
	}

	*data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (*data == MAP_FAILED) {
		fprintf(stderr, "mmap failed: %s\n", strerror(errno));
		close(fd);
		return NULL;
	}

	pool = wl_shm_create_pool(display->shm, fd, size);

	close(fd);

	return pool;
}

static struct shm_pool *
shm_pool_create(struct display *display, size_t size)
{
	struct shm_pool *pool = malloc(sizeof *pool);

	if (!pool)
		return NULL;

	pool->pool = make_shm_pool(display, size, &pool->data);
	if (!pool->pool) {
		free(pool);
		return NULL;
	}

	pool->size = size;
	pool->used = 0;

	return pool;
}

static void *
shm_pool_allocate(struct shm_pool *pool, size_t size, int *offset)
{
	if (pool->used + size > pool->size)
		return NULL;

	*offset = pool->used;
	pool->used += size;

	return (char *) pool->data + *offset;
}

/* destroy the pool. this does not unmap the memory though */
static void
shm_pool_destroy(struct shm_pool *pool)
{
	munmap(pool->data, pool->size);
	wl_shm_pool_destroy(pool->pool);
	free(pool);
}

/* Start allocating from the beginning of the pool again */
static void
shm_pool_reset(struct shm_pool *pool)
{
	pool->used = 0;
}

static int
data_length_for_shm_surface(struct rectangle *rect)
{
	int stride;

	stride = cairo_format_stride_for_width (CAIRO_FORMAT_ARGB32,
						rect->width);
	return stride * rect->height;
}

static cairo_surface_t *
display_create_shm_surface_from_pool(struct display *display,
				     struct rectangle *rectangle,
				     uint32_t flags, struct shm_pool *pool)
{
	struct shm_surface_data *data;
	uint32_t format;
	cairo_surface_t *surface;
	int stride, length, offset;
	void *map;

	data = malloc(sizeof *data);
	if (data == NULL)
		return NULL;

	stride = cairo_format_stride_for_width (CAIRO_FORMAT_ARGB32,
						rectangle->width);
	length = stride * rectangle->height;
	data->pool = NULL;
	map = shm_pool_allocate(pool, length, &offset);

	if (!map) {
		free(data);
		return NULL;
	}

	surface = cairo_image_surface_create_for_data (map,
						       CAIRO_FORMAT_ARGB32,
						       rectangle->width,
						       rectangle->height,
						       stride);

	cairo_surface_set_user_data(surface, &shm_surface_data_key,
				    data, shm_surface_data_destroy);

	if (flags & SURFACE_OPAQUE)
		format = WL_SHM_FORMAT_XRGB8888;
	else
		format = WL_SHM_FORMAT_ARGB8888;

	data->buffer = wl_shm_pool_create_buffer(pool->pool, offset,
						 rectangle->width,
						 rectangle->height,
						 stride, format);

	return surface;
}

static cairo_surface_t *
display_create_shm_surface(struct display *display,
			   struct rectangle *rectangle, uint32_t flags,
			   struct shm_pool *alternate_pool,
			   struct shm_surface_data **data_ret)
{
	struct shm_surface_data *data;
	struct shm_pool *pool;
	cairo_surface_t *surface;

	if (alternate_pool) {
		shm_pool_reset(alternate_pool);
		surface = display_create_shm_surface_from_pool(display,
							       rectangle,
							       flags,
							       alternate_pool);
		if (surface) {
			data = cairo_surface_get_user_data(surface,
							   &shm_surface_data_key);
			goto out;
		}
	}

	pool = shm_pool_create(display, data_length_for_shm_surface(rectangle));
	if (!pool)
		return NULL;

	surface =
		display_create_shm_surface_from_pool(display, rectangle,
						     flags, pool);

	if (!surface) {
		shm_pool_destroy(pool);
		return NULL;
	}

	/* make sure we destroy the pool when the surface is destroyed */
	data = cairo_surface_get_user_data(surface, &shm_surface_data_key);
	data->pool = pool;

out:
	if (data_ret)
		*data_ret = data;

	return surface;
}

static int
check_size(struct rectangle *rect)
{
	if (rect->width && rect->height)
		return 0;

	fprintf(stderr, "tried to create surface of "
		"width: %d, height: %d\n", rect->width, rect->height);
	return -1;
}

cairo_surface_t *
display_create_surface(struct display *display,
		       struct wl_surface *surface,
		       struct rectangle *rectangle,
		       uint32_t flags)
{
	if (check_size(rectangle) < 0)
		return NULL;

	assert(flags & SURFACE_SHM);
	return display_create_shm_surface(display, rectangle, flags,
					  NULL, NULL);
}

struct shm_surface_leaf {
	cairo_surface_t *cairo_surface;
	/* 'data' is automatically destroyed, when 'cairo_surface' is */
	struct shm_surface_data *data;

	struct shm_pool *resize_pool;
	int busy;
};

static void
shm_surface_leaf_release(struct shm_surface_leaf *leaf)
{
	if (leaf->cairo_surface) {
		cairo_surface_destroy(leaf->cairo_surface);
		leaf->cairo_surface = NULL;
	}
	/* leaf->data already destroyed via cairo private */

	if (leaf->resize_pool)
		shm_pool_destroy(leaf->resize_pool);

	memset(leaf, 0, sizeof *leaf);
}

#define MAX_LEAVES 8

struct shm_surface {
	struct toysurface base;
	struct display *display;
	struct wl_surface *surface;
	uint32_t flags;
	int dx, dy;

	struct shm_surface_leaf leaf[MAX_LEAVES];
	struct shm_surface_leaf *current;
};

static struct shm_surface *
to_shm_surface(struct toysurface *base)
{
	return container_of(base, struct shm_surface, base);
}

static void
shm_surface_buffer_state_debug(struct shm_surface *surface, const char *msg)
{
#ifdef DEBUG
	struct shm_surface_leaf *leaf;
	char bufs[MAX_LEAVES + 1];
	int i;

	for (i = 0; i < MAX_LEAVES; i++) {
		leaf = &surface->leaf[i];

		if (leaf->busy)
			bufs[i] = 'b';
		else if (leaf->cairo_surface)
			bufs[i] = 'a';
		else
			bufs[i] = ' ';
	}

	bufs[MAX_LEAVES] = '\0';
	DBG_OBJ(surface->surface, "%s, leaves [%s]\n", msg, bufs);
#endif
}

static void
shm_surface_buffer_release(void *data, struct wl_buffer *buffer)
{
	struct shm_surface *surface = data;
	struct shm_surface_leaf *leaf;
	int i;
	int free_found;

	shm_surface_buffer_state_debug(surface, "buffer_release before");

	for (i = 0; i < MAX_LEAVES; i++) {
		leaf = &surface->leaf[i];
		if (leaf->data && leaf->data->buffer == buffer) {
			leaf->busy = 0;
			break;
		}
	}
	assert(i < MAX_LEAVES && "unknown buffer released");

	/* Leave one free leaf with storage, release others */
	free_found = 0;
	for (i = 0; i < MAX_LEAVES; i++) {
		leaf = &surface->leaf[i];

		if (!leaf->cairo_surface || leaf->busy)
			continue;

		if (!free_found)
			free_found = 1;
		else
			shm_surface_leaf_release(leaf);
	}

	shm_surface_buffer_state_debug(surface, "buffer_release  after");
}

static const struct wl_buffer_listener shm_surface_buffer_listener = {
	shm_surface_buffer_release
};

static cairo_surface_t *
shm_surface_prepare(struct toysurface *base, int dx, int dy,
		    int32_t width, int32_t height, uint32_t flags,
		    enum wl_output_transform buffer_transform, int32_t buffer_scale)
{
	int resize_hint = !!(flags & SURFACE_HINT_RESIZE);
	struct shm_surface *surface = to_shm_surface(base);
	struct rectangle rect = { 0};
	struct shm_surface_leaf *leaf = NULL;
	int i;

	surface->dx = dx;
	surface->dy = dy;

	/* pick a free buffer, preferably one that already has storage */
	for (i = 0; i < MAX_LEAVES; i++) {
		if (surface->leaf[i].busy)
			continue;

		if (!leaf || surface->leaf[i].cairo_surface)
			leaf = &surface->leaf[i];
	}
	DBG_OBJ(surface->surface, "pick leaf %d\n",
		(int)(leaf - &surface->leaf[0]));

	if (!leaf) {
		fprintf(stderr, "%s: all buffers are held by the server.\n",
			__func__);
		exit(1);
		return NULL;
	}

	if (!resize_hint && leaf->resize_pool) {
		cairo_surface_destroy(leaf->cairo_surface);
		leaf->cairo_surface = NULL;
		shm_pool_destroy(leaf->resize_pool);
		leaf->resize_pool = NULL;
	}

	surface_to_buffer_size (buffer_transform, buffer_scale, &width, &height);

	if (leaf->cairo_surface &&
	    cairo_image_surface_get_width(leaf->cairo_surface) == width &&
	    cairo_image_surface_get_height(leaf->cairo_surface) == height)
		goto out;

	if (leaf->cairo_surface)
		cairo_surface_destroy(leaf->cairo_surface);

#ifdef USE_RESIZE_POOL
	if (resize_hint && !leaf->resize_pool) {
		/* Create a big pool to allocate from, while continuously
		 * resizing. Mmapping a new pool in the server
		 * is relatively expensive, so reusing a pool performs
		 * better, but may temporarily reserve unneeded memory.
		 */
		/* We should probably base this number on the output size. */
		leaf->resize_pool = shm_pool_create(surface->display,
						    6 * 1024 * 1024);
	}
#endif

	rect.width = width;
	rect.height = height;

	leaf->cairo_surface =
		display_create_shm_surface(surface->display, &rect,
					   surface->flags,
					   leaf->resize_pool,
					   &leaf->data);
	if (!leaf->cairo_surface)
		return NULL;

	wl_buffer_add_listener(leaf->data->buffer,
			       &shm_surface_buffer_listener, surface);

out:
	surface->current = leaf;

	return cairo_surface_reference(leaf->cairo_surface);
}

static void
shm_surface_swap(struct toysurface *base,
		 enum wl_output_transform buffer_transform, int32_t buffer_scale,
		 struct rectangle *server_allocation)
{
	struct shm_surface *surface = to_shm_surface(base);
	struct shm_surface_leaf *leaf = surface->current;

	shm_surface_buffer_state_debug(surface, "shm_surface_swap");
	// printf("surface leaf is %p\n", surface->current);
	// printf("surface leaf is %p\n", leaf);
	// printf("cairo surface is %p\n", leaf->cairo_surface);
	// fflush(stdout);

	if (!leaf || !leaf->cairo_surface) {
		printf("BUG: shm_surface_swap(): no leaf or cairo surface\n");
		return;
	}

	server_allocation->width =
		cairo_image_surface_get_width(leaf->cairo_surface);
	server_allocation->height =
		cairo_image_surface_get_height(leaf->cairo_surface);

	buffer_to_surface_size (buffer_transform, buffer_scale,
				&server_allocation->width,
				&server_allocation->height);

	int dx = surface->dx;
	int dy = surface->dy;

	/* A non-zero attach offset is a protocol error on wl_surface version 5
	 * and newer, so the same shift is requested with wl_surface.offset. */
#ifdef WL_SURFACE_OFFSET_SINCE_VERSION
	if (wl_proxy_get_version((struct wl_proxy *)surface->surface)
			>= WL_SURFACE_OFFSET_SINCE_VERSION) {
		wl_surface_offset(surface->surface, dx, dy);
		dx = 0;
		dy = 0;
	}
#endif

	wl_surface_attach(surface->surface, leaf->data->buffer, dx, dy);
	wl_surface_damage(surface->surface, 0, 0,
			  server_allocation->width, server_allocation->height);
	wl_surface_commit(surface->surface);

	DBG_OBJ(surface->surface, "leaf %d busy\n",
		(int)(leaf - &surface->leaf[0]));

	leaf->busy = 1;
	surface->current = NULL;
}

static void
shm_surface_destroy(struct toysurface *base)
{
	struct shm_surface *surface = to_shm_surface(base);
	int i;

	for (i = 0; i < MAX_LEAVES; i++)
		shm_surface_leaf_release(&surface->leaf[i]);

	free(surface);
}

static struct toysurface *
shm_surface_create(struct display *display, struct wl_surface *wl_surface,
		   uint32_t flags, struct rectangle *rectangle)
{
	struct shm_surface *surface;
	DBG_OBJ(wl_surface, "\n");

	surface = xzalloc(sizeof *surface);
	surface->base.prepare = shm_surface_prepare;
	surface->base.swap = shm_surface_swap;
	surface->base.destroy = shm_surface_destroy;

	surface->display = display;
	surface->surface = wl_surface;
	surface->flags = flags;

	return &surface->base;
}

/*
 * The following correspondences between file names and cursors was copied
 * from: https://bugs.kde.org/attachment.cgi?id=67313
 */

static const char *bottom_left_corners[] = {
	"bottom_left_corner",
	"sw-resize",
	"size_bdiag"
};

static const char *bottom_right_corners[] = {
	"bottom_right_corner",
	"se-resize",
	"size_fdiag"
};

static const char *bottom_sides[] = {
	"bottom_side",
	"s-resize",
	"size_ver"
};

static const char *grabbings[] = {
	"grabbing",
	"closedhand",
	"208530c400c041818281048008011002"
};

static const char *left_ptrs[] = {
	"left_ptr",
	"default",
	"top_left_arrow",
	"left-arrow"
};

static const char *left_sides[] = {
	"left_side",
	"w-resize",
	"size_hor"
};

static const char *right_sides[] = {
	"right_side",
	"e-resize",
	"size_hor"
};

static const char *top_left_corners[] = {
	"top_left_corner",
	"nw-resize",
	"size_fdiag"
};

static const char *top_right_corners[] = {
	"top_right_corner",
	"ne-resize",
	"size_bdiag"
};

static const char *top_sides[] = {
	"top_side",
	"n-resize",
	"size_ver"
};

static const char *xterms[] = {
	"xterm",
	"ibeam",
	"text"
};

static const char *hand1s[] = {
	"hand1",
	"pointer",
	"pointing_hand",
	"e29285e634086352946a0e7090d73106"
};

static const char *watches[] = {
	"watch",
	"wait",
	"0426c94ea35c87780ff01dc239897213"
};

static const char *move_draggings[] = {
	"dnd-move",
	"move"
};

static const char *copy_draggings[] = {
	"dnd-copy",
	"copy"
};

static const char *forbidden_draggings[] = {
	"dnd-none",
	"dnd-no-drop",
	"no-drop"
};

static const char *context_menu[] = {
	"context-menu",
};

static const char* crosshair[] = {
	"crosshair"
};

static const char* vertical_text[] = {
	"vertical-text"
};

static const char* zoom_in[] = {
	"zoom-in"
};

static const char* zoom_out[] = {
	"zoom-out"
};

static const char* column_resize[] = {
	"col-resize"
};

static const char* row_resize[] = {
	"row-resize"
};

struct cursor_alternatives {
	const char **names;
	size_t count;
};

static const struct cursor_alternatives cursors[] = {
	{bottom_left_corners, ARRAY_LENGTH(bottom_left_corners)},
	{bottom_right_corners, ARRAY_LENGTH(bottom_right_corners)},
	{bottom_sides, ARRAY_LENGTH(bottom_sides)},
	{grabbings, ARRAY_LENGTH(grabbings)},
	{left_ptrs, ARRAY_LENGTH(left_ptrs)},
	{left_sides, ARRAY_LENGTH(left_sides)},
	{right_sides, ARRAY_LENGTH(right_sides)},
	{top_left_corners, ARRAY_LENGTH(top_left_corners)},
	{top_right_corners, ARRAY_LENGTH(top_right_corners)},
	{top_sides, ARRAY_LENGTH(top_sides)},
	{xterms, ARRAY_LENGTH(xterms)},
	{hand1s, ARRAY_LENGTH(hand1s)},
	{watches, ARRAY_LENGTH(watches)},
	{move_draggings, ARRAY_LENGTH(move_draggings)},
	{copy_draggings, ARRAY_LENGTH(copy_draggings)},
	{forbidden_draggings, ARRAY_LENGTH(forbidden_draggings)},
	{context_menu, ARRAY_LENGTH(context_menu)},
	{crosshair, ARRAY_LENGTH(crosshair)},
	{vertical_text, ARRAY_LENGTH(vertical_text)},
	{zoom_in, ARRAY_LENGTH(zoom_in)},
	{zoom_out, ARRAY_LENGTH(zoom_out)},
	{column_resize, ARRAY_LENGTH(column_resize)},
	{row_resize, ARRAY_LENGTH(row_resize)},
};

static void
create_cursors(struct display *display)
{
	//const char *config_file;
	//struct weston_config *config;
	//struct weston_config_section *s;
	int size = DEFAULT_XCURSOR_SIZE;
	char *theme = NULL, *size_str;
	unsigned int i, j;
	struct wl_cursor *cursor;

	theme = getenv("XCURSOR_THEME");

	size_str = getenv("XCURSOR_SIZE");
	if (size_str) {
		safe_strtoint(size_str, &size);
		if (size <= 0)
			size = DEFAULT_XCURSOR_SIZE;
	}

	//config_file = weston_config_get_name_from_env();
	// config = weston_config_parse("weston.ini");
	// s = weston_config_get_section(config, "shell", NULL, NULL);
	// weston_config_section_get_string(s, "cursor-theme", &theme, theme);
	// weston_config_section_get_int(s, "cursor-size", &size, size);
	// weston_config_destroy(config);

	display->cursor_theme = wl_cursor_theme_load(theme, size, display->shm);
	if (!display->cursor_theme) {
		fprintf(stderr, "could not load theme '%s'\n", theme);
		return;
	}
	display->cursors =
		xmalloc(ARRAY_LENGTH(cursors) * sizeof display->cursors[0]);

	for (i = 0; i < ARRAY_LENGTH(cursors); i++) {
		cursor = NULL;
		for (j = 0; !cursor && j < cursors[i].count; ++j)
			cursor = wl_cursor_theme_get_cursor(
			    display->cursor_theme, cursors[i].names[j]);

		if (!cursor)
			fprintf(stderr, "could not load cursor '%s'\n",
				cursors[i].names[0]);

		display->cursors[i] = cursor;
	}
}

static void
destroy_cursors(struct display *display)
{
	if (display->cursor_theme)
		wl_cursor_theme_destroy(display->cursor_theme);
	free(display->cursors);
}

static struct custom_cursor*
display_get_custom_cursor(struct display* display, int pointer)
{
	if (display == NULL || display != s_custom_cursor_display)
		return NULL;
	if (pointer < CUSTOM_CURSOR_BASE)
		return NULL;

	int index = pointer - CUSTOM_CURSOR_BASE;
	if (index < 0 || index >= MAX_CUSTOM_CURSORS)
		return NULL;
	if (!s_custom_cursors[index].in_use)
		return NULL;

	return &s_custom_cursors[index];
}

static struct wl_cursor*
display_get_theme_cursor(struct display* display, int pointer)
{
	if (display == NULL || display->cursors == NULL)
		return NULL;
	if (pointer < 0 || pointer >= (int)ARRAY_LENGTH(cursors))
		return NULL;

	return display->cursors[pointer];
}

static struct wl_cursor*
display_get_cursor_for_id(struct display* display, int pointer)
{
	struct custom_cursor* custom = display_get_custom_cursor(display, pointer);
	if (custom != NULL)
		return &custom->cursor;

	return display_get_theme_cursor(display, pointer);
}

static struct wl_buffer*
display_get_cursor_buffer_for_id(struct display* display, int pointer,
	struct wl_cursor_image* image)
{
	struct custom_cursor* custom = display_get_custom_cursor(display, pointer);
	if (custom != NULL)
		return custom->buffer;

	return wl_cursor_image_get_buffer(image);
}

static void
custom_cursor_destroy(struct custom_cursor* cursor)
{
	if (cursor == NULL || !cursor->in_use)
		return;

	if (cursor->buffer)
		wl_buffer_destroy(cursor->buffer);
	if (cursor->pool)
		wl_shm_pool_destroy(cursor->pool);
	if (cursor->data)
		munmap(cursor->data, cursor->size);

	memset(cursor, 0, sizeof(*cursor));
}

static void
custom_cursor_destroy_all(void)
{
	for (int i = 0; i < MAX_CUSTOM_CURSORS; i++)
		custom_cursor_destroy(&s_custom_cursors[i]);
}

struct wl_cursor_image *
display_get_pointer_image(struct display *display, int pointer)
{
	struct wl_cursor *cursor = display_get_cursor_for_id(display, pointer);

	return cursor ? cursor->images[0] : NULL;
}

int32_t
window_create_custom_cursor(const uint8_t* bits, size_t bitsLength,
	int32_t width, int32_t height, int32_t bytesPerRow,
	int32_t colorSpace, int32_t hotX, int32_t hotY)
{
	(void)colorSpace;

	if (s_custom_cursor_display == NULL || s_custom_cursor_display->shm == NULL)
		return -1;
	if (bits == NULL || width <= 0 || height <= 0 || bytesPerRow <= 0)
		return -1;
	if (hotX < 0 || hotY < 0 || hotX >= width || hotY >= height)
		return -1;

	size_t minSize = (size_t)bytesPerRow * (size_t)height;
	if (bitsLength < minSize)
		return -1;

	int freeIndex = -1;
	for (int i = 0; i < MAX_CUSTOM_CURSORS; i++) {
		if (!s_custom_cursors[i].in_use) {
			freeIndex = i;
			break;
		}
	}
	if (freeIndex < 0)
		return -1;

	const size_t dstStride = (size_t)width * 4;
	const size_t dataSize = dstStride * (size_t)height;

	void* map = NULL;
	struct wl_shm_pool* pool = make_shm_pool(s_custom_cursor_display,
		(int)dataSize, &map);
	if (pool == NULL || map == NULL || map == MAP_FAILED) {
		if (pool)
			wl_shm_pool_destroy(pool);
		return -1;
	}

	for (int32_t y = 0; y < height; y++) {
		const uint8_t* srcRow = bits + (size_t)y * (size_t)bytesPerRow;
		uint8_t* dstRow = (uint8_t*)map + (size_t)y * dstStride;
		memcpy(dstRow, srcRow, dstStride);
	}

	struct wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0,
		width, height, (int)dstStride, WL_SHM_FORMAT_ARGB8888);
	if (buffer == NULL) {
		munmap(map, dataSize);
		wl_shm_pool_destroy(pool);
		return -1;
	}

	struct custom_cursor* cursor = &s_custom_cursors[freeIndex];
	memset(cursor, 0, sizeof(*cursor));
	cursor->in_use = true;
	cursor->buffer = buffer;
	cursor->pool = pool;
	cursor->data = map;
	cursor->size = dataSize;
	cursor->width = width;
	cursor->height = height;
	cursor->hotspot_x = hotX;
	cursor->hotspot_y = hotY;

	cursor->image.width = (uint32_t)width;
	cursor->image.height = (uint32_t)height;
	cursor->image.hotspot_x = (uint32_t)hotX;
	cursor->image.hotspot_y = (uint32_t)hotY;
	cursor->image.delay = 0;

	cursor->images[0] = &cursor->image;
	cursor->cursor.image_count = 1;
	cursor->cursor.images = cursor->images;
	cursor->cursor.name = NULL;

	return CUSTOM_CURSOR_BASE + freeIndex;
}

int
window_delete_custom_cursor(int32_t cursorID)
{
	if (cursorID < CUSTOM_CURSOR_BASE)
		return -1;

	int index = cursorID - CUSTOM_CURSOR_BASE;
	if (index < 0 || index >= MAX_CUSTOM_CURSORS)
		return -1;

	custom_cursor_destroy(&s_custom_cursors[index]);
	return 0;
}

static void
surface_flush(struct surface *surface)
{
	struct widget *widget = surface->widget;
	if (!surface->cairo_surface)
		return;

	if (surface->opaque_region) {
		wl_surface_set_opaque_region(surface->surface,
					     surface->opaque_region);
		wl_region_destroy(surface->opaque_region);
		surface->opaque_region = NULL;
	}

	if (surface->input_region) {
		wl_surface_set_input_region(surface->surface,
					    surface->input_region);
		wl_region_destroy(surface->input_region);
		surface->input_region = NULL;
	}

	int viewport_dest_width = widget ? widget->viewport_dest_width : -1;
	int viewport_dest_height = widget ? widget->viewport_dest_height : -1;

	if (surface->scale_percent != 100 && surface->window->display->viewporter &&
		viewport_dest_width == -1 && viewport_dest_height == -1) {
		viewport_dest_width = surface->allocation.width;
		viewport_dest_height = surface->allocation.height;
	}

	if (viewport_dest_width != -1 && viewport_dest_height != -1 &&
		surface->window->display->viewporter) {
		if (!surface->viewport) {
			surface->viewport = wp_viewporter_get_viewport(
				surface->window->display->viewporter, surface->surface);
		}
		if (surface->viewport) {
			wp_viewport_set_destination(surface->viewport,
				viewport_dest_width, viewport_dest_height);
		}
	} else if (surface->viewport && widget->viewport_dest_width == -1 &&
		widget->viewport_dest_height == -1) {
		wp_viewport_destroy(surface->viewport);
		surface->viewport = NULL;
	}

	surface->toysurface->swap(surface->toysurface,
				  surface->buffer_transform, surface->scale_percent,
				  &surface->server_allocation);

	cairo_surface_destroy(surface->cairo_surface);
	surface->cairo_surface = NULL;
}

int
window_has_focus(struct window *window)
{
	return window->focused;
}


static void
close_task_run(struct task *task, uint32_t events)
{
	struct window *window = container_of(task, struct window, close_task);
	/* Allow future close events to be deferred again for this window. */
	window->close_task.run = NULL;
	window->close_handler(window->user_data);
}

static void
window_close(struct window *window)
{
	if (window->close_handler && !window->close_task.run) {
		window->close_task.run = close_task_run;
		display_defer(window->display, &window->close_task);
	} else {
		display_exit(window->display);
	}
}

struct display *
window_get_display(struct window *window)
{
	return window->display;
}

static void
surface_create_surface(struct surface *surface, uint32_t flags)
{
	struct display *display = surface->window->display;
	struct rectangle allocation = surface->allocation;

	if (!surface->toysurface)
		surface->toysurface = shm_surface_create(display,
							 surface->surface,
							 flags, &allocation);

	surface->cairo_surface = surface->toysurface->prepare(
		surface->toysurface, 0, 0,
		allocation.width, allocation.height, flags,
		surface->buffer_transform, surface->scale_percent);
}

static void
window_create_main_surface(struct window *window)
{
	struct surface *surface = window->main_surface;
	uint32_t flags = 0;

	if (window->resizing)
		flags |= SURFACE_HINT_RESIZE;

	surface_create_surface(surface, flags);
}

int
window_get_buffer_transform(struct window *window)
{
	return window->main_surface->buffer_transform;
}

void
window_set_buffer_transform(struct window *window,
			    enum wl_output_transform transform)
{
	window->main_surface->buffer_transform = transform;
	wl_surface_set_buffer_transform(window->main_surface->surface,
					transform);
}

void
window_set_buffer_scale(struct window *window,
			int32_t scale)
{
	if (window == NULL)
		return;

	scale = buffer_scale_clamp(scale);

	window->main_surface->scale_percent = scale_percent_clamp(scale * 100);
	window->main_surface->buffer_scale = scale;
	wl_surface_set_buffer_scale(window->main_surface->surface,
				    scale);
}

static void
surface_set_display_scale_percent(struct surface *surface, int32_t scale_percent)
{
	int32_t wayland_buffer_scale;
	int32_t protocol_buffer_scale;

	if (surface == NULL)
		return;

	scale_percent = scale_percent_clamp(scale_percent);
	wayland_buffer_scale = scale_percent_to_wayland_buffer_scale(scale_percent);
	protocol_buffer_scale = scale_percent % 100 == 0 ? wayland_buffer_scale : 1;

	if (surface->scale_percent == scale_percent
		&& surface->buffer_scale == wayland_buffer_scale)
		return;

	surface->scale_percent = scale_percent;
	surface->buffer_scale = wayland_buffer_scale;

	if (surface->surface != NULL)
		wl_surface_set_buffer_scale(surface->surface, protocol_buffer_scale);

	if (surface->cairo_surface) {
		cairo_surface_destroy(surface->cairo_surface);
		surface->cairo_surface = NULL;
	}
}

void
window_set_display_scale_percent(struct window *window, int32_t scale_percent)
{
	struct surface *surface;

	if (window == NULL)
		return;

	wl_list_for_each(surface, &window->subsurface_list, link)
		surface_set_display_scale_percent(surface, scale_percent);
}

void
widget_set_buffer_scale(struct widget *widget,
			int32_t scale)
{
	if (widget->surface) {
		scale = buffer_scale_clamp(scale);

		widget->surface->scale_percent = scale_percent_clamp(scale * 100);
		widget->surface->buffer_scale = scale;
		if (widget->surface->surface) {
			wl_surface_set_buffer_scale(widget->surface->surface, scale);
		}
		// Destroy the Cairo surface so it will be recreated at the new scale
		if (widget->surface->cairo_surface) {
			cairo_surface_destroy(widget->surface->cairo_surface);
			widget->surface->cairo_surface = NULL;
		}
	}
}

void
widget_set_display_scale_percent(struct widget *widget, int32_t scale_percent)
{
	if (widget == NULL)
		return;
	surface_set_display_scale_percent(widget->surface, scale_percent);
}

uint32_t
window_get_buffer_scale(struct window *window)
{
	return window->main_surface->buffer_scale;
}

uint32_t
window_get_output_scale(struct window *window)
{
	struct window_output *window_output;
	struct window_output *window_output_tmp;
	int scale_percent = window->main_surface != NULL
		? window->main_surface->preferred_scale_percent : 0;

	if (scale_percent >= 100)
		return scale_percent;

	scale_percent = 100;

	wl_list_for_each_safe(window_output, window_output_tmp,
			      &window->window_output_list, link) {
		int output_scale_percent = window_output->output->scale * 100;
		if (output_scale_percent > scale_percent)
			scale_percent = output_scale_percent;
	}

	return scale_percent;
}

static void window_frame_destroy(struct window_frame *frame);

static void
surface_destroy(struct surface *surface)
{
	if (surface->frame_cb)
		wl_callback_destroy(surface->frame_cb);

	if (surface->input_region)
		wl_region_destroy(surface->input_region);

	if (surface->opaque_region)
		wl_region_destroy(surface->opaque_region);

	if (surface->subsurface)
		wl_subsurface_destroy(surface->subsurface);

	if (surface->viewport)
		wp_viewport_destroy(surface->viewport);

	/* Its preferred_scale events would reach the freed surface */
	if (surface->fractional_scale)
		wp_fractional_scale_v1_destroy(surface->fractional_scale);

	if (surface->cm_surface)
		xx_color_management_surface_v4_destroy(surface->cm_surface);

	wl_surface_destroy(surface->surface);

	if (surface->toysurface)
		surface->toysurface->destroy(surface->toysurface);

	wl_list_remove(&surface->link);
	free(surface);
}

void
window_destroy(struct window *window)
{
	struct display *display = window->display;
	struct input *input;
	struct tablet_tool *tool;
	struct window_output *window_output;
	struct window_output *window_output_tmp;

	wl_list_remove(&window->redraw_task.link);

	{
		struct window *child;
		wl_list_for_each(child, &display->window_list, link) {
			if (child->popup_parent == window)
				child->popup_parent = NULL;
		}
	}

	wl_list_for_each(input, &display->input_list, link) {
		struct touch_point *tp, *tmp;

		if (input->touch_focus == window) {
			wl_list_for_each_safe(tp, tmp,
					      &input->touch_point_list,
					      link) {
				wl_list_remove(&tp->link);
				free(tp);
			}

			input->touch_focus = NULL;
			/* the finger's up won't come to us any more */
			input->touch_emulating = false;
			input->touch_emulated_widget = NULL;
		}
		if (input->pointer_focus == window)
			input->pointer_focus = NULL;
		if (input->keyboard_focus == window)
			input->keyboard_focus = NULL;
		if (input->text_input_window == window) {
			if (input->text_input_enabled && input->text_input != NULL) {
				zwp_text_input_v3_disable(input->text_input);
				zwp_text_input_v3_commit(input->text_input);
				input->text_input_enabled = false;
			}
			input->text_input_window = NULL;
			reset_pending_text_input(input);
		}
		if (input->menu_dismiss_window == window)
			input->menu_dismiss_window = NULL;
		if (input->locked_window == window)
			input->locked_window = NULL;
		if (input->confined_window == window)
			input->confined_window = NULL;
		if (input->focus_widget &&
		    input->focus_widget->window == window)
			input->focus_widget = NULL;
		if (input->grab && input->grab->window == window) {
			input->grab = NULL;
			input->grab_button = 0;
		}

		wl_list_for_each_safe(tp, tmp, &input->touch_point_list, link) {
			if (tp->widget && tp->widget->window == window) {
				wl_list_remove(&tp->link);
				free(tp);
			}
		}

		wl_list_for_each(tool, &input->tablet_tool_list, link) {
			if (tool->focus == window)
				tool->focus = NULL;
			if (tool->focus_widget && tool->focus_widget->window == window)
				tool->focus_widget = NULL;
		}
	}

	wl_list_for_each_safe(window_output, window_output_tmp,
			      &window->window_output_list, link) {
		free (window_output);
	}

	if (window->frame)
		window_frame_destroy(window->frame);

	window_detach_popup_callback_data(window);

	if (window->xdg_toplevel_decoration) {
		wl_proxy_set_user_data((struct wl_proxy *)window->xdg_toplevel_decoration, NULL);
		zxdg_toplevel_decoration_v1_destroy(window->xdg_toplevel_decoration);
	}
	if (window->xdg_toplevel) {
		wl_proxy_set_user_data((struct wl_proxy *)window->xdg_toplevel, NULL);
		xdg_toplevel_destroy(window->xdg_toplevel);
	}
	if (window->xdg_popup) {
		wl_proxy_set_user_data((struct wl_proxy *)window->xdg_popup, NULL);
		xdg_popup_destroy(window->xdg_popup);
	}
	if (window->xdg_surface) {
		wl_proxy_set_user_data((struct wl_proxy *)window->xdg_surface, NULL);
		xdg_surface_destroy(window->xdg_surface);
	}

	surface_destroy(window->main_surface);

	wl_list_remove(&window->link);

	free(window->title);
	free(window->appid);
	pthread_mutex_destroy(&window->text_input_lock);
	free(window);
}

void
window_deferred_destroy(struct window *window)
{
	/* AI: Remove any pending tasks to prevent use-after-free */
	wl_list_remove(&window->redraw_task.link);
	wl_list_init(&window->redraw_task.link);  /* Reinit to keep list valid */
	
	wl_list_insert(window->display->deferred_window_deletion_list.prev, &window->delete_link);
}

static struct widget *
widget_find_widget(struct widget *widget, int32_t x, int32_t y)
{
	struct widget *child, *target;
	int alloc_x, alloc_y, width, height;
	double scale;

	wl_list_for_each(child, &widget->child_list, link) {
		target = widget_find_widget(child, x, y);
		if (target)
			return target;
	}

	alloc_x = widget->allocation.x;
	alloc_y = widget->allocation.y;
	width = widget->allocation.width;
	height = widget->allocation.height;

	if (widget->viewport_dest_width != -1 &&
	    widget->viewport_dest_height != -1) {
		scale = widget->viewport_dest_width / (double) width;
		alloc_x = alloc_x * scale;
		width = widget->viewport_dest_width;

		scale = widget->viewport_dest_height / (double) height;
		alloc_y = alloc_y * scale;
		height = widget->viewport_dest_height;
	}

	if (alloc_x <= x && x < alloc_x + width &&
	    alloc_y <= y && y < alloc_y + height) {
		return widget;
	}

	return NULL;
}

static struct widget *
window_find_widget(struct window *window, int32_t x, int32_t y)
{
	struct surface *surface;
	struct widget *widget;

	wl_list_for_each(surface, &window->subsurface_list, link) {
		if (!surface->widget)
			continue;
		widget = widget_find_widget(surface->widget, x, y);
		if (widget)
			return widget;
	}

	return NULL;
}

static struct widget *
widget_create(struct window *window, struct surface *surface, void *data)
{
	struct widget *widget;

	widget = xzalloc(sizeof *widget);
	widget->window = window;
	widget->surface = surface;
	widget->user_data = data;
	widget->allocation = surface->allocation;
	wl_list_init(&widget->child_list);
	widget->opaque = 0;
	widget->tooltip = NULL;
	widget->tooltip_count = 0;
	widget->default_cursor = CURSOR_LEFT_PTR;
	widget->default_tablet_cursor = CURSOR_LEFT_PTR;
	widget->use_cairo = 1;
	widget->viewport_dest_width = -1;
	widget->viewport_dest_height = -1;

	return widget;
}

struct widget *
window_add_widget(struct window *window, void *data)
{
	struct widget *widget;

	widget = widget_create(window, window->main_surface, data);
	wl_list_init(&widget->link);
	window->main_surface->widget = widget;

	return widget;
}

struct widget *
window_get_topview_widget(struct window *window)
{
	if (window == NULL)
		return NULL;

	return window->topview_widget;
}

void
window_set_topview_widget(struct window *window, struct widget *widget)
{
	if (window == NULL)
		return;

	window->topview_widget = widget;
}

/* Returns 1 if the main surface already has a widget (set by frame or prior add). */
int
window_has_main_widget(struct window *window)
{
	return window->main_surface->widget != NULL;
}

struct window *
widget_get_window(struct widget *widget)
{
	return widget ? widget->window : NULL;
}

struct widget *
widget_add_widget(struct widget *parent, void *data)
{
	struct widget *widget;

	widget = widget_create(parent->window, parent->surface, data);
	wl_list_insert(parent->child_list.prev, &widget->link);

	return widget;
}

void
widget_destroy(struct widget *widget)
{
	struct display *display = widget->window->display;
	struct surface *surface = widget->surface;
	struct input *input;
	struct tablet_tool *tool;

	/* Destroy the sub-surface along with the root widget. A main
	 * surface outlives its root widget (a frameless window's topview is
	 * one), so forget the widget there: a resize or redraw already queued
	 * for the window would otherwise use it after it is freed. */
	if (surface->widget == widget) {
		if (surface->subsurface)
			surface_destroy(widget->surface);
		else
			surface->widget = NULL;
	}
	if (widget->window->topview_widget == widget)
		widget->window->topview_widget = NULL;

	if (widget->tooltip)
		widget_destroy_tooltip(widget);

	wl_list_for_each(input, &display->input_list, link) {
		struct touch_point *tp, *tmp;

		if (input->focus_widget == widget)
			input->focus_widget = NULL;
		if (input->grab == widget) {
			input->grab = NULL;
			input->grab_button = 0;
		}

		if (input->touch_emulated_widget == widget)
			input->touch_emulated_widget = NULL;
		wl_list_for_each_safe(tp, tmp, &input->touch_point_list, link) {
			if (tp->widget == widget) {
				/* its up will find no touch point: stop emulating
				 * now, or no later finger would */
				if (input->touch_emulating
				    && input->touch_emulated_id == tp->id)
					input->touch_emulating = false;
				wl_list_remove(&tp->link);
				free(tp);
			}
		}

		wl_list_for_each(tool, &input->tablet_tool_list, link) {
			if (tool->focus_widget == widget)
				tool->focus_widget = NULL;
		}
	}

	wl_list_remove(&widget->link);
	free(widget);
}

void
widget_deferred_destroy(struct widget *widget)
{
	/* AI: Clear all handlers to prevent use-after-free when window's user_data (BWindow) is freed */
	widget->resize_handler = NULL;
	widget->redraw_handler = NULL;
	widget->enter_handler = NULL;
	widget->leave_handler = NULL;
	widget->motion_handler = NULL;
	widget->idle_handler = NULL;
	widget->button_handler = NULL;
	widget->user_data = NULL;  /* Clear user_data to prevent use-after-free */
	
	wl_list_insert(widget->window->display->deferred_widget_deletion_list.prev, &widget->delete_link);
}

void
widget_set_default_cursor(struct widget *widget, int cursor)
{
	widget->default_cursor = cursor;
}

void
widget_set_default_tablet_cursor(struct widget *widget, int cursor)
{
	widget->default_tablet_cursor = cursor;
}

void
widget_get_allocation(struct widget *widget, struct rectangle *allocation)
{
	*allocation = widget->allocation;
}

void
widget_set_user_data(struct widget *widget, void *user_data)
{
	widget->user_data = user_data;
}

void
widget_set_size(struct widget *widget, int32_t width, int32_t height)
{
	widget->allocation.width = width;
	widget->allocation.height = height;
}

void
widget_set_allocation(struct widget *widget,
		      int32_t x, int32_t y, int32_t width, int32_t height)
{
	widget->allocation.x = x;
	widget->allocation.y = y;
	widget_set_size(widget, width, height);
}

void
widget_set_transparent(struct widget *widget, int transparent)
{
	widget->opaque = !transparent;
}

void *
widget_get_user_data(struct widget *widget)
{
	return widget->user_data;
}

static cairo_surface_t *
widget_get_cairo_surface(struct widget *widget)
{
	struct surface *surface = widget->surface;
	struct window *window = widget->window;

	assert(widget->use_cairo);

	if (!surface->cairo_surface) {
		if (surface == window->main_surface)
			window_create_main_surface(window);
		else
			surface_create_surface(surface, 0);
		
		// Don't set Cairo device scale on widget surface - it's already at physical resolution
		// and we're copying physical pixels from the backing surface
	}

	return surface->cairo_surface;
}

static void
widget_cairo_update_transform(struct widget *widget, cairo_t *cr)
{
	struct surface *surface = widget->surface;
	struct weston_matrix matrix;
	cairo_matrix_t m;

	weston_matrix_init_transform(&matrix, surface->buffer_transform,
				     0, 0,
				     surface->allocation.width,
				     surface->allocation.height,
				     surface->scale_percent / 100.0f);
	cairo_matrix_init(&m, matrix.d[0], matrix.d[1], matrix.d[4],
			  matrix.d[5], matrix.d[12], matrix.d[13]);
	cairo_transform(cr, &m);
}

cairo_t *
widget_cairo_create(struct widget *widget)
{
	struct surface *surface = widget->surface;
	cairo_surface_t *cairo_surface;
	cairo_t *cr;

	cairo_surface = widget_get_cairo_surface(widget);
	cr = cairo_create(cairo_surface);

	widget_cairo_update_transform(widget, cr);

	cairo_translate(cr, -surface->allocation.x, -surface->allocation.y);

	return cr;
}

cairo_t *
widget_cairo_create_debug(struct widget *widget)
{
	struct surface *surface = widget->surface;
	cairo_surface_t *cairo_surface;
	cairo_t *cr;

	cairo_surface = widget_get_cairo_surface(widget);
	cr = cairo_create(cairo_surface);

	widget_cairo_update_transform(widget, cr);

	cairo_translate(cr, -surface->allocation.x, -surface->allocation.y);

	return cr;
}


struct wl_surface *
widget_get_wl_surface(struct widget *widget)
{
	return widget->surface->surface;
}

struct wl_subsurface *
widget_get_wl_subsurface(struct widget *widget)
{
	return widget->surface->subsurface;
}

uint32_t
widget_get_last_time(struct widget *widget)
{
	return widget->surface->last_time;
}

void
widget_input_region_add(struct widget *widget, const struct rectangle *rect)
{
	struct wl_compositor *comp = widget->window->display->compositor;
	struct surface *surface = widget->surface;

	if (!surface->input_region)
		surface->input_region = wl_compositor_create_region(comp);

	if (rect) {
		wl_region_add(surface->input_region,
			      rect->x, rect->y, rect->width, rect->height);
	}
}

void
widget_set_resize_handler(struct widget *widget,
			  widget_resize_handler_t handler)
{
	widget->resize_handler = handler;
}

void
widget_set_redraw_handler(struct widget *widget,
			  widget_redraw_handler_t handler)
{
	widget->redraw_handler = handler;
}

void
widget_set_enter_handler(struct widget *widget, widget_enter_handler_t handler)
{
	widget->enter_handler = handler;
}

void
widget_set_leave_handler(struct widget *widget, widget_leave_handler_t handler)
{
	widget->leave_handler = handler;
}

void
widget_set_motion_handler(struct widget *widget,
			  widget_motion_handler_t handler)
{
	widget->motion_handler = handler;
}

void
widget_set_idle_handler(struct widget *widget,
			widget_idle_handler_t handler)
{
	widget->idle_handler = handler;
}

void
widget_set_button_handler(struct widget *widget,
			  widget_button_handler_t handler)
{
	widget->button_handler = handler;
}

void
widget_set_touch_up_handler(struct widget *widget,
			    widget_touch_up_handler_t handler)
{
	widget->touch_up_handler = handler;
}

void
widget_set_touch_down_handler(struct widget *widget,
			      widget_touch_down_handler_t handler)
{
	widget->touch_down_handler = handler;
}

void
widget_set_touch_motion_handler(struct widget *widget,
				widget_touch_motion_handler_t handler)
{
	widget->touch_motion_handler = handler;
}

void
widget_set_touch_frame_handler(struct widget *widget,
			       widget_touch_frame_handler_t handler)
{
	widget->touch_frame_handler = handler;
}

void
widget_set_touch_cancel_handler(struct widget *widget,
				widget_touch_cancel_handler_t handler)
{
	widget->touch_cancel_handler = handler;
}

void
widget_set_axis_handler(struct widget *widget,
			widget_axis_handler_t handler)
{
	widget->axis_handler = handler;
}

void
widget_set_pointer_frame_handler(struct widget *widget,
				 widget_pointer_frame_handler_t handler)
{
	widget->pointer_frame_handler = handler;
}

void
widget_set_axis_handlers(struct widget *widget,
			widget_axis_handler_t axis_handler,
			widget_axis_source_handler_t axis_source_handler,
			widget_axis_stop_handler_t axis_stop_handler,
			widget_axis_discrete_handler_t axis_discrete_handler)
{
	widget->axis_handler = axis_handler;
	widget->axis_source_handler = axis_source_handler;
	widget->axis_stop_handler = axis_stop_handler;
	widget->axis_discrete_handler = axis_discrete_handler;
}

void
widget_set_tablet_tool_axis_handlers(struct widget *widget,
				     widget_tablet_tool_motion_handler_t motion,
				     widget_tablet_tool_pressure_handler_t pressure,
				     widget_tablet_tool_distance_handler_t distance,
				     widget_tablet_tool_tilt_handler_t tilt,
				     widget_tablet_tool_rotation_handler_t rotation,
				     widget_tablet_tool_slider_handler_t slider,
				     widget_tablet_tool_wheel_handler_t wheel)
{
	widget->tablet_tool_motion_handler = motion;
	widget->tablet_tool_pressure_handler = pressure;
	widget->tablet_tool_distance_handler = distance;
	widget->tablet_tool_tilt_handler = tilt;
	widget->tablet_tool_rotation_handler = rotation;
	widget->tablet_tool_slider_handler = slider;
	widget->tablet_tool_wheel_handler = wheel;
}

void
widget_set_tablet_tool_up_handler(struct widget *widget,
				  widget_tablet_tool_up_handler_t handler)
{
	widget->tablet_tool_up_handler = handler;
}

void
widget_set_tablet_tool_down_handler(struct widget *widget,
				    widget_tablet_tool_down_handler_t handler)
{
	widget->tablet_tool_down_handler = handler;
}

void
widget_set_tablet_tool_proximity_handlers(struct widget *widget,
					  widget_tablet_tool_proximity_in_handler_t in_handler,
					  widget_tablet_tool_proximity_out_handler_t out_handler)
{
	widget->tablet_tool_prox_in_handler = in_handler;
	widget->tablet_tool_prox_out_handler = out_handler;
}

void
widget_set_tablet_tool_button_handler(struct widget *widget,
				      widget_tablet_tool_button_handler_t handler)
{
	widget->tablet_tool_button_handler = handler;
}

void
widget_set_tablet_tool_frame_handler(struct widget *widget,
				     widget_tablet_tool_frame_handler_t handler)
{
	widget->tablet_tool_frame_handler = handler;
}

static void
window_schedule_redraw_task(struct window *window);

void
widget_schedule_redraw(struct widget *widget)
{
	if (widget == NULL || widget->surface == NULL || widget->window == NULL)
		return;

	DBG_OBJ(widget->surface->surface, "widget %p\n", widget);
	widget->surface->redraw_needed = 1;
	window_schedule_redraw_task(widget->window);
}

void
widget_set_use_cairo(struct widget *widget,
		     int use_cairo)
{
	widget->use_cairo = use_cairo;
}

int
widget_set_viewport_destination(struct widget *widget, int width, int height)
{
	struct window *window = widget->window;
	struct display *display = window->display;
	struct surface *surface = widget->surface;
	if (!display->viewporter)
		return -1;

	if (width == -1 && height == -1) {
		if (surface->viewport) {
			wp_viewport_destroy(surface->viewport);
			surface->viewport = NULL;
		}

		widget->viewport_dest_width = -1;
		widget->viewport_dest_height = -1;
		return 0;
	}

	if (!surface->viewport) {
		surface->viewport = wp_viewporter_get_viewport(display->viewporter,
				surface->surface);
		if (!surface->viewport)
			return -1;

		if (surface->fractional_scale) {
			wp_fractional_scale_v1_destroy(surface->fractional_scale);
			surface->fractional_scale = NULL;
		}
	}

	widget->viewport_dest_width = width;
	widget->viewport_dest_height = height;

	return 0;
}

cairo_surface_t *
window_get_surface(struct window *window)
{
	cairo_surface_t *cairo_surface;

	if (!window->main_surface->widget)
		return NULL;
	cairo_surface = widget_get_cairo_surface(window->main_surface->widget);

	return cairo_surface_reference(cairo_surface);
}

struct wl_surface *
window_get_wl_surface(struct window *window)
{
	return window->main_surface->surface;
}

static void
tooltip_redraw_handler(struct widget *widget, void *data)
{
	cairo_t *cr;
	const int32_t r = 3;
	struct tooltip *tooltip = data;
	int32_t width, height;

	cr = widget_cairo_create(widget);
	cairo_translate(cr, widget->allocation.x, widget->allocation.y);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
	cairo_paint(cr);

	width = widget->allocation.width;
	height = widget->allocation.height;
	rounded_rect(cr, 0, 0, width, height, r);

	cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	cairo_set_source_rgba(cr, 0.0, 0.0, 0.4, 0.8);
	cairo_fill(cr);

	cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.85);
	cairo_move_to(cr, 10, 17);
	cairo_set_font_size(cr, 14);
	cairo_show_text(cr, tooltip->entry);
	cairo_destroy(cr);
}

static cairo_text_extents_t
get_text_extents(struct display *display, struct tooltip *tooltip)
{
	cairo_t *cr;
	cairo_text_extents_t extents;

	/* Use the dummy_surface because the tooltip's surface was not
	 * created yet, and parent does not have a valid surface
	 * outside repaint, either.
	 */
	cr = cairo_create(display->dummy_surface);
	cairo_set_font_size(cr, 14);
	cairo_text_extents(cr, tooltip->entry, &extents);
	cairo_destroy(cr);

	return extents;
}

static int
window_create_tooltip(struct tooltip *tooltip)
{
	struct widget *parent = tooltip->parent;
	struct display *display = parent->window->display;
	const int offset_y = 27;
	const int margin = 3;
	cairo_text_extents_t extents;

	if (tooltip->widget)
		return 0;

	tooltip->widget = window_add_subsurface(parent->window, tooltip, SUBSURFACE_DESYNCHRONIZED);

	extents = get_text_extents(display, tooltip);
	widget_set_redraw_handler(tooltip->widget, tooltip_redraw_handler);
	widget_set_allocation(tooltip->widget,
			      tooltip->x, tooltip->y + offset_y,
			      extents.width + 20, 20 + margin * 2);

	return 0;
}

void
widget_destroy_tooltip(struct widget *parent)
{
	struct tooltip *tooltip = parent->tooltip;

	parent->tooltip_count = 0;
	if (!tooltip)
		return;

	if (tooltip->widget) {
		widget_destroy(tooltip->widget);
		tooltip->widget = NULL;
	}

	toytimer_fini(&tooltip->timer);
	free(tooltip->entry);
	free(tooltip);
	parent->tooltip = NULL;
}

static void
tooltip_func(struct toytimer *tt)
{
	struct tooltip *tooltip = container_of(tt, struct tooltip, timer);

	window_create_tooltip(tooltip);
}

static void
idle_timer_func(struct toytimer *tt)
{
	struct input *input = container_of(tt, struct input, idle_timer);
	struct widget *widget = input->focus_widget;

	input->idle_timer_running = false;

	if (widget && widget->idle_handler) {
		widget->idle_handler(widget, input, 0, input->sx, input->sy, widget->user_data);
	}
}

#define TOOLTIP_TIMEOUT 500
static int
tooltip_timer_reset(struct tooltip *tooltip)
{
	toytimer_arm_once_usec(&tooltip->timer, TOOLTIP_TIMEOUT * 1000);

	return 0;
}

int
widget_set_tooltip(struct widget *parent, char *entry, float x, float y)
{
	struct tooltip *tooltip = parent->tooltip;

	parent->tooltip_count++;
	if (tooltip) {
		tooltip->x = x;
		tooltip->y = y;
		tooltip_timer_reset(tooltip);
		return 0;
	}

	/* the handler might be triggered too fast via input device motion, so
	 * we need this check here to make sure tooltip is fully initialized */
	if (parent->tooltip_count > 1)
		return 0;

	tooltip = malloc(sizeof *tooltip);
	if (!tooltip)
		return -1;

	parent->tooltip = tooltip;
	tooltip->parent = parent;
	tooltip->widget = NULL;
	tooltip->x = x;
	tooltip->y = y;
	tooltip->entry = strdup(entry);
	toytimer_init(&tooltip->timer, CLOCK_MONOTONIC,
		      parent->window->display, tooltip_func);
	tooltip_timer_reset(tooltip);

	return 0;
}

static void
frame_resize_handler(struct widget *widget,
		     int32_t width, int32_t height, void *data)
{
	struct window_frame *frame = data;
	struct widget *child = frame->child;
	struct rectangle interior;
	struct rectangle input;
	struct rectangle opaque;

	/* For popup windows without frame decorations, use simple passthrough */
	if (!frame->frame || widget->window->fullscreen) {
		interior.x = 0;
		interior.y = 0;
		interior.width = width;
		interior.height = height;
	} else {
		frame_resize(frame->frame, width, height);
		frame_interior(frame->frame, &interior.x, &interior.y,
			       &interior.width, &interior.height);
	}

	widget_set_allocation(child, interior.x, interior.y,
			      interior.width, interior.height);

	/* For popup windows, child == widget, so don't recurse */
	if (child->resize_handler && child != widget) {
		/* The frame child can carry toolkit-specific widget user_data.
		 * Resize notifications, however, are window-level events and must
		 * always use the window user_data (BWindow*) set at create time. */
		child->resize_handler(child, interior.width, interior.height,
				      widget->window->user_data);

		if (!frame->frame || widget->window->fullscreen) {
			width = child->allocation.width;
			height = child->allocation.height;
		} else {
			frame_resize_inside(frame->frame,
					    child->allocation.width,
					    child->allocation.height);
			width = frame_width(frame->frame);
			height = frame_height(frame->frame);
		}
	}

	widget_set_allocation(widget, 0, 0, width, height);

	widget->surface->input_region =
		wl_compositor_create_region(widget->window->display->compositor);
	if (!frame->frame || !widget->window->fullscreen) {
		if (frame->frame) {
			frame_input_rect(frame->frame, &input.x, &input.y,
					 &input.width, &input.height);
			wl_region_add(widget->surface->input_region,
				      input.x, input.y, input.width, input.height);
		} else {
			/* Popup window: full widget is input region */
			wl_region_add(widget->surface->input_region, 0, 0, width, height);
		}
	} else {
		wl_region_add(widget->surface->input_region, 0, 0, width, height);
	}

	widget_set_allocation(widget, 0, 0, width, height);

	if (child->opaque) {
		if (!frame->frame || !widget->window->fullscreen) {
			if (frame->frame) {
				frame_opaque_rect(frame->frame, &opaque.x, &opaque.y,
						  &opaque.width, &opaque.height);

				wl_region_add(widget->surface->opaque_region,
					      opaque.x, opaque.y,
					      opaque.width, opaque.height);
			} else {
				/* Popup window: full widget is opaque */
				wl_region_add(widget->surface->opaque_region,
					      0, 0, width, height);
			}
		} else {
			wl_region_add(widget->surface->opaque_region,
				      0, 0, width, height);
		}
	}


	widget_schedule_redraw(widget);
}

static void
frame_redraw_handler(struct widget *widget, void *data)
{
	cairo_t *cr;
	struct window_frame *frame = data;
	struct window *window = widget->window;

	if (window->fullscreen)
		return;

	/* Popup windows don't have frame decorations */
	if (!frame->frame)
		return;

	cr = widget_cairo_create(widget);

	frame_repaint(frame->frame, cr);

	cairo_destroy(cr);
}

static int
frame_get_pointer_image_for_location(struct window_frame *frame,
				     enum theme_location location)
{
	struct window *window = frame->widget->window;

	if (window->custom)
		return CURSOR_LEFT_PTR;

	switch (location) {
	case THEME_LOCATION_RESIZING_TOP:
		return CURSOR_TOP;
	case THEME_LOCATION_RESIZING_BOTTOM:
		return CURSOR_BOTTOM;
	case THEME_LOCATION_RESIZING_LEFT:
		return CURSOR_LEFT;
	case THEME_LOCATION_RESIZING_RIGHT:
		return CURSOR_RIGHT;
	case THEME_LOCATION_RESIZING_TOP_LEFT:
		return CURSOR_TOP_LEFT;
	case THEME_LOCATION_RESIZING_TOP_RIGHT:
		return CURSOR_TOP_RIGHT;
	case THEME_LOCATION_RESIZING_BOTTOM_LEFT:
		return CURSOR_BOTTOM_LEFT;
	case THEME_LOCATION_RESIZING_BOTTOM_RIGHT:
		return CURSOR_BOTTOM_RIGHT;
	case THEME_LOCATION_EXTERIOR:
	case THEME_LOCATION_TITLEBAR:
	default:
		return CURSOR_LEFT_PTR;
	}
}

static void
frame_menu_func(void *data, struct input *input, int index)
{
	struct window *window = data;

	switch (index) {
	case 0: /* close */
		window_close(window);
		break;
	case 1: /* fullscreen */
		/* we don't have a way to get out of fullscreen for now */
		if (window->fullscreen_handler)
			window->fullscreen_handler(window, window->user_data);
		break;
	}
}

void
window_show_frame_menu(struct window *window,
		       struct input *input, uint32_t time)
{
	int32_t x, y;
	int count;

	static const char *entries[] = {
		"Close",
		"Fullscreen"
	};

	if (window->fullscreen_handler)
		count = ARRAY_LENGTH(entries);
	else
		count = ARRAY_LENGTH(entries) - 1;

	input_get_position(input, &x, &y);
	window_show_menu(window->display, input, time, window,
			 x - 10, y - 10, frame_menu_func, window, entries, count);
}

static int
frame_enter_handler(struct widget *widget,
		    struct input *input, float x, float y, void *data)
{
	struct window_frame *frame = data;
	enum theme_location location;

	location = frame_pointer_enter(frame->frame, input, x, y);
	if (frame_status(frame->frame) & FRAME_STATUS_REPAINT)
		widget_schedule_redraw(frame->widget);

	return frame_get_pointer_image_for_location(data, location);
}

static int
frame_motion_handler(struct widget *widget,
		     struct input *input, uint32_t time,
		     float x, float y, void *data)
{
	struct window_frame *frame = data;
	enum theme_location location;

	location = frame_pointer_motion(frame->frame, input, x, y);
	if (frame_status(frame->frame) & FRAME_STATUS_REPAINT)
		widget_schedule_redraw(frame->widget);

	return frame_get_pointer_image_for_location(data, location);
}

static void
frame_leave_handler(struct widget *widget,
		    struct input *input, void *data)
{
	struct window_frame *frame = data;

	frame_pointer_leave(frame->frame, input);
	if (frame_status(frame->frame) & FRAME_STATUS_REPAINT)
		widget_schedule_redraw(frame->widget);
}

static void
frame_handle_status(struct window_frame *frame, struct input *input,
		    uint32_t time, enum theme_location location)
{
	struct window *window = frame->widget->window;
	uint32_t status;

	status = frame_status(frame->frame);
	if (status & FRAME_STATUS_REPAINT)
		widget_schedule_redraw(frame->widget);

	if (status & FRAME_STATUS_MINIMIZE) {
		window_set_minimized(window);
		frame_status_clear(frame->frame, FRAME_STATUS_MINIMIZE);
	}

	if (status & FRAME_STATUS_MENU) {
		window_show_frame_menu(window, input, time);
		frame_status_clear(frame->frame, FRAME_STATUS_MENU);
	}

	if (status & FRAME_STATUS_MAXIMIZE) {
		if ((window->cosmoe_flags & (COSMOE_WINDOW_FLAG_NOT_RESIZABLE
			| COSMOE_WINDOW_FLAG_NOT_ZOOMABLE)) == 0) {
			window_set_maximized(window, !window->maximized);
		}
		frame_status_clear(frame->frame, FRAME_STATUS_MAXIMIZE);
	}

	if (status & FRAME_STATUS_CLOSE) {
		/* CLOSE must be edge-triggered. If this bit remains set on a reused
		 * frame after hide/show, subsequent titlebar interactions can retrigger
		 * close immediately. */
		frame_status_clear(frame->frame, FRAME_STATUS_CLOSE);
		window_close(window);
		return;
	}

	if ((status & FRAME_STATUS_MOVE) && window->xdg_toplevel) {
		/* Request the move before closing menus. Destroying the menu
		 * popup first cancels this button press, so the drag never starts. */
		input_ungrab(input);
		xdg_toplevel_move(window->xdg_toplevel,
				  input_get_seat(input),
				  window->display->serial);
		if (window->move_start_handler != NULL) {
			window->move_start_handler(window, window->move_start_user_data);
		}

		frame_status_clear(frame->frame, FRAME_STATUS_MOVE);
	}

	if ((status & FRAME_STATUS_RESIZE) && window->xdg_toplevel) {
		input_ungrab(input);

		xdg_toplevel_resize(window->xdg_toplevel,
				    input_get_seat(input),
				    window->display->serial,
				    location);

		frame_status_clear(frame->frame, FRAME_STATUS_RESIZE);
	}
}

#define DOUBLE_CLICK_PERIOD 250
static void
frame_button_handler(struct widget *widget,
		     struct input *input, uint32_t time,
		     uint32_t button, enum wl_pointer_button_state state,
		     void *data)

{
	struct window_frame *frame = data;
	enum theme_location location;

	frame->double_click = 0;
	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		if (time - frame->last_time <= DOUBLE_CLICK_PERIOD) {
			frame->double_click = 1;
			frame->did_double = 1;
		} else
			frame->did_double = 0;

		frame->last_time = time;
	} else if (frame->did_double == 1) {
		frame->double_click = 1;
		frame->did_double = 0;
	}

	if (frame->double_click)
		location = frame_double_click(frame->frame, input,
					      button, state);
	else
		location = frame_pointer_button(frame->frame, input,
						button, state);

	frame_handle_status(frame, input, time, location);
}

static void
frame_touch_down_handler(struct widget *widget, struct input *input,
			 uint32_t serial, uint32_t time, int32_t id,
			 float x, float y, void *data)
{
	struct window_frame *frame = data;

	frame->double_click = 0;
	if (time - frame->last_time <= DOUBLE_CLICK_PERIOD &&
	    frame->last_id == id) {
		frame->double_click = 1;
		frame->did_double = 1;
		frame->double_id = id;
	} else
		frame->did_double = 0;

	frame->last_time = time;
	frame->last_id = id;

	if (frame->double_click)
		frame_double_touch_down(frame->frame, input, id, x, y);
	else
		frame_touch_down(frame->frame, input, id, x, y);

	frame_handle_status(frame, input, time, THEME_LOCATION_CLIENT_AREA);
}

static void
frame_touch_up_handler(struct widget *widget,
			 struct input *input, uint32_t serial, uint32_t time,
			 int32_t id, void *data)
{
	struct window_frame *frame = data;

	if (frame->double_id == id && frame->did_double) {
		frame->did_double = 0;
		frame->double_id = 0;
		frame_double_touch_up(frame->frame, input, id);
	} else
		frame_touch_up(frame->frame, input, id);
	frame_handle_status(frame, input, time, THEME_LOCATION_CLIENT_AREA);
}

static int
frame_tablet_tool_motion_handler(struct widget *widget,
				 struct tablet_tool *tool,
				 float x, float y,
				 void *data)
{
	struct window_frame *frame = data;
	enum theme_location location;

	location = frame_tablet_tool_motion(frame->frame, tool, x, y);
	if (frame_status(frame->frame) & FRAME_STATUS_REPAINT)
		widget_schedule_redraw(frame->widget);

	frame_get_pointer_image_for_location(data, location);

	return CURSOR_LEFT_PTR;
}

static void
frame_tablet_tool_down_handler(struct widget *widget,
			       struct tablet_tool *tool,
			       void *data)
{
	struct window_frame *frame = data;
	enum theme_location location;
	uint32_t time = 0; /* FIXME: we should be doing this in the frame
			      handler where we have the timestamp  */

	/* Map a stylus touch to the left mouse button */
	location = frame_pointer_button(frame->frame, tool, BTN_LEFT, 1);
	frame_handle_status(frame, tool->input, time, location);
}

static void
frame_tablet_tool_up_handler(struct widget *widget, struct tablet_tool *tool,
			     void *data)
{
	struct window_frame *frame = data;
	enum theme_location location;
	uint32_t time = 0; /* FIXME: we should be doing this in the frame
			      handler where we have the timestamp  */

	/* Map the stylus leaving contact with the tablet as releasing the left
	 * mouse button */
	location = frame_pointer_button(frame->frame, tool, BTN_LEFT, 0);
	frame_handle_status(frame, tool->input, time, location);
}

static int
window_prefers_system_decorations(struct window *window)
{
	return window != NULL
		&& !window->custom
		&& !window_uses_panel(window)
		&& !(window->cosmoe_flags & COSMOE_WINDOW_FLAG_NOT_CLOSABLE)
		&& window->display->decoration_manager != NULL;
}

static uint32_t
window_frame_buttons(struct window *window)
{
	uint32_t buttons = FRAME_BUTTON_ALL;
	if (window->cosmoe_flags & COSMOE_WINDOW_FLAG_NOT_CLOSABLE)
		buttons &= ~FRAME_BUTTON_CLOSE;

	if (window->cosmoe_flags & (COSMOE_WINDOW_FLAG_NOT_RESIZABLE
		| COSMOE_WINDOW_FLAG_NOT_ZOOMABLE)) {
		buttons &= ~FRAME_BUTTON_MAXIMIZE;
	}

	return buttons;
}

static void
window_frame_set_client_side_handlers(struct window_frame *frame)
{
	widget_set_redraw_handler(frame->widget, frame_redraw_handler);
	widget_set_resize_handler(frame->widget, frame_resize_handler);
	widget_set_enter_handler(frame->widget, frame_enter_handler);
	widget_set_leave_handler(frame->widget, frame_leave_handler);
	widget_set_motion_handler(frame->widget, frame_motion_handler);
	widget_set_button_handler(frame->widget, frame_button_handler);
	widget_set_touch_down_handler(frame->widget, frame_touch_down_handler);
	widget_set_touch_up_handler(frame->widget, frame_touch_up_handler);
	widget_set_tablet_tool_axis_handlers(frame->widget,
					     frame_tablet_tool_motion_handler,
					     NULL, NULL, NULL,
					     NULL, NULL, NULL);
	widget_set_tablet_tool_down_handler(frame->widget, frame_tablet_tool_down_handler);
	widget_set_tablet_tool_up_handler(frame->widget, frame_tablet_tool_up_handler);
}

static void
window_frame_set_pass_through_handlers(struct window_frame *frame)
{
	widget_set_redraw_handler(frame->widget, frame_redraw_handler);
	widget_set_resize_handler(frame->widget, frame_resize_handler);
	widget_set_enter_handler(frame->widget, NULL);
	widget_set_leave_handler(frame->widget, NULL);
	widget_set_motion_handler(frame->widget, NULL);
	widget_set_button_handler(frame->widget, NULL);
	widget_set_touch_down_handler(frame->widget, NULL);
	widget_set_touch_up_handler(frame->widget, NULL);
	widget_set_tablet_tool_axis_handlers(frame->widget,
					     NULL, NULL, NULL,
					     NULL, NULL, NULL, NULL);
	widget_set_tablet_tool_down_handler(frame->widget, NULL);
	widget_set_tablet_tool_up_handler(frame->widget, NULL);
}

static int
window_frame_enable_client_side_decorations(struct window *window)
{
	struct window_frame *frame = window->frame;
	const char *title = window->title;

	if (frame == NULL || frame->frame != NULL || window->custom)
		return 0;

	frame->frame = frame_create(window->display->theme, 0, 0,
	                            window_frame_buttons(window), title, NULL);
	if (!frame->frame)
		return -1;

	if (window->cosmoe_flags & COSMOE_WINDOW_FLAG_NOT_RESIZABLE)
		frame_set_flag(frame->frame, FRAME_FLAG_NO_RESIZE);
	if (window->maximized)
		frame_set_flag(frame->frame, FRAME_FLAG_MAXIMIZED);
	if (window->focused)
		frame_set_flag(frame->frame, FRAME_FLAG_ACTIVE);

	window_frame_set_client_side_handlers(frame);
	if (frame->child->allocation.width > 0 &&
	    frame->child->allocation.height > 0) {
		window_frame_set_child_size(frame->child,
					    frame->child->allocation.width,
					    frame->child->allocation.height);
	}
	widget_schedule_redraw(frame->widget);

	return 0;
}

static void
window_frame_disable_client_side_decorations(struct window *window)
{
	struct window_frame *frame = window->frame;

	if (frame == NULL || frame->frame == NULL)
		return;

	frame_destroy(frame->frame);
	frame->frame = NULL;
	window_frame_set_pass_through_handlers(frame);
	if (frame->child->allocation.width > 0 &&
	    frame->child->allocation.height > 0) {
		window_frame_set_child_size(frame->child,
					    frame->child->allocation.width,
					    frame->child->allocation.height);
	}
	widget_schedule_redraw(frame->widget);
}

struct widget *
window_frame_create(struct window *window, void *data)
{
	struct window_frame *frame;

	frame = xzalloc(sizeof *frame);

	/* For popup/tooltip windows, create a minimal frame without decorations */
	if (window->custom) {
		/* Just create a simple widget without frame decorations (like menus do) */
		frame->widget = window_add_widget(window, frame);  /* Pass frame as user_data, not data */
		frame->child = frame->widget;  /* For popups, widget and child are the same */
		frame->frame = NULL;  /* No frame structure needed for popups */
		
		/* Set only essential handlers */
		widget_set_redraw_handler(frame->widget, frame_redraw_handler);
		widget_set_resize_handler(frame->widget, frame_resize_handler);
		
		window->frame = frame;
		return frame->child;  /* Return child widget like regular windows do */
	}

	frame->widget = window_add_widget(window, frame);
	frame->child = widget_add_widget(frame->widget, data);

	window->frame = frame;
	window_frame_set_pass_through_handlers(frame);

	if (!window_prefers_system_decorations(window) &&
	    window_frame_enable_client_side_decorations(window) < 0) {
		/* Keep the undecorated frame: main_surface->widget uses it. */
		fprintf(stderr, "cosmoe: failed to create window decorations\n");
	}

	return frame->child;
}

struct widget *
window_frame_get_widget(struct window_frame *frame)
{
	return frame ? frame->widget : NULL;
}

/* Returns the child widget (content area) associated with the window's frame.
 * This is the same widget returned by window_frame_create().  Returns NULL if
 * the window has no frame (e.g. popup/offscreen windows). */
struct widget *
window_get_frame_child(struct window *window)
{
	if (!window || !window->frame)
		return NULL;
	return window->frame->child;
}

void
window_frame_set_child_size(struct widget *widget, int child_width,
			    int child_height)
{
	struct window_frame *frame = widget->window->frame;
	struct display *display = widget->window->display;
	struct theme *t = display->theme;
	int decoration_width, decoration_height;
	int width, height;
	int margin = widget->window->maximized ? 0 : t->margin;

	if (frame == NULL || frame->frame == NULL) {
		width = child_width;
		height = child_height;
	} else if (!widget->window->fullscreen) {
		decoration_width = (t->width + margin) * 2;
		decoration_height = t->width +
			t->titlebar_height + margin * 2;

		width = child_width + decoration_width;
		height = child_height + decoration_height;
	} else {
		width = child_width;
		height = child_height;
	}

	window_schedule_resize(widget->window, width, height);
}

static void
window_frame_destroy(struct window_frame *frame)
{
	/* AI: Popup windows don't have a frame structure */
	if (frame->frame)
		frame_destroy(frame->frame);

	/* AI: For popup windows, frame->widget == frame->child, so we should not destroy it
	 * here since frame->child must be destroyed by the application.
	 * For regular windows, frame->widget is separate from frame->child and should be destroyed. */
	if (frame->widget != frame->child)
		widget_destroy(frame->widget);
		
	free(frame);
}

static void
input_set_focus_widget(struct input *input, struct widget *focus,
		       float x, float y)
{
	struct widget *old, *widget;
	int cursor;

	if (focus == input->focus_widget)
		return;

	old = input->focus_widget;
	if (old) {
		widget = old;
		if (input->grab)
			widget = input->grab;
		if (widget->leave_handler)
			widget->leave_handler(old, input, widget->user_data);
		input->focus_widget = NULL;
	}

	if (focus) {
		widget = focus;
		if (input->grab)
			widget = input->grab;
		input->focus_widget = focus;
		if (widget->enter_handler)
			cursor = widget->enter_handler(focus, input, x, y,
						       widget->user_data);
		else
			cursor = widget->default_cursor;

		input_set_pointer_image(input, cursor);
	}
}

void
touch_grab(struct input  *input, int32_t touch_id)
{
	input->touch_grab = 1;
	input->touch_grab_id = touch_id;
}

void
touch_ungrab(struct input *input)
{
	struct touch_point *tp, *tmp;

	input->touch_grab = 0;

	wl_list_for_each_safe(tp, tmp,
			&input->touch_point_list, link) {
		if (tp->id != input->touch_grab_id)
			continue;
		wl_list_remove(&tp->link);
		free(tp);

		return;
	}
}

void
input_grab(struct input *input, struct widget *widget, uint32_t button)
{
	input->grab = widget;
	input->grab_button = button;

	input_set_focus_widget(input, widget, input->sx, input->sy);
}

void
input_ungrab(struct input *input)
{
	struct widget *widget;

	input->grab = NULL;
	if (input->pointer_focus) {
		widget = window_find_widget(input->pointer_focus,
					    input->sx, input->sy);
		input_set_focus_widget(input, widget, input->sx, input->sy);
	}
}

static void
drag_icon_destroy(void)
{
	if (drag_icon_surface != NULL) {
		wl_surface_destroy(drag_icon_surface);
		drag_icon_surface = NULL;
	}
	if (drag_icon_buffer != NULL) {
		wl_buffer_destroy(drag_icon_buffer);
		drag_icon_buffer = NULL;
	}
	if (drag_icon_pool != NULL) {
		shm_pool_destroy(drag_icon_pool);
		drag_icon_pool = NULL;
	}
	drag_icon_hotspot_x = 0;
	drag_icon_hotspot_y = 0;
}

/* Uploads premultiplied ARGB32 pixels into a surface the compositor can use as
 * the drag icon. The icon must be attached and committed before start_drag. */
static bool
drag_icon_create(struct display *display, const void *pixels,
	int32_t width, int32_t height, int32_t hotspot_x, int32_t hotspot_y)
{
	struct shm_pool *pool;
	struct wl_buffer *buffer;
	void *data;
	int offset;
	int32_t stride = width * 4;
	size_t size = (size_t)stride * height;

	drag_icon_destroy();

	if (display == NULL || display->compositor == NULL
		|| display->shm == NULL || pixels == NULL
		|| width <= 0 || height <= 0) {
		return false;
	}

	pool = shm_pool_create(display, size);
	if (pool == NULL)
		return false;

	data = shm_pool_allocate(pool, size, &offset);
	if (data == NULL) {
		shm_pool_destroy(pool);
		return false;
	}
	memcpy(data, pixels, size);

	buffer = wl_shm_pool_create_buffer(pool->pool, offset, width, height,
		stride, WL_SHM_FORMAT_ARGB8888);
	if (buffer == NULL) {
		shm_pool_destroy(pool);
		return false;
	}

	drag_icon_surface = wl_compositor_create_surface(display->compositor);
	if (drag_icon_surface == NULL) {
		wl_buffer_destroy(buffer);
		shm_pool_destroy(pool);
		return false;
	}

	drag_icon_buffer = buffer;
	drag_icon_pool = pool;

	/* The compositor puts the surface's top-left at the pointer; the image
	 * has to move up and left by the hotspot so the grabbed part of it is
	 * under the pointer. wl_surface.offset asks for that, but a compositor
	 * only applies it to a commit made while the surface has the icon role,
	 * and this commit has to come before start_drag: the hotspot is kept and
	 * sent again by drag_icon_apply_hotspot(). Where offset is missing the
	 * same shift goes on the attach, as the cursor images do. */
	drag_icon_hotspot_x = hotspot_x;
	drag_icon_hotspot_y = hotspot_y;

	int32_t attach_x = 0;
	int32_t attach_y = 0;
#ifdef WL_SURFACE_OFFSET_SINCE_VERSION
	if (wl_proxy_get_version((struct wl_proxy *)drag_icon_surface)
			< WL_SURFACE_OFFSET_SINCE_VERSION) {
		attach_x = -hotspot_x;
		attach_y = -hotspot_y;
	}
#else
	attach_x = -hotspot_x;
	attach_y = -hotspot_y;
#endif

	wl_surface_attach(drag_icon_surface, buffer, attach_x, attach_y);
	wl_surface_damage(drag_icon_surface, 0, 0, width, height);
	wl_surface_commit(drag_icon_surface);

	return true;
}

/* Moves the drag icon up and left by its hotspot. The compositor applies a
 * wl_surface.offset as the icon's position relative to the pointer, and only
 * to commits made once the surface has been given the drag icon role, which
 * drag_icon_create() cannot do because its commit has to precede start_drag.
 * So the offset goes out with a commit of its own, right after it. */
static void
drag_icon_apply_hotspot(struct display *display)
{
#ifdef WL_SURFACE_OFFSET_SINCE_VERSION
	if (display == NULL || drag_icon_surface == NULL
			|| (drag_icon_hotspot_x == 0 && drag_icon_hotspot_y == 0)) {
		return;
	}

	if (wl_proxy_get_version((struct wl_proxy *)drag_icon_surface)
			< WL_SURFACE_OFFSET_SINCE_VERSION) {
		return;
	}

	wl_surface_offset(drag_icon_surface, -drag_icon_hotspot_x,
		-drag_icon_hotspot_y);
	wl_surface_commit(drag_icon_surface);
	wl_display_flush(display->display);
#else
	(void)display;
#endif
}

void
window_start_drag(struct window *window, const void *pixels,
	int32_t width, int32_t height, int32_t hotspot_x, int32_t hotspot_y)
{
	struct input *input;

	if (window == NULL || window->display == NULL
		|| window->main_surface == NULL
		|| window->main_surface->surface == NULL) {
		return;
	}

	if (hotspot_x < 0)
		hotspot_x = 0;
	if (hotspot_y < 0)
		hotspot_y = 0;

	wl_list_for_each(input, &window->display->input_list, link) {
		if (input->drag_origin != window || input->drag_serial == 0
			|| input->data_device == NULL) {
			continue;
		}

		if (drag_source != NULL) {
			wl_data_source_destroy(drag_source);
			drag_source = NULL;
		}
		drag_source_window = NULL;
		drag_icon_destroy();

		drag_source = wl_data_device_manager_create_data_source(
			window->display->data_device_manager);
		if (drag_source == NULL)
			return;

		drag_icon_create(window->display, pixels, width, height,
			hotspot_x, hotspot_y);

		wl_data_source_add_listener(drag_source, &drag_source_listener, NULL);
		wl_data_source_offer(drag_source, "application/x-cosmoe-bmessage");
		if (wl_data_source_get_version(drag_source)
			>= WL_DATA_SOURCE_SET_ACTIONS_SINCE_VERSION) {
			wl_data_source_set_actions(drag_source,
				WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY
				| WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
		}
		wl_data_device_start_drag(input->data_device, drag_source,
			window->main_surface->surface, drag_icon_surface,
			input->drag_serial);
		drag_icon_apply_hotspot(window->display);
		drag_source_window = window;

		/* The native data-device drag replaces our local implicit grab. */
		if (input->grab != NULL)
			input_ungrab(input);
		input->drag_serial = 0;
		return;
	}
}

static void
cursor_delay_timer_reset(struct input *input, uint32_t duration)
{
	if (!duration)
		input->cursor_timer_running = false;
	else
		input->cursor_timer_running = true;

	toytimer_arm_once_usec(&input->cursor_timer, duration * 1000);
}

static void cancel_pointer_image_update(struct input *input)
{
	if (input->cursor_timer_running)
		cursor_delay_timer_reset(input, 0);
}

static void
input_remove_pointer_focus(struct input *input)
{
	struct window *window = input->pointer_focus;

	if (!window)
		return;

	input_set_focus_widget(input, NULL, 0, 0);

	input->pointer_focus = NULL;
	input->current_cursor = CURSOR_UNSET;
	cancel_pointer_image_update(input);
}

static void
pointer_handle_enter(void *data, struct wl_pointer *pointer,
		     uint32_t serial, struct wl_surface *surface,
		     wl_fixed_t sx_w, wl_fixed_t sy_w)
{
	struct input *input = data;
	struct window *window;
	struct widget *widget;
	float sx = wl_fixed_to_double(sx_w);
	float sy = wl_fixed_to_double(sy_w);

	if (!surface) {
		/* enter event for a window we've just destroyed */
		return;
	}

	window = wl_surface_get_user_data(surface);
	if (surface != window->main_surface->surface) {
		DBG("Ignoring input event from subsurface %p\n", surface);
		return;
	}

	input->display->serial = serial;
	input->pointer_enter_serial = serial;
	input->pointer_focus = window;
	input->menu_dismiss_window = NULL;
	/* Create the cursor surface before the modal-parent early return below. */
	if (!input->pointer_surface)
		input->pointer_surface = wl_compositor_create_surface(input->display->compositor);
	input->pointer_surface_has_role = false;

	if (window_has_visible_modal_child(window)) {
		input_set_focus_widget(input, NULL, sx, sy);
		input_set_pointer_image(input, CURSOR_LEFT_PTR);
		return;
	}

	/* Some compositors advertise wl_seat before wl_compositor. This
	 * makes it potentially impossible to create the pointer surface
	 * when we bind the seat, so we need to create our pointer surface
	 * now instead.
	 */
	input->sx = sx;
	input->sy = sy;

	widget = window_find_widget(window, sx, sy);
	input_set_focus_widget(input, widget, sx, sy);
}

/* HOKKU_TOUCH_DEBUG=1 prints touch events and the pointer emulation's
 * decisions on stderr, for checking touch screens. */
static bool
touch_debug(void)
{
	static int enabled = -1;
	if (enabled < 0) {
		const char *value = getenv("HOKKU_TOUCH_DEBUG");
		enabled = value != NULL && value[0] != '\0'
			&& strcmp(value, "0") != 0;
	}
	return enabled;
}

#define TOUCH_DEBUG(...) \
	do { if (touch_debug()) fprintf(stderr, "touch: " __VA_ARGS__); } while (0)

static void
pointer_handle_leave(void *data, struct wl_pointer *pointer,
		     uint32_t serial, struct wl_surface *surface)
{
	struct input *input = data;
	struct widget *widget = input->focus_widget;

	input->display->serial = serial;
	TOUCH_DEBUG("pointer leave (grab %p)\n", (void *)input->grab);

	/* The view that was under the pointer gets no more motion, so it would
	 * never hear that the pointer has gone (on Haiku it gets B_EXITED_VIEW,
	 * which closes its tooltip): report a motion outside the window. And no
	 * idle event (which opens tooltips) for a pointer that has left. */
	if (input->idle_timer_running) {
		toytimer_disarm(&input->idle_timer);
		input->idle_timer_running = false;
	}
	if (widget && !input->grab && widget->motion_handler)
		widget->motion_handler(widget, input, 0, -1, -1, widget->user_data);

	input_remove_pointer_focus(input);
}

static void
pointer_handle_motion(void *data, struct wl_pointer *pointer,
		      uint32_t time, wl_fixed_t sx_w, wl_fixed_t sy_w)
{
	struct input *input = data;
	struct window *window = input->pointer_focus;
	struct widget *widget;
	int cursor;
	float sx = wl_fixed_to_double(sx_w);
	float sy = wl_fixed_to_double(sy_w);

	if (!window || window_has_visible_modal_child(window))
		return;

	input->sx = sx;
	input->sy = sy;

	/* Reset idle timer on mouse movement */
	if (input->idle_timer_running) {
		toytimer_disarm(&input->idle_timer);
	}
	input->idle_timer_running = true;
	toytimer_arm_once_usec(&input->idle_timer, 750000); /* 750ms default delay */

	/* when making the window smaller - e.g. after an unmaximise we might
	 * still have a pending motion event that the compositor has picked
	 * based on the old surface dimensions. However, if we have an active
	 * grab, we expect to see input from outside the window anyway.
	 */
	if (!input->grab && (sx < window->main_surface->allocation.x ||
	    sy < window->main_surface->allocation.y ||
	    sx > window->main_surface->allocation.width ||
	    sy > window->main_surface->allocation.height))
		return;

	if (!(input->grab && input->grab_button)) {
		widget = window_find_widget(window, sx, sy);
		input_set_focus_widget(input, widget, sx, sy);
	}

	if (input->grab)
		widget = input->grab;
	else
		widget = input->focus_widget;
	if (widget) {
		if (widget->motion_handler)
			cursor = widget->motion_handler(input->focus_widget,
							input, time, sx, sy,
							widget->user_data);
		else
			cursor = widget->default_cursor;
	} else
		cursor = CURSOR_LEFT_PTR;

	input_set_pointer_image(input, cursor);
}

static void
dispatch_axis_event(struct widget *widget, struct input *input,
	uint32_t time, uint32_t axis, wl_fixed_t value)
{
	if (input != NULL && input->pointer_focus
		&& window_has_visible_modal_child(input->pointer_focus))
		return;

	if (widget && widget->axis_handler) {
		(*widget->axis_handler)(widget,
			input, time,
			axis, value,
			widget->user_data);
	}
}

static int
pointer_axis_index(uint32_t axis)
{
	switch (axis) {
		case WL_POINTER_AXIS_VERTICAL_SCROLL:
			return 0;
		case WL_POINTER_AXIS_HORIZONTAL_SCROLL:
			return 1;
		default:
			return -1;
	}
}

static void
flush_pending_pointer_axis(struct input *input)
{
	struct widget *widget;
	uint8_t pendingMask;
	bool useDiscrete;
	int axisIndex;

	if (input == NULL || input->pending_axis_mask == 0)
		return;

	widget = input->focus_widget;
	if (input->grab)
		widget = input->grab;

	pendingMask = input->pending_axis_mask;
	useDiscrete = input->pending_axis_source_valid
		&& (input->pending_axis_source == WL_POINTER_AXIS_SOURCE_WHEEL
			|| input->pending_axis_source == WL_POINTER_AXIS_SOURCE_WHEEL_TILT);

	for (axisIndex = 0; axisIndex < 2; axisIndex++) {
		const uint8_t axisBit = 1 << axisIndex;
		uint32_t axis;
		wl_fixed_t value;

		if ((pendingMask & axisBit) == 0)
			continue;

		axis = axisIndex == 0 ? WL_POINTER_AXIS_VERTICAL_SCROLL
			: WL_POINTER_AXIS_HORIZONTAL_SCROLL;
		value = input->pending_axis_value[axisIndex];

		if (useDiscrete
			&& (input->pending_axis_discrete_mask & axisBit) != 0) {
			value = wl_fixed_from_int(input->pending_axis_discrete[axisIndex]);
		}

		dispatch_axis_event(widget, input, input->pending_axis_time, axis,
			value);
	}

	input->pending_axis_mask = 0;
	input->pending_axis_discrete_mask = 0;
	input->pending_axis_source_valid = false;
	input->pending_axis_time = 0;
}

static void
pointer_handle_button(void *data, struct wl_pointer *pointer, uint32_t serial,
		      uint32_t time, uint32_t button, uint32_t state_w)
{
	struct input *input = data;
	struct widget *widget;
	enum wl_pointer_button_state state = state_w;

	input->display->serial = serial;
	if (input->pointer_focus
		&& window_has_visible_modal_child(input->pointer_focus))
		return;

	if (input->focus_widget && input->grab == NULL &&
	    state == WL_POINTER_BUTTON_STATE_PRESSED)
		input_grab(input, input->focus_widget, button);
	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		input->drag_serial = serial;
		input->drag_origin = input->pointer_focus;
	}

	widget = input->grab;
	if (widget && widget->button_handler)
		(*widget->button_handler)(widget,
					  input, time,
					  button, state,
					  input->grab->user_data);

	if (input->grab && input->grab_button == button &&
	    state == WL_POINTER_BUTTON_STATE_RELEASED)
		input_ungrab(input);
}

static void
pointer_handle_axis(void *data, struct wl_pointer *pointer,
		    uint32_t time, uint32_t axis, wl_fixed_t value)
{
	struct input *input = data;
	const int axisIndex = pointer_axis_index(axis);

	if (axisIndex < 0) {
		flush_pending_pointer_axis(input);
		return;
	}

	input->pending_axis_time = time;
	input->pending_axis_value[axisIndex] = value;
	input->pending_axis_mask |= 1 << axisIndex;
}

static void
pointer_handle_frame(void *data, struct wl_pointer *pointer)
{
	struct input *input = data;
	struct widget *widget;

	widget = input->focus_widget;
	if (input->grab)
		widget = input->grab;
	flush_pending_pointer_axis(input);
	if (widget && widget->pointer_frame_handler)
		(*widget->pointer_frame_handler)(widget,
						 input,
						 widget->user_data);
}

static void
pointer_handle_axis_source(void *data, struct wl_pointer *pointer,
			   uint32_t source)
{
	struct input *input = data;
	struct widget *widget;

	widget = input->focus_widget;
	if (input->grab)
		widget = input->grab;
	input->pending_axis_source = source;
	input->pending_axis_source_valid = true;
	if (widget && widget->axis_source_handler)
		(*widget->axis_source_handler)(widget,
					       input,
					       source,
					       widget->user_data);
}

static void
pointer_handle_axis_stop(void *data, struct wl_pointer *pointer,
			 uint32_t time, uint32_t axis)
{
	struct input *input = data;
	struct widget *widget;

	widget = input->focus_widget;
	if (input->grab)
		widget = input->grab;
	flush_pending_pointer_axis(input);
	if (widget && widget->axis_stop_handler)
		(*widget->axis_stop_handler)(widget,
					     input, time,
					     axis,
					     widget->user_data);
}

static void
pointer_handle_axis_discrete(void *data, struct wl_pointer *pointer,
			     uint32_t axis, int32_t discrete)
{
	struct input *input = data;
	struct widget *widget;
	const int axisIndex = pointer_axis_index(axis);

	if (axisIndex >= 0) {
		input->pending_axis_discrete[axisIndex] = discrete;
		input->pending_axis_discrete_mask |= 1 << axisIndex;
	}

	widget = input->focus_widget;
	if (input->grab)
		widget = input->grab;
	if (widget && widget->axis_discrete_handler)
		(*widget->axis_discrete_handler)(widget,
						 input,
						 axis,
						 discrete,
						 widget->user_data);
}

static const struct wl_pointer_listener pointer_listener = {
	pointer_handle_enter,
	pointer_handle_leave,
	pointer_handle_motion,
	pointer_handle_button,
	pointer_handle_axis,
	pointer_handle_frame,
	pointer_handle_axis_source,
	pointer_handle_axis_stop,
	pointer_handle_axis_discrete,
};

static void
input_remove_keyboard_focus(struct input *input)
{
	struct window *window = input->keyboard_focus;

	toytimer_disarm(&input->repeat_timer);

	if (!window)
		return;

	if (window->keyboard_focus_handler)
		(*window->keyboard_focus_handler)(window, NULL,
						  window->user_data);

	input->keyboard_focus = NULL;
}

static void
keyboard_repeat_func(struct toytimer *tt)
{
	struct input *input = container_of(tt, struct input, repeat_timer);
	struct window *window = input->keyboard_focus;

	if (window && !window_has_visible_modal_child(window)
		&& window->key_handler) {
		(*window->key_handler)(window, input, input->repeat_time,
				       input->repeat_key, input->repeat_sym,
				       WL_KEYBOARD_KEY_STATE_PRESSED,
				       window->user_data);
	}
}

static void
keyboard_handle_keymap(void *data, struct wl_keyboard *keyboard,
		       uint32_t format, int fd, uint32_t size)
{
	struct input *input = data;
	struct xkb_keymap *keymap;
	struct xkb_state *state;
#ifdef HAVE_XKBCOMMON_COMPOSE
	struct xkb_compose_table *compose_table;
	struct xkb_compose_state *compose_state;
#endif
	char *locale;
	char *map_str;

	if (!data) {
		close(fd);
		return;
	}

	if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		close(fd);
		return;
	}

	map_str = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (map_str == MAP_FAILED) {
		close(fd);
		return;
	}

	/* Set up XKB keymap */
	keymap = xkb_keymap_new_from_string(input->display->xkb_context,
					    map_str,
					    XKB_KEYMAP_FORMAT_TEXT_V1,
					    0);
	munmap(map_str, size);
	close(fd);

	if (!keymap) {
		fprintf(stderr, "failed to compile keymap\n");
		return;
	}

	/* Set up XKB state */
	state = xkb_state_new(keymap);
	if (!state) {
		fprintf(stderr, "failed to create XKB state\n");
		xkb_keymap_unref(keymap);
		return;
	}

	/* Look up the preferred locale, falling back to "C" as default */
	if (!(locale = getenv("LC_ALL")))
		if (!(locale = getenv("LC_CTYPE")))
			if (!(locale = getenv("LANG")))
				locale = "C";

	/* Set up XKB compose table */
#ifdef HAVE_XKBCOMMON_COMPOSE
	compose_table =
		xkb_compose_table_new_from_locale(input->display->xkb_context,
						  locale,
						  XKB_COMPOSE_COMPILE_NO_FLAGS);
	if (compose_table) {
		/* Set up XKB compose state */
		compose_state = xkb_compose_state_new(compose_table,
					      XKB_COMPOSE_STATE_NO_FLAGS);
		if (compose_state) {
			xkb_compose_state_unref(input->xkb.compose_state);
			xkb_compose_table_unref(input->xkb.compose_table);
			input->xkb.compose_state = compose_state;
			input->xkb.compose_table = compose_table;
		} else {
			fprintf(stderr, "could not create XKB compose state.  "
				"Disabiling compose.\n");
			xkb_compose_table_unref(compose_table);
			compose_table = NULL;
		}
	} else {
		fprintf(stderr, "could not create XKB compose table for locale '%s'.  "
			"Disabiling compose\n", locale);
	}
#endif

	xkb_keymap_unref(input->xkb.keymap);
	xkb_state_unref(input->xkb.state);
	input->xkb.keymap = keymap;
	input->xkb.state = state;

	input->xkb.control_mask =
		1 << xkb_keymap_mod_get_index(input->xkb.keymap, "Control");
	input->xkb.alt_mask =
		1 << xkb_keymap_mod_get_index(input->xkb.keymap, "Mod1");
	input->xkb.shift_mask =
		1 << xkb_keymap_mod_get_index(input->xkb.keymap, "Shift");
}

static void
keyboard_handle_enter(void *data, struct wl_keyboard *keyboard,
		      uint32_t serial, struct wl_surface *surface,
		      struct wl_array *keys)
{
	struct input *input = data;
	struct window *window;

	if (!surface) {
		/* enter event for a window we've just destroyed */
		return;
	}

	input->display->serial = serial;
	input->keyboard_focus = wl_surface_get_user_data(surface);
	input->menu_dismiss_window = NULL;

	window = input->keyboard_focus;
	if (!window_has_visible_modal_child(window)
		&& window->keyboard_focus_handler)
		(*window->keyboard_focus_handler)(window,
						  input, window->user_data);
}

static void
keyboard_handle_leave(void *data, struct wl_keyboard *keyboard,
		      uint32_t serial, struct wl_surface *surface)
{
	struct input *input = data;
	struct window *window = input->keyboard_focus;

	input->display->serial = serial;
	input_remove_keyboard_focus(input);

	/* Remember the loss. display_run closes menus only if nothing of ours
	 * is focused once this event batch is finished. Hovering a server-side
	 * titlebar leaves the pointer but keeps the keyboard, so it does not
	 * get here. Starting the drag clears the keyboard as well. */
	if (window != NULL && window->move_start_handler != NULL)
		input->menu_dismiss_window = window;
}

/* Translate symbols appropriately if a compose sequence is being entered */
static xkb_keysym_t
process_key_press(xkb_keysym_t sym, struct input *input)
{
#ifdef HAVE_XKBCOMMON_COMPOSE
	if (!input->xkb.compose_state)
		return sym;
	if (sym == XKB_KEY_NoSymbol)
		return sym;
	if (xkb_compose_state_feed(input->xkb.compose_state,
				   sym) != XKB_COMPOSE_FEED_ACCEPTED)
		return sym;

	switch (xkb_compose_state_get_status(input->xkb.compose_state)) {
	case XKB_COMPOSE_COMPOSING:
		return XKB_KEY_NoSymbol;
	case XKB_COMPOSE_COMPOSED:
		return xkb_compose_state_get_one_sym(input->xkb.compose_state);
	case XKB_COMPOSE_CANCELLED:
		return XKB_KEY_NoSymbol;
	case XKB_COMPOSE_NOTHING:
		return sym;
	default:
		return sym;
	}
#else
	return sym;
#endif
}

static void
keyboard_handle_key(void *data, struct wl_keyboard *keyboard,
		    uint32_t serial, uint32_t time, uint32_t key,
		    uint32_t state_w)
{
	struct input *input = data;
	struct window *window = input->keyboard_focus;
	uint32_t code, num_syms;
	enum wl_keyboard_key_state state = state_w;
	const xkb_keysym_t *syms;
	xkb_keysym_t sym = 0;
	struct itimerspec its;

	input->display->serial = serial;
	code = key + 8;
	if (!window || window_has_visible_modal_child(window)
		|| !input->xkb.state)
		return;

	/* We only use input grabs for pointer events for now, so just
	 * ignore key presses if a grab is active.  We expand the key
	 * event delivery mechanism to route events to widgets to
	 * properly handle key grabs.  In the meantime, this prevents
	 * key event delivery while a grab is active. */
	if (input->grab && input->grab_button == 0)
		return;

	num_syms = xkb_state_key_get_syms(input->xkb.state, code, &syms);

	/* Prefer a single keysym if available */
	xkb_keysym_t keysym = XKB_KEY_NoSymbol;
	if (num_syms == 1)
		keysym = syms[0];

	uint32_t keySymbol = 0;
	switch (keysym) {
		case XKB_KEY_Control_L:
		case XKB_KEY_Control_R:
		case XKB_KEY_Alt_L:
		case XKB_KEY_Alt_R:
		case XKB_KEY_Meta_L:
		case XKB_KEY_Meta_R:
			keySymbol = (uint32_t)keysym;
			break;
		default:
			break;
	}


	if (sym == XKB_KEY_F5 && input->modifiers == MOD_ALT_MASK) {
		if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
			window_set_maximized(window, !window->maximized);
	} else if (sym == XKB_KEY_F11 &&
		   window->fullscreen_handler &&
		   state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		window->fullscreen_handler(window, window->user_data);
	} else if (sym == XKB_KEY_F4 &&
		   input->modifiers == MOD_ALT_MASK &&
		   state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		window_close(window);
	} else if (window->key_handler) {
		if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
			keysym = process_key_press(keysym, input);

		/* Convert the key to UTF-8 (prefer the state->utf8 like X11 path) */
		char buf[32];
		int count = xkb_state_key_get_utf8(input->xkb.state, code, buf, sizeof(buf));
		uint32_t unicode = 0;
		if (count > 0) {
			/* simple ASCII conversion for now (first byte) */
			unicode = (uint32_t)(unsigned char)buf[0];
		} else if (keysym != XKB_KEY_NoSymbol) {
			unicode = xkb_keysym_to_utf32(keysym);
		}

		/* Normalize carriage return to line feed for B_ENTER */
		if (unicode == 13)
			unicode = 10;

		if ((input->modifiers & MOD_CONTROL_MASK) != 0) {
			if (keysym >= XKB_KEY_a && keysym <= XKB_KEY_z)
				unicode = (keysym - XKB_KEY_a) + 1;
			else if (keysym >= XKB_KEY_A && keysym <= XKB_KEY_Z)
				unicode = (keysym - XKB_KEY_A) + 1;
		}

		if (keySymbol != 0)
			unicode = keySymbol;

		(*window->key_handler)(window, input, time, key,
					   unicode, state, window->user_data);
	}

	if (state == WL_KEYBOARD_KEY_STATE_RELEASED &&
	    key == input->repeat_key) {
		toytimer_disarm(&input->repeat_timer);
	} else if (state == WL_KEYBOARD_KEY_STATE_PRESSED &&
		   xkb_keymap_key_repeats(input->xkb.keymap, code)) {
		input->repeat_sym = sym;
		input->repeat_key = key;
		input->repeat_time = time;
		its.it_interval.tv_sec = input->repeat_rate_sec;
		its.it_interval.tv_nsec = input->repeat_rate_nsec;
		its.it_value.tv_sec = input->repeat_delay_sec;
		its.it_value.tv_nsec = input->repeat_delay_nsec;
		toytimer_arm(&input->repeat_timer, &its);
	}
}

static void
keyboard_handle_modifiers(void *data, struct wl_keyboard *keyboard,
			  uint32_t serial, uint32_t mods_depressed,
			  uint32_t mods_latched, uint32_t mods_locked,
			  uint32_t group)
{
	struct input *input = data;
	xkb_mod_mask_t mask;

	/* If we're not using a keymap, then we don't handle PC-style modifiers */
	if (!input->xkb.keymap)
		return;

	xkb_state_update_mask(input->xkb.state, mods_depressed, mods_latched,
			      mods_locked, 0, 0, group);
	mask = xkb_state_serialize_mods(input->xkb.state,
					XKB_STATE_MODS_DEPRESSED |
					XKB_STATE_MODS_LATCHED);
	input->modifiers = 0;
	if (mask & input->xkb.control_mask)
		input->modifiers |= MOD_CONTROL_MASK;
	if (mask & input->xkb.alt_mask)
		input->modifiers |= MOD_ALT_MASK;
	if (mask & input->xkb.shift_mask)
		input->modifiers |= MOD_SHIFT_MASK;
}

static void
set_repeat_info(struct input *input, int32_t rate, int32_t delay)
{
	input->repeat_rate_sec = input->repeat_rate_nsec = 0;
	input->repeat_delay_sec = input->repeat_delay_nsec = 0;

	/* a rate of zero disables any repeating, regardless of the delay's
	 * value */
	if (rate == 0)
		return;

	if (rate == 1)
		input->repeat_rate_sec = 1;
	else
		input->repeat_rate_nsec = 1000000000 / rate;

	input->repeat_delay_sec = delay / 1000;
	delay -= (input->repeat_delay_sec * 1000);
	input->repeat_delay_nsec = delay * 1000 * 1000;
}

static void
keyboard_handle_repeat_info(void *data, struct wl_keyboard *keyboard,
			    int32_t rate, int32_t delay)
{
	struct input *input = data;

	set_repeat_info(input, rate, delay);
}

static const struct wl_keyboard_listener keyboard_listener = {
	keyboard_handle_keymap,
	keyboard_handle_enter,
	keyboard_handle_leave,
	keyboard_handle_key,
	keyboard_handle_modifiers,
	keyboard_handle_repeat_info

};

/* Cosmoe's windows take only pointer events, as Haiku apps do: there a
 * touch screen is a tablet, which moves the mouse. So a finger on a widget
 * without touch handlers of its own (the frame has some) moves the pointer
 * and acts as a mouse button. Which one isn't known when it comes down:
 *  - lifted soon: a left click there;
 *  - moved more than TOUCH_SLOP: the left button, pressed where it came
 *    down, held while it drags;
 *  - held still for TOUCH_HOLD_USEC: a right click there (a context
 *    menu). The rest of the touch only moves the pointer, so a menu that
 *    opened under the finger isn't chosen from by lifting it; tap an item.
 * Only the first finger down does this; others are ignored until it lifts. */
#define TOUCH_SLOP 10.0f
#define TOUCH_HOLD_USEC 600000
/* touch_pressed_button once the hold's right click is done */
#define TOUCH_HOLD_CLICKED UINT32_MAX
/* The widget the emulated button acts on: the grab, else the widget
 * the finger came down on; NULL once that is gone. */
static struct widget *
touch_emulated_target(struct input *input)
{
	return input->grab ? input->grab : input->touch_emulated_widget;
}

/* Presses button where the finger came down. */
static void
touch_emulate_press(struct input *input, uint32_t button, uint32_t time)
{
	struct widget *target;

	TOUCH_DEBUG("emulate press %s at %.1f,%.1f\n",
		    button == BTN_RIGHT ? "right" : "left",
		    input->touch_start_x, input->touch_start_y);
	toytimer_disarm(&input->touch_hold_timer);
	input->touch_pressed_button = button;
	input->sx = input->touch_start_x;
	input->sy = input->touch_start_y;

	if (input->grab == NULL && input->touch_emulated_widget != NULL)
		input_grab(input, input->touch_emulated_widget, button);
	target = touch_emulated_target(input);
	if (target && target->button_handler)
		target->button_handler(target, input, time, button,
				       WL_POINTER_BUTTON_STATE_PRESSED,
				       target->user_data);
}

static void
touch_hold_timer_func(struct toytimer *tt)
{
	struct input *input = container_of(tt, struct input, touch_hold_timer);
	uint32_t time = input->touch_start_time + TOUCH_HOLD_USEC / 1000;
	struct widget *target;

	if (!input->touch_emulating || input->touch_pressed_button != 0)
		return;

	touch_emulate_press(input, BTN_RIGHT, time);
	target = touch_emulated_target(input);
	TOUCH_DEBUG("emulate release right (hold)\n");
	if (target && target->button_handler)
		target->button_handler(target, input, time, BTN_RIGHT,
				       WL_POINTER_BUTTON_STATE_RELEASED,
				       target->user_data);
	if (input->grab && input->grab_button == BTN_RIGHT)
		input_ungrab(input);
	input->touch_pressed_button = TOUCH_HOLD_CLICKED;
}

static void
touch_emulate_down(struct input *input, struct widget *widget,
		   uint32_t time, int32_t id, float sx, float sy)
{
	TOUCH_DEBUG("emulate down id %d at %.1f,%.1f widget %p grab %p\n", id,
		    sx, sy, (void *)widget, (void *)input->grab);
	input->touch_emulating = true;
	input->touch_emulated_id = id;
	input->touch_emulated_widget = widget;
	input->touch_emulated_x = sx;
	input->touch_emulated_y = sy;
	input->touch_start_x = sx;
	input->touch_start_y = sy;
	input->touch_start_time = time;
	input->touch_pressed_button = 0;
	input->sx = sx;
	input->sy = sy;

	if (!input->grab)
		input_set_focus_widget(input, widget, sx, sy);
	if (widget->motion_handler)
		widget->motion_handler(widget, input, time, sx, sy,
				       widget->user_data);

	toytimer_arm_once_usec(&input->touch_hold_timer, TOUCH_HOLD_USEC);
}

static void
window_get_geometry(struct window *window, struct rectangle *geometry);

/* A window's origin in the surface coordinates of the root its popups hang
 * from (a toplevel or a panel), from where the compositor placed each popup
 * on the way; false while one of them isn't placed yet. */
static bool
popup_chain_offset(struct window *window, struct window **root,
		   int *x, int *y)
{
	*x = 0;
	*y = 0;
	while (window->popup_parent != NULL) {
		struct rectangle parent_geometry, geometry;

		if (!window->popup_placed)
			return false;
		/* placed relative to the parent's window geometry; both may sit
		 * inside their surfaces (frames, shadows) */
		window_get_geometry(window->popup_parent, &parent_geometry);
		window_get_geometry(window, &geometry);
		*x += window->popup_x + parent_geometry.x - geometry.x;
		*y += window->popup_y + parent_geometry.y - geometry.y;
		window = window->popup_parent;
	}
	*root = window;
	return true;
}

static bool
surface_contains(struct window *window, float x, float y)
{
	struct rectangle *allocation;

	if (window->main_surface == NULL)
		return false;
	allocation = &window->main_surface->allocation;
	return x >= 0 && y >= 0 && x < allocation->width
		&& y < allocation->height;
}

/* While a finger is down the compositor reports it relative to the surface
 * it came down on. Dragged onto one of our popups (a submenu), it must
 * reach that popup as a pointer would, in that popup's coordinates: the
 * Interface Kit's idea of where popups are can't be trusted, since the
 * compositor may have flipped or slid them. Returns the deepest popup, or
 * the root, under the finger, else window itself; *lx, *ly in it. */
static struct window *
touch_window_under(struct window *window, float sx, float sy,
		   float *lx, float *ly)
{
	struct window *root, *candidate, *best = NULL;
	int ox, oy, best_depth = -1;
	float ax, ay;

	*lx = sx;
	*ly = sy;
	if (!popup_chain_offset(window, &root, &ox, &oy))
		return window;
	ax = sx + ox;
	ay = sy + oy;

	wl_list_for_each(candidate, &window->display->window_list, link) {
		struct window *candidate_root, *walk;
		int cx, cy, depth = 0;

		if (candidate->xdg_popup == NULL
		    || !popup_chain_offset(candidate, &candidate_root, &cx, &cy)
		    || candidate_root != root
		    || !surface_contains(candidate, ax - cx, ay - cy))
			continue;
		for (walk = candidate; walk->popup_parent; walk = walk->popup_parent)
			depth++;
		if (depth > best_depth) {
			best = candidate;
			best_depth = depth;
			*lx = ax - cx;
			*ly = ay - cy;
		}
	}
	if (best == NULL && surface_contains(root, ax, ay)) {
		best = root;
		*lx = ax;
		*ly = ay;
	}
	return best != NULL ? best : window;
}

static void
touch_emulate_motion(struct input *input, uint32_t time, float sx, float sy)
{
	struct widget *target;
	struct window *under = NULL;
	float lx = sx, ly = sy;

	input->touch_emulated_x = sx;
	input->touch_emulated_y = sy;
	if (input->touch_pressed_button == 0) {
		float dx = sx - input->touch_start_x;
		float dy = sy - input->touch_start_y;
		if (dx * dx + dy * dy < TOUCH_SLOP * TOUCH_SLOP)
			return;
		/* a drag: the left button, from where the finger came down */
		touch_emulate_press(input, BTN_LEFT, time);
	}

	target = touch_emulated_target(input);
	if (target != NULL && input->touch_focus != NULL)
		under = touch_window_under(input->touch_focus, sx, sy, &lx, &ly);
	TOUCH_DEBUG("emulate motion at %.1f,%.1f target %p, in %p at %.1f,%.1f\n",
		    sx, sy, (void *)target, (void *)under, lx, ly);
	if (target == NULL)
		return;

	input->sx = lx;
	input->sy = ly;
	if (under != NULL && under != target->window) {
		struct widget *widget = window_find_widget(under, lx, ly);
		if (widget && widget->motion_handler)
			widget->motion_handler(widget, input, time, lx, ly,
					       widget->user_data);
		return;
	}
	if (target->motion_handler)
		target->motion_handler(target, input, time, lx, ly,
				       target->user_data);
}

static void
touch_emulate_up(struct input *input, uint32_t time, bool cancel)
{
	struct widget *target;
	struct window *under = NULL;
	uint32_t button;
	float lx, ly;

	toytimer_disarm(&input->touch_hold_timer);
	if (input->touch_pressed_button == TOUCH_HOLD_CLICKED) {
		/* clicked already: lifting the finger is nothing */
		TOUCH_DEBUG("emulate up after hold\n");
		input->touch_pressed_button = 0;
		input->touch_emulating = false;
		input->touch_emulated_widget = NULL;
		return;
	}
	if (input->touch_pressed_button == 0) {
		if (cancel) {
			input->touch_emulating = false;
			input->touch_emulated_widget = NULL;
			return;
		}
		/* a tap: a left click where the finger came down */
		touch_emulate_press(input, BTN_LEFT, time);
		input->touch_emulated_x = input->touch_start_x;
		input->touch_emulated_y = input->touch_start_y;
	}
	button = input->touch_pressed_button;
	input->touch_pressed_button = 0;
	target = touch_emulated_target(input);

	/* released over another of our popups: release there, as a pointer
	 * would, so a menu sees which item the finger lifted from */
	if (target != NULL && input->touch_focus != NULL) {
		under = touch_window_under(input->touch_focus,
					   input->touch_emulated_x,
					   input->touch_emulated_y, &lx, &ly);
		if (under != target->window) {
			struct widget *widget = window_find_widget(under, lx, ly);
			if (widget != NULL) {
				input->sx = lx;
				input->sy = ly;
				target = widget;
			}
		}
	}

	TOUCH_DEBUG("emulate up target %p\n", (void *)target);
	input->touch_emulating = false;
	input->touch_emulated_widget = NULL;
	if (target && target->button_handler)
		target->button_handler(target, input, time, button,
				       WL_POINTER_BUTTON_STATE_RELEASED,
				       target->user_data);
	if (input->grab && input->grab_button == button)
		input_ungrab(input);
}

static void
touch_handle_down(void *data, struct wl_touch *wl_touch,
		  uint32_t serial, uint32_t time, struct wl_surface *surface,
		  int32_t id, wl_fixed_t x_w, wl_fixed_t y_w)
{
	struct input *input = data;
	struct widget *widget;
	float sx = wl_fixed_to_double(x_w);
	float sy = wl_fixed_to_double(y_w);

	if (!surface) {
		/* down event for a window we've just destroyed */
		return;
	}

	input->display->serial = serial;
	input->touch_focus = wl_surface_get_user_data(surface);
	if (!input->touch_focus) {
		DBG("Failed to find to touch focus for surface %p\n", surface);
		return;
	}

	if (surface != input->touch_focus->main_surface->surface) {
		DBG("Ignoring input event from subsurface %p\n", surface);
		input->touch_focus = NULL;
		return;
	}
	if (window_has_visible_modal_child(input->touch_focus))
		return;

	if (input->grab)
		widget = input->grab;
	else
		widget = window_find_widget(input->touch_focus,
					    wl_fixed_to_double(x_w),
					    wl_fixed_to_double(y_w));
	TOUCH_DEBUG("down id %d at %.1f,%.1f window %p '%s' widget %p\n", id,
		    sx, sy, (void *)input->touch_focus,
		    input->touch_focus->title ? input->touch_focus->title : "",
		    (void *)widget);
	if (widget) {
		struct touch_point *tp = xmalloc(sizeof *tp);
		if (tp) {
			tp->id = id;
			tp->widget = widget;
			tp->x = sx;
			tp->y = sy;
			wl_list_insert(&input->touch_point_list, &tp->link);

			if (widget->touch_down_handler)
				(*widget->touch_down_handler)(widget, input,
							      serial, time, id,
							      sx, sy,
							      widget->user_data);
			else if (!input->touch_emulating)
				touch_emulate_down(input, widget, time, id,
						   sx, sy);
		}
	}
}

static void
touch_handle_up(void *data, struct wl_touch *wl_touch,
		uint32_t serial, uint32_t time, int32_t id)
{
	struct input *input = data;
	struct touch_point *tp, *tmp;

	TOUCH_DEBUG("up id %d (emulating %d id %d)\n", id,
		    input->touch_emulating, input->touch_emulated_id);
	if (!input->touch_focus) {
		DBG("No touch focus found for touch up event!\n");
		return;
	}

	wl_list_for_each_safe(tp, tmp, &input->touch_point_list, link) {
		if (tp->id != id)
			continue;

		if (!window_has_visible_modal_child(input->touch_focus)
			&& tp->widget->touch_up_handler)
			(*tp->widget->touch_up_handler)(tp->widget, input, serial,
							time, id,
							tp->widget->user_data);
		else if (input->touch_emulating
			&& input->touch_emulated_id == id) {
			input->display->serial = serial;
			touch_emulate_up(input, time, false);
		}

		wl_list_remove(&tp->link);
		free(tp);

		return;
	}
}

static void
touch_handle_motion(void *data, struct wl_touch *wl_touch,
		    uint32_t time, int32_t id, wl_fixed_t x_w, wl_fixed_t y_w)
{
	struct input *input = data;
	struct touch_point *tp;
	float sx = wl_fixed_to_double(x_w);
	float sy = wl_fixed_to_double(y_w);

	DBG("touch_handle_motion: %i %i\n", id, wl_list_length(&input->touch_point_list));
	TOUCH_DEBUG("motion id %d at %.1f,%.1f\n", id, sx, sy);

	if (!input->touch_focus) {
		DBG("No touch focus found for touch motion event!\n");
		return;
	}

	wl_list_for_each(tp, &input->touch_point_list, link) {
		if (tp->id != id)
			continue;

		tp->x = sx;
		tp->y = sy;
		if (!window_has_visible_modal_child(input->touch_focus)
			&& tp->widget->touch_motion_handler)
			(*tp->widget->touch_motion_handler)(tp->widget, input, time,
							    id, sx, sy,
							    tp->widget->user_data);
		else if (input->touch_emulating
			&& input->touch_emulated_id == id)
			touch_emulate_motion(input, time, sx, sy);
		return;
	}
}

static void
touch_handle_frame(void *data, struct wl_touch *wl_touch)
{
	struct input *input = data;
	struct touch_point *tp, *tmp;

	DBG("touch_handle_frame\n");

	if (!input->touch_focus) {
		DBG("No touch focus found for touch frame event!\n");
		return;
	}

	wl_list_for_each_safe(tp, tmp, &input->touch_point_list, link) {
		if (tp->widget->touch_frame_handler)
			(*tp->widget->touch_frame_handler)(tp->widget, input,
							   tp->widget->user_data);
	}
}

static void
touch_handle_cancel(void *data, struct wl_touch *wl_touch)
{
	struct input *input = data;
	struct touch_point *tp, *tmp;

	DBG("touch_handle_cancel\n");
	TOUCH_DEBUG("cancel\n");

	if (!input->touch_focus) {
		DBG("No touch focus found for touch cancel event!\n");
		return;
	}

	if (input->touch_emulating)
		touch_emulate_up(input, 0, true);

	wl_list_for_each_safe(tp, tmp, &input->touch_point_list, link) {
		if (tp->widget->touch_cancel_handler)
			(*tp->widget->touch_cancel_handler)(tp->widget, input,
							    tp->widget->user_data);

		wl_list_remove(&tp->link);
		free(tp);
	}
}

static void
touch_handle_shape(void *data, struct wl_touch *wl_touch, int32_t id,
			wl_fixed_t major, wl_fixed_t minor)
{
}

static void
touch_handle_orientation(void *data, struct wl_touch *wl_touch, int32_t id,
			wl_fixed_t orientation)
{
}

static const struct wl_touch_listener touch_listener = {
	touch_handle_down,
	touch_handle_up,
	touch_handle_motion,
	touch_handle_frame,
	touch_handle_cancel,
	touch_handle_shape,
	touch_handle_orientation,
};

static void
seat_handle_capabilities(void *data, struct wl_seat *seat,
			 enum wl_seat_capability caps)
{
	struct input *input = data;

	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !input->pointer) {
		input->pointer = wl_seat_get_pointer(seat);
		wl_pointer_set_user_data(input->pointer, input);
		wl_pointer_add_listener(input->pointer, &pointer_listener,
					input);
	} else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && input->pointer) {
		if (input->seat_version >= WL_POINTER_RELEASE_SINCE_VERSION)
			wl_pointer_release(input->pointer);
		else
			wl_pointer_destroy(input->pointer);
		input->pointer = NULL;
	}

	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !input->keyboard) {
		input->keyboard = wl_seat_get_keyboard(seat);
		wl_keyboard_set_user_data(input->keyboard, input);
		wl_keyboard_add_listener(input->keyboard, &keyboard_listener,
					 input);
	} else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && input->keyboard) {
		if (input->seat_version >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
			wl_keyboard_release(input->keyboard);
		else
			wl_keyboard_destroy(input->keyboard);
		input->keyboard = NULL;
	}

	if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !input->touch) {
		input->touch = wl_seat_get_touch(seat);
		wl_touch_set_user_data(input->touch, input);
		wl_touch_add_listener(input->touch, &touch_listener, input);
	} else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && input->touch) {
		if (input->seat_version >= WL_TOUCH_RELEASE_SINCE_VERSION)
			wl_touch_release(input->touch);
		else
			wl_touch_destroy(input->touch);
		input->touch = NULL;
	}
}

static void
seat_handle_name(void *data, struct wl_seat *seat,
		 const char *name)
{

}

static const struct wl_seat_listener seat_listener = {
	seat_handle_capabilities,
	seat_handle_name
};

void
input_get_position(struct input *input, int32_t *x, int32_t *y)
{
	*x = input->sx;
	*y = input->sy;
}

int
input_get_touch(struct input *input, int32_t id, float *x, float *y)
{
	struct touch_point *tp;

	wl_list_for_each(tp, &input->touch_point_list, link) {
		if (tp->id != id)
			continue;

		*x = tp->x;
		*y = tp->y;
		return 0;
	}

	return -1;
}

struct display *
input_get_display(struct input *input)
{
	return input->display;
}

struct wl_seat *
input_get_seat(struct input *input)
{
	return input->seat;
}

uint32_t
input_get_modifiers(struct input *input)
{
	return input->modifiers;
}

struct widget *
input_get_focus_widget(struct input *input)
{
	return input->focus_widget;
}

struct data_offer {
	struct wl_data_offer *offer;
	struct input *input;
	struct wl_array types;
	int refcount;

	struct task io_task;
	int fd;
	data_func_t func;
	int32_t x, y;
	uint32_t dnd_action;
	uint32_t source_actions;
	void *user_data;
};

static void
data_offer_offer(void *data, struct wl_data_offer *wl_data_offer, const char *type)
{
	struct data_offer *offer = data;
	char **p;

	p = wl_array_add(&offer->types, sizeof *p);
	*p = strdup(type);
}

static void
data_offer_source_actions(void *data, struct wl_data_offer *wl_data_offer, uint32_t source_actions)
{
	struct data_offer *offer = data;

	offer->source_actions = source_actions;
}

static void
data_offer_action(void *data, struct wl_data_offer *wl_data_offer, uint32_t dnd_action)
{
	struct data_offer *offer = data;

	offer->dnd_action = dnd_action;
}

static const struct wl_data_offer_listener data_offer_listener = {
	data_offer_offer,
	data_offer_source_actions,
	data_offer_action
};

static void
data_offer_destroy(struct data_offer *offer)
{
	char **p;

	offer->refcount--;
	if (offer->refcount == 0) {
		wl_data_offer_destroy(offer->offer);
		for (p = offer->types.data; *p; p++)
			free(*p);
		wl_array_release(&offer->types);
		free(offer);
	}
}

static void
data_device_data_offer(void *data,
		       struct wl_data_device *data_device,
		       struct wl_data_offer *_offer)
{
	struct data_offer *offer;

	offer = xmalloc(sizeof *offer);

	wl_array_init(&offer->types);
	offer->refcount = 1;
	offer->input = data;
	offer->offer = _offer;
	wl_data_offer_add_listener(offer->offer,
				   &data_offer_listener, offer);
}

static void
data_device_enter(void *data, struct wl_data_device *data_device,
		  uint32_t serial, struct wl_surface *surface,
		  wl_fixed_t x_w, wl_fixed_t y_w,
		  struct wl_data_offer *offer)
{
	struct input *input = data;
	struct window *window;
	void *types_data;
	float x = wl_fixed_to_double(x_w);
	float y = wl_fixed_to_double(y_w);
	char **p;

	if (!surface) {
		/* enter event for a window we've just destroyed */
		return;
	}

	window = wl_surface_get_user_data(surface);
	input->drag_enter_serial = serial;
	input->drag_focus = window,
	input->drag_x = x;
	input->drag_y = y;

	if (!input->touch_grab)
		input->pointer_enter_serial = serial;

	if (offer) {
		input->drag_offer = wl_data_offer_get_user_data(offer);

		p = wl_array_add(&input->drag_offer->types, sizeof *p);
		*p = NULL;

		types_data = input->drag_offer->types.data;

		if (input->display->data_device_manager_version >=
		    WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
			wl_data_offer_set_actions(offer,
						  WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
						  WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE,
						  WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
		}
	} else {
		input->drag_offer = NULL;
		types_data = NULL;
	}

	if (window->data_handler)
		window->data_handler(window, input, x, y, types_data,
				     window->user_data);

	if (input->drag_offer != NULL && types_data != NULL) {
		for (p = types_data; *p != NULL; p++) {
			if (strcmp(*p, "application/x-cosmoe-bmessage") == 0) {
				wl_data_offer_accept(input->drag_offer->offer,
					input->drag_enter_serial, *p);
				break;
			}
		}
	}
}

static void
data_device_leave(void *data, struct wl_data_device *data_device)
{
	struct input *input = data;

	if (input->drag_offer) {
		data_offer_destroy(input->drag_offer);
		input->drag_offer = NULL;
	}
}

static void
data_device_motion(void *data, struct wl_data_device *data_device,
		   uint32_t time, wl_fixed_t x_w, wl_fixed_t y_w)
{
	struct input *input = data;
	struct window *window = input->drag_focus;
	float x = wl_fixed_to_double(x_w);
	float y = wl_fixed_to_double(y_w);
	void *types_data;

	input->drag_x = x;
	input->drag_y = y;

	if (input->drag_offer)
		types_data = input->drag_offer->types.data;
	else
		types_data = NULL;

	if (window->data_handler)
		window->data_handler(window, input, x, y, types_data,
				     window->user_data);
}

static void
data_device_drop(void *data, struct wl_data_device *data_device)
{
	struct input *input = data;
	struct window *window = input->drag_focus;
	float x, y;

	x = input->drag_x;
	y = input->drag_y;

	if (window->drop_handler)
		window->drop_handler(window, input,
				     x, y, window->user_data);

	if (input->touch_grab)
		touch_ungrab(input);
}

static void
data_device_selection(void *data,
		      struct wl_data_device *wl_data_device,
		      struct wl_data_offer *offer)
{
	struct input *input = data;
	struct display *display = input->display;
	char **p;

	if (input->selection_offer)
		data_offer_destroy(input->selection_offer);

	if (offer) {
		input->selection_offer = wl_data_offer_get_user_data(offer);
		p = wl_array_add(&input->selection_offer->types, sizeof *p);
		*p = NULL;
	} else {
		input->selection_offer = NULL;
	}

	if (display == NULL || display->clipboard_change_handler == NULL)
		return;

	/* Setting the selection ourselves makes the compositor send us the new
	 * offer, and the source's cancelled event tells us when another client
	 * took it over.  Commit() already reports our own copies, so only the
	 * latter is worth forwarding. */
	if (display->clipboard_owned && !display->clipboard_lost)
		return;

	display->clipboard_owned = false;
	display->clipboard_lost = false;
	display->clipboard_change_handler(display,
		display->clipboard_change_user_data);
}

static const struct wl_data_device_listener data_device_listener = {
	data_device_data_offer,
	data_device_enter,
	data_device_leave,
	data_device_motion,
	data_device_drop,
	data_device_selection
};

static void
input_set_pointer_image_index(struct input *input, int index)
{
	struct wl_buffer *buffer;
	struct wl_cursor *cursor;
	struct wl_cursor_image *image;
	int dx = 0, dy = 0;

	if (!input->pointer || !input->pointer_surface)
		return;

	cursor = display_get_cursor_for_id(input->display, input->current_cursor);
	if (!cursor)
		return;

	if (index >= (int) cursor->image_count) {
		fprintf(stderr, "cursor index out of range\n");
		return;
	}

	image = cursor->images[index];
	buffer = display_get_cursor_buffer_for_id(input->display,
		input->current_cursor, image);
	if (!buffer)
		return;

	if (input->pointer_surface_has_role) {
		dx = input->hotspot_x - image->hotspot_x;
		dy = input->hotspot_y - image->hotspot_y;
	}

	/* Since wl_surface version 5 a non-zero attach offset is a protocol
	 * error (the compositor disconnects us), so the shift goes through
	 * wl_surface.offset instead, as for the drag icon. */
#ifdef WL_SURFACE_OFFSET_SINCE_VERSION
	if (wl_proxy_get_version((struct wl_proxy *)input->pointer_surface)
			>= WL_SURFACE_OFFSET_SINCE_VERSION) {
		wl_surface_offset(input->pointer_surface, dx, dy);
		dx = 0;
		dy = 0;
	}
#endif

	wl_surface_attach(input->pointer_surface, buffer, dx, dy);
	wl_surface_damage(input->pointer_surface, 0, 0,
			  image->width, image->height);
	wl_surface_commit(input->pointer_surface);

	if (!input->pointer_surface_has_role) {
		wl_pointer_set_cursor(input->pointer,
				      input->pointer_enter_serial,
				      input->pointer_surface,
				      image->hotspot_x, image->hotspot_y);
		input->pointer_surface_has_role = true;
	}
	input->hotspot_x = image->hotspot_x;
	input->hotspot_y = image->hotspot_y;
}

static const struct wl_callback_listener pointer_surface_listener;

static bool
input_set_pointer_special(struct input *input)
{
	if (input->current_cursor == CURSOR_BLANK) {
		wl_pointer_set_cursor(input->pointer,
				      input->pointer_enter_serial,
				      NULL, 0, 0);
		input->pointer_surface_has_role = false;
		return true;
	}

	if (input->current_cursor == CURSOR_UNSET) {
		input->pointer_surface_has_role = false;
		return true;
	}

	return false;
}

static void
schedule_pointer_image_update(struct input *input,
			      struct wl_cursor *cursor,
			      uint32_t duration,
			      bool force_frame)
{
	/* Some silly cursor sets have enormous pauses in them.  In these
	 * cases it's better to use a timer even if it results in less
	 * accurate presentation, since it will save us having to set the
	 * same cursor image over and over again.
	 *
	 * This is really not the way we're supposed to time any kind of
	 * animation, but we're pretending it's OK here because we don't
	 * want animated cursors with long delays to needlessly hog CPU.
	 *
	 * We use force_frame to ensure we don't accumulate large timing
	 * errors by running off the wrong clock.
	 */
	if (!force_frame && duration > 100) {
		struct timespec tp;

		clock_gettime(CLOCK_MONOTONIC, &tp);
		input->cursor_timer_start = tp.tv_sec * 1000
					  + tp.tv_nsec / 1000000;
		cursor_delay_timer_reset(input, duration);
		return;
	}

	/* for short durations we'll just spin on frame callbacks for
	 * accurate timing - the way any kind of timing sensitive animation
	 * should really be done. */
	input->cursor_frame_cb = wl_surface_frame(input->pointer_surface);
	wl_callback_add_listener(input->cursor_frame_cb,
				 &pointer_surface_listener, input);

}

static void
pointer_surface_frame_callback(void *data, struct wl_callback *callback,
			       uint32_t time)
{
	struct input *input = data;
	struct wl_cursor *cursor;
	int i;
	uint32_t duration;
	bool force_frame = true;

	cancel_pointer_image_update(input);

	if (callback) {
		assert(callback == input->cursor_frame_cb);
		wl_callback_destroy(callback);
		input->cursor_frame_cb = NULL;
		force_frame = false;
	}

	if (!input->pointer)
		return;

	if (input_set_pointer_special(input))
		return;

	cursor = display_get_cursor_for_id(input->display, input->current_cursor);
	if (!cursor)
		return;

	/* FIXME We don't have the current time on the first call so we set
	 * the animation start to the time of the first frame callback. */
	if (time == 0)
		input->cursor_anim_start = 0;
	else if (input->cursor_anim_start == 0)
		input->cursor_anim_start = time;

	input->cursor_anim_current = time;

	if (time == 0 || input->cursor_anim_start == 0) {
		duration = 0;
		i = 0;
	} else
		i = wl_cursor_frame_and_duration(
					cursor,
					time - input->cursor_anim_start,
					&duration);

	if (cursor->image_count > 1)
		schedule_pointer_image_update(input, cursor, duration,
					      force_frame);

	input_set_pointer_image_index(input, i);
}

static void
cursor_timer_func(struct toytimer *tt)
{
	struct input *input = container_of(tt, struct input, cursor_timer);
	struct timespec tp;
	struct wl_cursor *cursor;
	uint32_t time;

	if (!input->cursor_timer_running)
		return;

	cursor = display_get_cursor_for_id(input->display, input->current_cursor);
	if (!cursor)
		return;

	clock_gettime(CLOCK_MONOTONIC, &tp);
	time = tp.tv_sec * 1000 + tp.tv_nsec / 1000000 - input->cursor_timer_start;
	pointer_surface_frame_callback(input, NULL, input->cursor_anim_current + time);
}

static const struct wl_callback_listener pointer_surface_listener = {
	pointer_surface_frame_callback
};

void
input_set_pointer_image(struct input *input, int pointer)
{
	int force = 0;

	if (!input->pointer)
		return;

	if (input->pointer_enter_serial > input->cursor_serial)
		force = 1;

	if (!force && pointer == input->current_cursor)
		return;

	input->current_cursor = pointer;
	input->cursor_serial = input->pointer_enter_serial;
	if (!input->cursor_frame_cb)
		pointer_surface_frame_callback(input, NULL, 0);
	else if (force && !input_set_pointer_special(input)) {
		/* The current frame callback may be stuck if, for instance,
		 * the set cursor request was processed by the server after
		 * this client lost the focus. In this case the cursor surface
		 * might not be mapped and the frame callback wouldn't ever
		 * complete. Send a set_cursor and attach to try to map the
		 * cursor surface again so that the callback will finish */
		input_set_pointer_image_index(input, 0);
	}
}

struct wl_data_device *
input_get_data_device(struct input *input)
{
	return input->data_device;
}

void
input_set_selection(struct input *input,
		    struct wl_data_source *source, uint32_t time)
{
	if (input->data_device)
		wl_data_device_set_selection(input->data_device, source, time);
}

void
input_accept(struct input *input, const char *type)
{
	wl_data_offer_accept(input->drag_offer->offer,
			     input->drag_enter_serial, type);
}

static void
offer_io_func(struct task *task, uint32_t events)
{
	struct data_offer *offer =
		container_of(task, struct data_offer, io_task);
	struct display *display = offer->input->display;
	unsigned int len;
	char buffer[4096];

	len = read(offer->fd, buffer, sizeof buffer);
	offer->func(buffer, len,
		    offer->x, offer->y, offer->user_data);

	if (len == 0) {
		if ((offer != offer->input->selection_offer) &&
		    (display->data_device_manager_version >=
		     WL_DATA_OFFER_FINISH_SINCE_VERSION))
			wl_data_offer_finish(offer->offer);
		close(offer->fd);
		data_offer_destroy(offer);
	}
}

static void
data_offer_receive_data(struct data_offer *offer, const char *mime_type,
			data_func_t func, void *user_data)
{
	int p[2];

	if (pipe2(p, O_CLOEXEC) == -1)
		return;

	wl_data_offer_receive(offer->offer, mime_type, p[1]);
	close(p[1]);

	offer->io_task.run = offer_io_func;
	offer->fd = p[0];
	offer->func = func;
	offer->refcount++;
	offer->user_data = user_data;

	display_watch_fd(offer->input->display,
			 offer->fd, EPOLLIN, &offer->io_task);
}

void
input_receive_drag_data(struct input *input, const char *mime_type,
			data_func_t func, void *data)
{
	data_offer_receive_data(input->drag_offer, mime_type, func, data);
	input->drag_offer->x = input->drag_x;
	input->drag_offer->y = input->drag_y;
}

int
input_receive_drag_data_to_fd(struct input *input,
			      const char *mime_type, int fd)
{
	if (input->drag_offer)
		wl_data_offer_receive(input->drag_offer->offer, mime_type, fd);

	return 0;
}

int
input_receive_selection_data(struct input *input, const char *mime_type,
			     data_func_t func, void *data)
{
	char **p;

	if (input->selection_offer == NULL)
		return -1;

	for (p = input->selection_offer->types.data; *p; p++)
		if (strcmp(mime_type, *p) == 0)
			break;

	if (*p == NULL)
		return -1;

	data_offer_receive_data(input->selection_offer,
				mime_type, func, data);
	return 0;
}

int
input_receive_selection_data_to_fd(struct input *input,
				   const char *mime_type, int fd)
{
	if (input->selection_offer)
		wl_data_offer_receive(input->selection_offer->offer,
				      mime_type, fd);

	return 0;
}

void
window_move(struct window *window, struct input *input, uint32_t serial)
{
	if (!window->xdg_toplevel)
		return;

	xdg_toplevel_move(window->xdg_toplevel, input->seat, serial);
}

static void
surface_set_synchronized(struct surface *surface)
{
	if (!surface->subsurface)
		return;

	if (surface->synchronized)
		return;

	wl_subsurface_set_sync(surface->subsurface);
	surface->synchronized = 1;
}

static void
surface_set_synchronized_default(struct surface *surface)
{
	if (!surface->subsurface)
		return;

	if (surface->synchronized == surface->synchronized_default)
		return;

	if (surface->synchronized_default)
		wl_subsurface_set_sync(surface->subsurface);
	else
		wl_subsurface_set_desync(surface->subsurface);

	surface->synchronized = surface->synchronized_default;
}

static void
surface_resize(struct surface *surface)
{
	struct widget *widget = surface->widget;
	if (!widget)
		return;
	struct wl_compositor *compositor = widget->window->display->compositor;

	if (surface->input_region) {
		wl_region_destroy(surface->input_region);
		surface->input_region = NULL;
	}

	if (surface->opaque_region)
		wl_region_destroy(surface->opaque_region);

	surface->opaque_region = wl_compositor_create_region(compositor);

	if (widget->resize_handler)
		widget->resize_handler(widget,
				       widget->allocation.width,
				       widget->allocation.height,
				       widget->user_data);

	if (surface->subsurface &&
	    (surface->allocation.x != widget->allocation.x ||
	     surface->allocation.y != widget->allocation.y)) {
		wl_subsurface_set_position(surface->subsurface,
					   widget->allocation.x,
					   widget->allocation.y);
	}
	if (surface->allocation.width != widget->allocation.width ||
	    surface->allocation.height != widget->allocation.height) {
		window_schedule_redraw(widget->window);
	}
	surface->allocation = widget->allocation;

	if (widget->opaque)
		wl_region_add(surface->opaque_region, 0, 0,
			      widget->allocation.width,
			      widget->allocation.height);
}

static void
window_do_resize(struct window *window)
{
	struct surface *surface;

	/* Only set widget allocation if widget exists (popup windows may not have frame widgets) */
	if (window->main_surface->widget) {
		widget_set_allocation(window->main_surface->widget,
				      window->pending_allocation.x,
				      window->pending_allocation.y,
				      window->pending_allocation.width,
				      window->pending_allocation.height);
	}

	surface_resize(window->main_surface);

	/* The main surface is in the list, too. Main surface's
	 * resize_handler is responsible for calling widget_set_allocation()
	 * on all sub-surface root widgets, so they will be resized
	 * properly.
	 */
	wl_list_for_each(surface, &window->subsurface_list, link) {
		if (surface == window->main_surface)
			continue;

		surface_set_synchronized(surface);
		surface_resize(surface);
	}

	if (!window->fullscreen && !window->maximized)
		window->saved_allocation = window->pending_allocation;

	if (window->confined && window->confined_widget) {
		struct wl_compositor *compositor = window->display->compositor;
		struct wl_region *region;
		struct widget *widget = window->confined_widget;

		region = wl_compositor_create_region(compositor);
		wl_region_add(region,
			      widget->allocation.x,
			      widget->allocation.y,
			      widget->allocation.width,
			      widget->allocation.height);
		zwp_confined_pointer_v1_set_region(window->confined_pointer,
						   region);
		wl_region_destroy(region);
	}
}

static void
idle_resize(struct window *window)
{
	window->resize_needed = 0;
	window->redraw_needed = 1;

	DBG("from %dx%d to %dx%d\n",
	    window->main_surface->server_allocation.width,
	    window->main_surface->server_allocation.height,
	    window->pending_allocation.width,
	    window->pending_allocation.height);

	window_do_resize(window);
}

static void
undo_resize(struct window *window)
{
	window->pending_allocation.width =
		window->main_surface->server_allocation.width;
	window->pending_allocation.height =
		window->main_surface->server_allocation.height;

	DBG("back to %dx%d\n",
	    window->main_surface->server_allocation.width,
	    window->main_surface->server_allocation.height);

	window_do_resize(window);

	if (window->pending_allocation.width == 0 &&
	    window->pending_allocation.height == 0) {
		fprintf(stderr, "Error: Could not draw a surface, "
			"most likely due to insufficient disk space in "
			"%s (XDG_RUNTIME_DIR).\n", getenv("XDG_RUNTIME_DIR"));
		exit(EXIT_FAILURE);
	}
}

static void
window_configure_resize(struct window *window, int width, int height)
{
	/* We should probably get these numbers from the theme. */
	const int min_width = 200, min_height = 160;
	const int max_width = 32767, max_height = 32767;

	window->pending_allocation.x = 0;
	window->pending_allocation.y = 0;
	window->pending_allocation.width = width;
	window->pending_allocation.height = height;

	/* A popup (a menu, a tooltip) changes size while it is shown, so the size
	 * of its first resize must not become its minimum: a menu that opened
	 * tall would never be allowed to shrink again. */
	if (window->xdg_popup == NULL) {
		if (window->min_allocation.width == 0) {
			if (width < min_width && window->frame)
				window->min_allocation.width = min_width;
			else
				window->min_allocation.width = width;
		}

		if (window->min_allocation.height == 0) {
			if (height < min_height && window->frame)
				window->min_allocation.height = min_height;
			else
				window->min_allocation.height = height;
		}
	}

	if (window->max_allocation.width == 0) {
		window->max_allocation.width = max_width;
	}

	if (window->max_allocation.height == 0) {
		window->max_allocation.height = max_height;
	}

	if (window->pending_allocation.width < window->min_allocation.width)
		window->pending_allocation.width = window->min_allocation.width;
	if (window->pending_allocation.height < window->min_allocation.height)
		window->pending_allocation.height = window->min_allocation.height;

	if (window->pending_allocation.width > window->max_allocation.width)
		window->pending_allocation.width = window->max_allocation.width;
	if (window->pending_allocation.height > window->max_allocation.height)
		window->pending_allocation.height = window->max_allocation.height;

	window->resize_needed = 1;
}

void window_set_min_max_allocation(struct window *window,
			int min_width, int min_height,
			int max_width, int max_height)
{
	if (min_width > 0)
		window->min_allocation.width = min_width;

	if (min_height > 0)
		window->min_allocation.height = min_height;

	if (max_width > 0)
		window->max_allocation.width = max_width;

	if (max_height > 0)
		window->max_allocation.height = max_height;
}

void
window_schedule_resize(struct window *window, int width, int height)
{
	/* Maintain the 1-pixel difference between what BeOS/Haiku expects
		and what X11 expects regarding window size */
	if (window->layer_surface != NULL) {
		/* Layer-shell configures report the requested surface dimensions
		 * directly. Adding the X11 compatibility pixel here makes a panel
		 * save the compositor's reply as a one-pixel-larger requested size,
		 * causing resizable panels such as Deskbar to grow on each configure
		 * round trip. */
		window_configure_resize(window, width, height);
	} else
		window_configure_resize(window, width + 1, height + 1);

	if (window->layer_surface != NULL) {
		if (window->desktop_mode)
			window_apply_desktop_state(window);
		else
			window_apply_panel_state(window);
	}
	window_schedule_redraw(window);
}

void
widget_schedule_resize(struct widget *widget, int32_t width, int32_t height)
{
	window_schedule_resize(widget->window, width, height);
}

static int
window_get_shadow_margin(struct window *window)
{
	if (window->frame != NULL && window->frame->frame != NULL
		&& !window->fullscreen)
		return frame_get_shadow_margin(window->frame->frame);
	else
		return 0;
}

void
window_inhibit_redraw(struct window *window)
{
	window->redraw_inhibited = 1;
	wl_list_remove(&window->redraw_task.link);
	wl_list_init(&window->redraw_task.link);
	window->redraw_task_scheduled = 0;
}

void
window_uninhibit_redraw(struct window *window)
{
	// printf("window_uninhibit_redraw: hidden=%d redraw_needed=%d resize_needed=%d inhibited=%d\n",
	//        window->hidden, window->redraw_needed, window->resize_needed, window->redraw_inhibited);
	window->redraw_inhibited = 0;
	if (window->redraw_needed || window->resize_needed)
		window_schedule_redraw_task(window);
}

static int
window_uses_panel_flags(uint32_t flags)
{
	return (flags & COSMOE_PRIVATE_WINDOW_PANEL_FLAG) != 0;
}

static uint32_t
window_panel_placement_from_flags(uint32_t flags)
{
	return (flags & COSMOE_PRIVATE_WINDOW_PANEL_PLACEMENT_MASK)
		>> COSMOE_PRIVATE_WINDOW_PANEL_PLACEMENT_SHIFT;
}

static void
window_get_panel_metrics(struct window *window, uint32_t *anchor, int *exclusive,
	uint32_t *width, uint32_t *height)
{
	uint32_t currentWidth = window->pending_allocation.width > 0
		? (uint32_t)window->pending_allocation.width
		: (uint32_t)window->main_surface->allocation.width;
	uint32_t currentHeight = window->pending_allocation.height > 0
		? (uint32_t)window->pending_allocation.height
		: (uint32_t)window->main_surface->allocation.height;

	*anchor = 0;
	*exclusive = 0;
	*width = currentWidth;
	*height = currentHeight;

	switch (window->panel_placement) {
		case COSMOE_PANEL_PLACEMENT_TOP:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
			*exclusive = (int)currentHeight;
			*width = 0;
			break;

		case COSMOE_PANEL_PLACEMENT_BOTTOM:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
			*exclusive = (int)currentHeight;
			*width = 0;
			break;

		case COSMOE_PANEL_PLACEMENT_LEFT:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
			*exclusive = (int)currentWidth;
			*height = 0;
			break;

		case COSMOE_PANEL_PLACEMENT_RIGHT:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
			*exclusive = (int)currentWidth;
			*height = 0;
			break;

		case COSMOE_PANEL_PLACEMENT_RIGHT_TOP:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
			break;

		case COSMOE_PANEL_PLACEMENT_LEFT_BOTTOM:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
			break;

		case COSMOE_PANEL_PLACEMENT_RIGHT_BOTTOM:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
			break;

		case COSMOE_PANEL_PLACEMENT_LEFT_TOP:
		default:
			*anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
				| ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
			break;
	}
}

static void
window_apply_panel_state(struct window *window)
{
	uint32_t anchor;
	int exclusive;
	uint32_t width;
	uint32_t height;

	if (window == NULL || window->layer_surface == NULL)
		return;

	window_get_panel_metrics(window, &anchor, &exclusive, &width, &height);
	zwlr_layer_surface_v1_set_anchor(window->layer_surface, anchor);
	zwlr_layer_surface_v1_set_exclusive_zone(window->layer_surface, exclusive);
	zwlr_layer_surface_v1_set_margin(window->layer_surface, 0, 0, 0, 0);
	zwlr_layer_surface_v1_set_keyboard_interactivity(window->layer_surface,
		ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
	zwlr_layer_surface_v1_set_size(window->layer_surface, width, height);
}

/* Rect tracking's outline (BView::BeginRectTracking): app_server draws it
 * over everything, wherever the pointer takes it. Wayland gives a client no
 * global coordinates, so here it is a popup of the tracking window, placed
 * in that window's terms (out of it as well), without a grab or input, its
 * buffer transparent but for a border of 4-pixel black and white dashes. */
struct tracking_outline {
	struct window *parent;
	struct wl_surface *surface;
	struct xdg_surface *xdg_surface;
	struct xdg_popup *xdg_popup;
	struct wl_buffer *buffer;	/* shown */
	int width, height;			/* asked for, drawn on the next configure */
	uint32_t token;
};

static struct tracking_outline sOutline;
static pthread_mutex_t sOutlineLock = PTHREAD_MUTEX_INITIALIZER;

static void
outline_buffer_release(void *data, struct wl_buffer *buffer)
{
	(void)data;
	wl_buffer_destroy(buffer);
}

static const struct wl_buffer_listener outline_buffer_listener = {
	outline_buffer_release
};

static void
outline_draw(struct display *display)
{
	int width = sOutline.width, height = sOutline.height;
	int stride = width * 4;
	void *data;
	struct wl_shm_pool *pool = make_shm_pool(display, stride * height, &data);
	if (pool == NULL)
		return;
	uint32_t *pixels = data;
	memset(pixels, 0, (size_t)stride * height);
	for (int x = 0; x < width; x++) {
		uint32_t color = (x / 4) % 2 == 0 ? 0xff000000 : 0xffffffff;
		pixels[x] = color;
		pixels[(height - 1) * width + x] = color;
	}
	for (int y = 0; y < height; y++) {
		uint32_t color = (y / 4) % 2 == 0 ? 0xff000000 : 0xffffffff;
		pixels[y * width] = color;
		pixels[y * width + width - 1] = color;
	}
	struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, width, height,
		stride, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);
	munmap(data, (size_t)stride * height);
	if (buffer == NULL)
		return;
	/* the compositor gives each buffer back once a newer one is shown */
	wl_buffer_add_listener(buffer, &outline_buffer_listener, NULL);
	wl_surface_attach(sOutline.surface, buffer, 0, 0);
	wl_surface_damage(sOutline.surface, 0, 0, width, height);
	wl_surface_commit(sOutline.surface);
	sOutline.buffer = buffer;
}

static void
outline_xdg_surface_configure(void *data, struct xdg_surface *xdg_surface,
	uint32_t serial)
{
	struct display *display = data;
	pthread_mutex_lock(&sOutlineLock);
	if (sOutline.xdg_surface == xdg_surface) {
		xdg_surface_ack_configure(xdg_surface, serial);
		outline_draw(display);
	}
	pthread_mutex_unlock(&sOutlineLock);
}

static const struct xdg_surface_listener outline_xdg_surface_listener = {
	outline_xdg_surface_configure
};

static void
outline_popup_configure(void *data, struct xdg_popup *popup, int32_t x,
	int32_t y, int32_t width, int32_t height)
{
	(void)data; (void)popup; (void)x; (void)y; (void)width; (void)height;
}

static void
outline_popup_done(void *data, struct xdg_popup *popup)
{
	(void)data; (void)popup;
}

static void
outline_popup_repositioned(void *data, struct xdg_popup *popup, uint32_t token)
{
	(void)data; (void)popup; (void)token;
}

static const struct xdg_popup_listener outline_popup_listener = {
	outline_popup_configure,
	outline_popup_done,
	outline_popup_repositioned
};

/* the popup's place: its top left at (x, y) of the parent's content, as an
 * anchor point kept inside the parent's window geometry (xdg_positioner
 * wants it there) and an offset for the rest */
static struct xdg_positioner *
outline_positioner(struct window *parent, int x, int y, int width, int height)
{
	struct rectangle geometry;
	window_get_geometry(parent, &geometry);
	int ax = x, ay = y;
	if (parent->frame != NULL && parent->frame->frame != NULL) {
		int32_t ix = 0, iy = 0;
		frame_interior(parent->frame->frame, &ix, &iy, NULL, NULL);
		ax += ix - geometry.x;
		ay += iy - geometry.y;
	}
	int cx = ax < 0 ? 0 : ax >= geometry.width ? geometry.width - 1 : ax;
	int cy = ay < 0 ? 0 : ay >= geometry.height ? geometry.height - 1 : ay;
	if (cx < 0)
		cx = 0;
	if (cy < 0)
		cy = 0;
	struct xdg_positioner *positioner
		= xdg_wm_base_create_positioner(parent->display->xdg_shell);
	xdg_positioner_set_size(positioner, width, height);
	xdg_positioner_set_anchor_rect(positioner, cx, cy, 1, 1);
	xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
	xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
	xdg_positioner_set_offset(positioner, ax - cx, ay - cy);
	xdg_positioner_set_constraint_adjustment(positioner,
		XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_NONE);
	return positioner;
}

static void
outline_destroy_locked(void)
{
	if (sOutline.xdg_popup != NULL)
		xdg_popup_destroy(sOutline.xdg_popup);
	if (sOutline.xdg_surface != NULL)
		xdg_surface_destroy(sOutline.xdg_surface);
	if (sOutline.surface != NULL)
		wl_surface_destroy(sOutline.surface);
	memset(&sOutline, 0, sizeof(sOutline));
}

int
window_show_tracking_outline(struct window *window, int x, int y, int width,
	int height)
{
	struct display *display = window != NULL ? window->display : NULL;
	if (display == NULL || display->xdg_shell == NULL || window->xdg_surface == NULL
		|| window->layer_surface != NULL)
		return 0;
	if (width < 1)
		width = 1;
	if (height < 1)
		height = 1;

	pthread_mutex_lock(&sOutlineLock);
	if (sOutline.xdg_popup != NULL && sOutline.parent == window
		&& wl_proxy_get_version((struct wl_proxy *)sOutline.xdg_popup)
			>= XDG_POPUP_REPOSITION_SINCE_VERSION) {
		/* moved: repositioned, drawn anew on the configure that follows */
		struct xdg_positioner *positioner = outline_positioner(window, x, y,
			width, height);
		sOutline.width = width;
		sOutline.height = height;
		xdg_popup_reposition(sOutline.xdg_popup, positioner, ++sOutline.token);
		xdg_positioner_destroy(positioner);
		wl_surface_commit(sOutline.surface);
		wl_display_flush(display->display);
		pthread_mutex_unlock(&sOutlineLock);
		return 1;
	}
	outline_destroy_locked();
	sOutline.parent = window;
	sOutline.width = width;
	sOutline.height = height;
	sOutline.surface = wl_compositor_create_surface(display->compositor);
	/* no input: the pointer stays with the window tracking it */
	struct wl_region *none = wl_compositor_create_region(display->compositor);
	wl_surface_set_input_region(sOutline.surface, none);
	wl_region_destroy(none);
	sOutline.xdg_surface = xdg_wm_base_get_xdg_surface(display->xdg_shell,
		sOutline.surface);
	xdg_surface_add_listener(sOutline.xdg_surface, &outline_xdg_surface_listener,
		display);
	struct xdg_positioner *positioner = outline_positioner(window, x, y, width,
		height);
	sOutline.xdg_popup = xdg_surface_get_popup(sOutline.xdg_surface,
		window->xdg_surface, positioner);
	xdg_positioner_destroy(positioner);
	xdg_popup_add_listener(sOutline.xdg_popup, &outline_popup_listener, NULL);
	wl_surface_commit(sOutline.surface);
	wl_display_flush(display->display);
	pthread_mutex_unlock(&sOutlineLock);
	return 1;
}

void
window_hide_tracking_outline(struct window *window)
{
	pthread_mutex_lock(&sOutlineLock);
	if (sOutline.parent == window) {
		struct display *display = window->display;
		outline_destroy_locked();
		if (display != NULL)
			wl_display_flush(display->display);
	}
	pthread_mutex_unlock(&sOutlineLock);
}

static void
window_apply_desktop_state(struct window *window)
{
	if (window == NULL || window->layer_surface == NULL)
		return;

	zwlr_layer_surface_v1_set_anchor(window->layer_surface,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP
			| ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
			| ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
			| ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
	zwlr_layer_surface_v1_set_exclusive_zone(window->layer_surface, 0);
	zwlr_layer_surface_v1_set_margin(window->layer_surface, 0, 0, 0, 0);
	zwlr_layer_surface_v1_set_keyboard_interactivity(window->layer_surface,
		ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
	zwlr_layer_surface_v1_set_size(window->layer_surface, 0, 0);
}

static void
window_destroy_layer_surface(struct window *window)
{
	if (window == NULL || window->layer_surface == NULL)
		return;

	zwlr_layer_surface_v1_destroy(window->layer_surface);
	window->layer_surface = NULL;
	window->layer_surface_configured = 0;
}

/* A layer surface lives on one output and goes with it: labwc removes
 * every output while the session is switched to a text console, and adds
 * new ones on the way back. The desktop and the Deskbar make theirs again,
 * as a window that is hidden and shown. */
static void
window_restore_layer_surface(struct window *window)
{
	if (!window->layer_surface_lost)
		return;

	window->layer_surface_lost = 0;
	if (window->hidden)
		return;

	window_hide(window);
	window_show(window);
	window->redraw_needed = 1;
}

static void
xdg_surface_handle_configure(void *data,
			     struct xdg_surface *xdg_surface,
			     uint32_t serial)
{
	struct window *window = data;

	if (window == NULL)
		return;

	// printf("xdg_surface_handle_configure: serial=%u\n", serial);

	xdg_surface_ack_configure(window->xdg_surface, serial);
	window_apply_decoration_mode(window);

	if (window->state_changed_handler)
		window->state_changed_handler(window, window->user_data);

	window_uninhibit_redraw(window);
}

static const struct xdg_surface_listener xdg_surface_listener = {
	xdg_surface_handle_configure
};

static void
layer_surface_handle_configure(void *data,
	struct zwlr_layer_surface_v1 *layer_surface, uint32_t serial,
	uint32_t width, uint32_t height)
{
	struct window *window = data;

	if (window == NULL || window->layer_surface != layer_surface)
		return;

	zwlr_layer_surface_v1_ack_configure(layer_surface, serial);
	window->layer_surface_configured = 1;

	if (width > 0 && height > 0)
		window_configure_resize(window, (int)width, (int)height);

	if (window->state_changed_handler)
		window->state_changed_handler(window, window->user_data);

	window_uninhibit_redraw(window);
}

static void
layer_surface_handle_closed(void *data,
	struct zwlr_layer_surface_v1 *layer_surface)
{
	struct window *window = data;

	if (window == NULL || window->layer_surface != layer_surface)
		return;

	/* Closed before it was ever shown: the compositor won't have it */
	if (!window->layer_surface_configured) {
		window_close(window);
		return;
	}

	window->layer_surface_lost = 1;
	if (!wl_list_empty(&window->display->output_list))
		window_restore_layer_surface(window);
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
	layer_surface_handle_configure,
	layer_surface_handle_closed,
};

static void
xdg_toplevel_handle_configure(void *data, struct xdg_toplevel *xdg_toplevel,
			      int32_t width, int32_t height,
			      struct wl_array *states)
{
	struct window *window = data;

	if (window == NULL)
		return;
	uint32_t *p;
	int old_focused = window->focused;

	window->maximized = 0;
	window->fullscreen = 0;
	window->resizing = 0;
	window->focused = 0;

	wl_array_for_each(p, states) {
		uint32_t state = *p;
		switch (state) {
		case XDG_TOPLEVEL_STATE_MAXIMIZED:
			window->maximized = 1;
			break;
		case XDG_TOPLEVEL_STATE_FULLSCREEN:
			window->fullscreen = 1;
			break;
		case XDG_TOPLEVEL_STATE_RESIZING:
			window->resizing = 1;
			break;
		case XDG_TOPLEVEL_STATE_ACTIVATED:
			window->focused = 1;
			break;
		default:
			/* Unknown state */
			break;
		}
	}

	/* Call focus handler only if focus state actually changed */
	if (window->focus_handler && old_focused != window->focused) {
		window->focus_handler(window, window->focused, window->focus_user_data);
	}

	/* If the window is being mapped fullscreen,
	 * save the last pending allocation */
	if (window->fullscreen &&
	    (window->saved_allocation.width == 0 ||
	     window->saved_allocation.height == 0)) {
		window->saved_allocation = window->pending_allocation;
	}

	if (window->frame != NULL && window->frame->frame != NULL) {
		if (window->maximized) {
			frame_set_flag(window->frame->frame, FRAME_FLAG_MAXIMIZED);
		} else {
			frame_unset_flag(window->frame->frame, FRAME_FLAG_MAXIMIZED);
		}

		if (window->focused) {
			frame_set_flag(window->frame->frame, FRAME_FLAG_ACTIVE);
		} else {
			frame_unset_flag(window->frame->frame, FRAME_FLAG_ACTIVE);
		}
	}

	if (width > 0 && height > 0) {
		/* The width / height params are for window geometry,
		 * but window_schedule_resize takes allocation. Add
		 * on the shadow margin to get the difference. */
		int margin = window_get_shadow_margin(window);

		window_configure_resize(window,
				        width + margin * 2,
				        height + margin * 2);
	} else if (window->saved_allocation.width > 0 &&
		   window->saved_allocation.height > 0) {
		window_configure_resize(window,
				        window->saved_allocation.width,
				        window->saved_allocation.height);
	}
}

static void
xdg_toplevel_handle_close(void *data, struct xdg_toplevel *xdg_surface)
{
	struct window *window = data;

	/* Ignore stale/late close events from old toplevel roles that may still
	 * be in the queue while a window is being hidden/remapped. */
	if (window == NULL || window->hidden || window->xdg_toplevel == NULL
		|| window->xdg_toplevel != xdg_surface)
		return;

	window_close(window);
}

static void
xdg_toplevel_handle_configure_bounds(void *data, struct xdg_toplevel *xdg_toplevel,
				     int32_t width, int32_t height)
{
}


static void
xdg_toplevel_handle_wm_capabilities(void *data, struct xdg_toplevel *xdg_toplevel,
				    struct wl_array *caps)
{
}

static const struct xdg_toplevel_listener xdg_toplevel_listener = {
	xdg_toplevel_handle_configure,
	xdg_toplevel_handle_close,
	xdg_toplevel_handle_configure_bounds,
	xdg_toplevel_handle_wm_capabilities,
};

static void
toplevel_decoration_handle_configure(void *data,
	struct zxdg_toplevel_decoration_v1 *decoration, uint32_t mode)
{
	struct window *window = data;

	if (window == NULL || window->xdg_toplevel_decoration != decoration)
		return;

	window->decoration_mode = mode;
}

static const struct zxdg_toplevel_decoration_v1_listener
toplevel_decoration_listener = {
	toplevel_decoration_handle_configure
};

static void
window_apply_decoration_mode(struct window *window)
{
	if (window == NULL || window->xdg_toplevel_decoration == NULL)
		return;

	if (window->desktop_mode)
		return;

	switch (window->decoration_mode) {
	case ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE:
		window_frame_disable_client_side_decorations(window);
		break;
	case ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE:
		window_frame_enable_client_side_decorations(window);
		break;
	default:
		break;
	}
}

static void
window_sync_parent(struct window *window)
{
	struct window *parent = window->parent;
	struct xdg_toplevel *parent_toplevel;

	if (!window->xdg_surface)
		return;

	/* A floating or modal window with no parent of its own is kept above
	 * the app's other windows by giving it one of them as its parent, as
	 * app_server keeps it above them on Haiku. Without one, clicking the
	 * main window raised it over an open modal dialog, which then blocked
	 * the main window from behind it. */
	if (parent == NULL && (window->always_on_top || window_is_modal(window))
		&& window->appid != NULL) {
		struct window *candidate;
		wl_list_for_each(candidate, &window->display->window_list, link) {
			if (candidate != window && !candidate->hidden
				&& !candidate->always_on_top && !window_is_modal(candidate)
				&& candidate->appid != NULL
				&& strcmp(candidate->appid, window->appid) == 0) {
				parent = candidate;
				break;
			}
		}
	}

	if (parent == window->last_parent)
		return;

	if (parent)
		parent_toplevel = parent->xdg_toplevel;
	else
		parent_toplevel = NULL;

	xdg_toplevel_set_parent(window->xdg_toplevel, parent_toplevel);
	window->last_parent = parent;
}

static void
window_get_geometry(struct window *window, struct rectangle *geometry)
{
	if (window->frame != NULL && window->frame->frame != NULL
		&& !window->fullscreen)
		frame_input_rect(window->frame->frame,
				 &geometry->x,
				 &geometry->y,
				 &geometry->width,
				 &geometry->height);
	else
		window_get_allocation(window, geometry);
}

static void
window_sync_geometry(struct window *window)
{
	struct rectangle geometry;

	if (!window->xdg_surface)
		return;

	window_get_geometry(window, &geometry);
	if (geometry.x == window->last_geometry.x &&
	    geometry.y == window->last_geometry.y &&
	    geometry.width == window->last_geometry.width &&
	    geometry.height == window->last_geometry.height)
		return;

	xdg_surface_set_window_geometry(window->xdg_surface,
					geometry.x,
					geometry.y,
					geometry.width,
					geometry.height);
	bool moved = (geometry.x != window->last_geometry.x || geometry.y != window->last_geometry.y);
	window->last_geometry = geometry;
	/* Notify registered move handler if present */
	if (moved && window->move_handler) {
		window->move_handler(window, geometry.x, geometry.y, window->move_user_data);
	}
}


static void
window_flush(struct window *window)
{
	struct surface *surface;

	if (window->redraw_inhibited)
		return;

	assert(!window->redraw_inhibited);

	if (!window->custom) {
		if (window->xdg_surface)
			window_sync_geometry(window);
		if (window->xdg_toplevel)
			window_sync_parent(window);
	}

	wl_list_for_each(surface, &window->subsurface_list, link) {
		if (surface == window->main_surface)
			continue;

		surface_flush(surface);
	}

	surface_flush(window->main_surface);
}

static void
menu_destroy(struct menu *menu)
{
	if (menu->window != NULL)
		menu->window->popup_menu = NULL;
	if (menu->window != NULL && menu->window->popup_callback_data != NULL)
		menu->window->popup_callback_data->menu = NULL;
	if (menu->widget != NULL)
		menu->widget->user_data = NULL;
	if (menu->window != NULL && menu->window->main_surface != NULL
		&& menu->window->main_surface->widget == menu->widget) {
		menu->window->main_surface->widget = NULL;
	}
	widget_destroy(menu->widget);
	window_deferred_destroy(menu->window);  // Use deferred destroy to avoid races
	frame_destroy(menu->frame);
	free(menu);
}

void
window_get_allocation(struct window *window,
		      struct rectangle *allocation)
{
	*allocation = window->main_surface->allocation;
}

static void
widget_redraw(struct widget *widget)
{
	struct widget *child;

	if (widget->redraw_handler)
		widget->redraw_handler(widget, widget->user_data);
	wl_list_for_each(child, &widget->child_list, link)
		widget_redraw(child);
}

static void
frame_callback(void *data, struct wl_callback *callback, uint32_t time)
{
	struct surface *surface = data;

	assert(callback == surface->frame_cb);
	DBG_OBJ(callback, "done\n");
	wl_callback_destroy(callback);
	surface->frame_cb = NULL;

	surface->last_time = time;

	if (surface->redraw_needed || surface->window->redraw_needed) {
		DBG_OBJ(surface->surface, "window_schedule_redraw_task\n");
		window_schedule_redraw_task(surface->window);
	}
}

static const struct wl_callback_listener listener = {
	frame_callback
};
static int
surface_redraw(struct surface *surface)
{
	DBG_OBJ(surface->surface, "begin\n");

	int redraw_needed = surface->redraw_needed;
	int window_redraw_needed = surface->window->redraw_needed;

	if (!window_redraw_needed && !redraw_needed)
		return 0;

	if (surface->window != NULL && surface->window->xdg_popup != NULL) {
		DBG("popup surface_redraw: window=%p redraw_needed=%d window_redraw_needed=%d alloc=%dx%d server=%dx%d\n",
			surface->window,
			redraw_needed,
			window_redraw_needed,
			surface->allocation.width,
			surface->allocation.height,
			surface->server_allocation.width,
			surface->server_allocation.height);
	}

	/* Whole-window redraw forces a redraw even if the previous has
	 * not yet hit the screen.
	 */
	if (surface->frame_cb) {
		if (!window_redraw_needed)
			return 0;
		wl_callback_destroy(surface->frame_cb);
	}

	if (surface->widget && surface->widget->use_cairo &&
	    !widget_get_cairo_surface(surface->widget)) {
		DBG_OBJ(surface->surface, "cancelled due to buffer failure\n");
		return -1;
	}

	surface->frame_cb = wl_surface_frame(surface->surface);
	wl_callback_add_listener(surface->frame_cb, &listener, surface);
	DBG_OBJ(surface->frame_cb, "new\n");

	surface->redraw_needed = 0;
	if (surface->widget) {
		DBG_OBJ(surface->surface, "-> widget_redraw\n");
		widget_redraw(surface->widget);
		DBG_OBJ(surface->surface, "done\n");
	}
	return 0;
}

static void
idle_redraw(struct task *task, uint32_t events)
{
	struct window *window = container_of(task, struct window, redraw_task);
	struct surface *surface;
	int failed = 0;
	int resized = 0;

	DBG(" --------- \n");

	wl_list_init(&window->redraw_task.link);
	window->redraw_task_scheduled = 0;

	if (window->xdg_popup != NULL) {
		DBG("popup idle_redraw: window=%p hidden=%d redraw_needed=%d resize_needed=%d pending=%dx%d main=%dx%d\n",
			window,
			window->hidden,
			window->redraw_needed,
			window->resize_needed,
			window->pending_allocation.width,
			window->pending_allocation.height,
			window->main_surface->allocation.width,
			window->main_surface->allocation.height);
	}

	if (window->resize_needed) {
		/* throttle resizing to the main surface display */
		if (window->main_surface->frame_cb) {
			DBG_OBJ(window->main_surface->frame_cb, "pending\n");
			/* A popup that is not being redrawn never gets its frame
			 * callback, and would then never resize: a menu that shrinks
			 * while it is open has to be able to redraw at once. */
			if (window->xdg_popup == NULL)
				return;
		}

		idle_resize(window);
		resized = 1;
	}

	if (surface_redraw(window->main_surface) < 0) {
		/*
		 * Only main_surface failure will cause us to undo the resize.
		 * If sub-surfaces fail, they will just be broken with old
		 * content.
		 */
		failed = 1;
	} else {
		wl_list_for_each(surface, &window->subsurface_list, link) {
			if (surface == window->main_surface)
				continue;

			surface_redraw(surface);
		}
	}

	window->redraw_needed = 0;
	window_flush(window);

	wl_list_for_each(surface, &window->subsurface_list, link)
		surface_set_synchronized_default(surface);

	if (resized && failed) {
		/* Restore widget tree to correspond to what is on screen. */
		undo_resize(window);
	}
}

static void
window_schedule_redraw_task(struct window *window)
{
	if (window->redraw_inhibited)
		return;

	if (window->hidden)
		return;

	if (!window->redraw_task_scheduled) {
		window->redraw_task.run = idle_redraw;
		display_defer(window->display, &window->redraw_task);
		window->redraw_task_scheduled = 1;
	}
}

void
window_schedule_redraw(struct window *window)
{
	struct surface *surface;

	DBG_OBJ(window->main_surface->surface, "window %p\n", window);

	wl_list_for_each(surface, &window->subsurface_list, link)
		surface->redraw_needed = 1;

	window_schedule_redraw_task(window);
}

int
window_is_fullscreen(struct window *window)
{
	return window->fullscreen;
}

void
window_set_fullscreen(struct window *window, int fullscreen)
{
	if (!window->xdg_toplevel)
		return;

	if (window->fullscreen == fullscreen)
		return;

	if (fullscreen)
		xdg_toplevel_set_fullscreen(window->xdg_toplevel, NULL);
	else
		xdg_toplevel_unset_fullscreen(window->xdg_toplevel);
}

int
window_is_maximized(struct window *window)
{
	return window->maximized;
}

void
window_set_maximized(struct window *window, int maximized)
{
	if (!window->xdg_toplevel)
		return;

	if (window->maximized == maximized)
		return;

	if (maximized)
		xdg_toplevel_set_maximized(window->xdg_toplevel);
	else
		xdg_toplevel_unset_maximized(window->xdg_toplevel);
}

int
window_is_resizing(struct window *window)
{
	return window->resizing;
}

void
window_set_minimized(struct window *window)
{
	if (!window->xdg_toplevel)
		return;

	xdg_toplevel_set_minimized(window->xdg_toplevel);
}

void
window_set_user_data(struct window *window, void *data)
{
	window->user_data = data;
}

void *
window_get_user_data(struct window *window)
{
	return window->user_data;
}

void
window_set_key_handler(struct window *window,
		       window_key_handler_t handler)
{
	window->key_handler = handler;
}

void
window_set_text_input_handler(struct window *window,
			      window_text_input_handler_t handler)
{
	if (window != NULL)
		window->text_input_handler = handler;
}

void
window_text_input_enable(struct window *window, bool enabled)
{
	if (window == NULL)
		return;

	pthread_mutex_lock(&window->text_input_lock);
	window->text_input_want_enabled = enabled;
	if (enabled)
		window->text_input_enable_serial++;
	pthread_mutex_unlock(&window->text_input_lock);

	display_trigger_redraw(window->display, NULL, NULL, NULL);
}

void
window_text_input_set_caret_rect(struct window *window, int32_t x,
	int32_t y, int32_t width, int32_t height)
{
	if (window == NULL)
		return;

	pthread_mutex_lock(&window->text_input_lock);
	window->text_input_caret_valid = true;
	window->text_input_caret_x = x;
	window->text_input_caret_y = y;
	window->text_input_caret_width = width;
	window->text_input_caret_height = height;
	pthread_mutex_unlock(&window->text_input_lock);

	display_trigger_redraw(window->display, NULL, NULL, NULL);
}

void
window_text_input_cancel(struct window *window)
{
	if (window == NULL)
		return;

	pthread_mutex_lock(&window->text_input_lock);
	if (window->text_input_want_enabled)
		window->text_input_enable_serial++;
	pthread_mutex_unlock(&window->text_input_lock);

	display_trigger_redraw(window->display, NULL, NULL, NULL);
}

bool
display_supports_text_input(struct display *display)
{
	return display != NULL && display->text_input_manager != NULL;
}

void
window_set_keyboard_focus_handler(struct window *window,
				  window_keyboard_focus_handler_t handler)
{
	window->keyboard_focus_handler = handler;
}

void
window_set_focus_handler(struct window *window,
			 void (*handler)(struct window*, bool, void*),
			 void *user_data)
{
	window->focus_handler = handler;
	window->focus_user_data = user_data;
}

void
window_set_data_handler(struct window *window, window_data_handler_t handler)
{
	window->data_handler = handler;
}

void
window_set_drop_handler(struct window *window, window_drop_handler_t handler)
{
	window->drop_handler = handler;
}

void
window_set_drag_end_handler(struct window *window,
			    window_drag_end_handler_t handler)
{
	window->drag_end_handler = handler;
}

void
window_set_close_handler(struct window *window,
			 window_close_handler_t handler)
{
	window->close_handler = handler;
}

void
window_set_fullscreen_handler(struct window *window,
			      window_fullscreen_handler_t handler)
{
	window->fullscreen_handler = handler;
}

void
window_set_output_handler(struct window *window,
			  window_output_handler_t handler)
{
	window->output_handler = handler;
}

void
window_set_state_changed_handler(struct window *window,
				 window_state_changed_handler_t handler)
{
	window->state_changed_handler = handler;
}

void
window_set_pointer_locked_handler(struct window *window,
				  locked_pointer_locked_handler_t locked,
				  locked_pointer_unlocked_handler_t unlocked)
{
	window->pointer_unlocked_handler = unlocked;
	window->pointer_locked_handler = locked;
}

void
window_set_pointer_confined_handler(struct window *window,
				    confined_pointer_confined_handler_t confined,
				    confined_pointer_unconfined_handler_t unconfined)
{
	window->pointer_confined_handler = confined;
	window->pointer_unconfined_handler = unconfined;
}

void
window_set_locked_pointer_motion_handler(struct window *window,
					 window_locked_pointer_motion_handler_t handler)
{
	window->locked_pointer_motion_handler = handler;
}

void
window_set_look(struct window *window, uint32_t look)
{
	if (window == NULL)
		return;

	window->look = look;
	window->desktop_mode = window->look == COSMOE_WINDOW_LOOK_DESKTOP
		&& window->feel == COSMOE_WINDOW_FEEL_DESKTOP;
}

void
window_set_feel(struct window *window, uint32_t feel)
{
	if (window == NULL)
		return;

	window->feel = feel;
	window->desktop_mode = window->look == COSMOE_WINDOW_LOOK_DESKTOP
		&& window->feel == COSMOE_WINDOW_FEEL_DESKTOP;
	window_toggle_always_on_top(window,
		window->feel == COSMOE_WINDOW_FEEL_FLOATING_APP);
}

void
window_toggle_always_on_top(struct window *window, int enabled)
{
	if (window == NULL || window->always_on_top == (enabled != 0))
		return;

	window->always_on_top = enabled != 0;
	if (window->xdg_toplevel != NULL) {
		window->last_parent = (struct window *)-1;
		window_sync_parent(window);
		wl_surface_commit(window->main_surface->surface);
	}
}

void
window_set_desktop_mode(struct window *window, int enabled)
{
	if (window == NULL)
		return;

	window->desktop_mode = enabled ? 1 : 0;
}

int
window_is_desktop_mode(struct window *window)
{
	return window != NULL ? window->desktop_mode : 0;
}

void
window_set_shadow(struct window *window)
{
	if (window->frame != NULL && window->frame->frame != NULL)
		frame_unset_flag(window->frame->frame, FRAME_FLAG_NO_SHADOW);
}

void
window_unset_shadow(struct window *window)
{
	if (window->frame != NULL && window->frame->frame != NULL)
		frame_set_flag(window->frame->frame, FRAME_FLAG_NO_SHADOW);
}

void
window_set_title(struct window *window, const char *title)
{
	free(window->title);
	window->title = strdup(title);
	if (window->frame != NULL && window->frame->frame != NULL) {
		frame_set_title(window->frame->frame, title);
		widget_schedule_redraw(window->frame->widget);
	}
	if (window->xdg_toplevel)
		xdg_toplevel_set_title(window->xdg_toplevel, title);
}

const char *
window_get_title(struct window *window)
{
	return window->title;
}

static const char*
normalize_wayland_appid(const char* appid)
{
	if (appid == NULL)
		return NULL;

	if (strncmp(appid, "application/", 12) == 0)
		return appid + 12;

	return appid;
}

void
window_set_appid(struct window *window, const char *appid)
{
	const char *normalized_appid;

	assert(!window->appid);
	normalized_appid = normalize_wayland_appid(appid);
	window->appid = strdup(normalized_appid);

	if (window->xdg_toplevel)
		xdg_toplevel_set_app_id(window->xdg_toplevel, window->appid);
}

const char *
window_get_appid(struct window *window)
{
	return window->appid;
}

void
window_set_text_cursor_position(struct window *window, int32_t x, int32_t y)
{
	struct text_cursor_position *text_cursor_position =
					window->display->text_cursor_position;

	if (!text_cursor_position)
		return;

	text_cursor_position_notify(text_cursor_position,
				    window->main_surface->surface,
				    wl_fixed_from_int(x),
				    wl_fixed_from_int(y));
}

static void
relative_pointer_handle_motion(void *data, struct zwp_relative_pointer_v1 *pointer,
			       uint32_t utime_hi,
			       uint32_t utime_lo,
			       wl_fixed_t dx,
			       wl_fixed_t dy,
			       wl_fixed_t dx_unaccel,
			       wl_fixed_t dy_unaccel)
{
	struct input *input = data;
	struct window *window = input->pointer_focus;
	uint32_t ms = u64_from_u32s(utime_hi, utime_lo) / 1000;

	if (window->locked_pointer_motion_handler &&
	    window->pointer_locked) {
		window->locked_pointer_motion_handler(
			window, input, ms,
			wl_fixed_to_double(dx),
			wl_fixed_to_double(dy),
			window->user_data);
	}
}

static const struct zwp_relative_pointer_v1_listener relative_pointer_listener = {
	relative_pointer_handle_motion,
};

static void
locked_pointer_locked(void *data,
		      struct zwp_locked_pointer_v1 *locked_pointer)
{
	struct input *input = data;
	struct window *window = input->locked_window;

	if (!window)
		return;

	window->pointer_locked = true;

	if (window->pointer_locked_handler) {
		window->pointer_locked_handler(window,
					       input,
					       window->user_data);
	}
}

static void
locked_pointer_unlocked(void *data,
			struct zwp_locked_pointer_v1 *locked_pointer)
{
	struct input *input = data;
	struct window *window = input->locked_window;

	if (!window)
		return;

	window_unlock_pointer(window);

	input->locked_window = NULL;

	if (window->pointer_unlocked_handler) {
		window->pointer_unlocked_handler(window,
						 input,
						 window->user_data);
	}
}

static const struct zwp_locked_pointer_v1_listener locked_pointer_listener = {
	locked_pointer_locked,
	locked_pointer_unlocked,
};

int
window_lock_pointer(struct window *window, struct input *input)
{
	struct zwp_relative_pointer_manager_v1 *relative_pointer_manager =
		window->display->relative_pointer_manager;
	struct zwp_pointer_constraints_v1 *pointer_constraints =
		window->display->pointer_constraints;
	struct zwp_relative_pointer_v1 *relative_pointer;
	struct zwp_locked_pointer_v1 *locked_pointer;

	if (!window->display->relative_pointer_manager)
		return -1;

	if (!window->display->pointer_constraints)
		return -1;

	if (window->locked_pointer)
		return -1;

	if (window->confined_pointer)
		return -1;

	if (!input->pointer)
		return -1;

	relative_pointer = zwp_relative_pointer_manager_v1_get_relative_pointer(
		relative_pointer_manager, input->pointer);
	zwp_relative_pointer_v1_add_listener(relative_pointer,
					     &relative_pointer_listener,
					     input);

	locked_pointer =
		zwp_pointer_constraints_v1_lock_pointer(pointer_constraints,
							window->main_surface->surface,
							input->pointer,
							NULL,
							ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT);
	zwp_locked_pointer_v1_add_listener(locked_pointer,
					   &locked_pointer_listener,
					   input);

	window->locked_pointer = locked_pointer;
	window->relative_pointer = relative_pointer;
	input->locked_window = window;

	return 0;
}

void
window_unlock_pointer(struct window *window)
{
	if (!window->locked_pointer)
		return;

	zwp_locked_pointer_v1_destroy(window->locked_pointer);
	zwp_relative_pointer_v1_destroy(window->relative_pointer);
	window->locked_pointer = NULL;
	window->relative_pointer = NULL;
	window->pointer_locked = false;
}

void
widget_set_locked_pointer_cursor_hint(struct widget *widget,
				      float x, float y)
{
	struct window *window = widget->window;

	if (!window->locked_pointer)
		return;

	zwp_locked_pointer_v1_set_cursor_position_hint(window->locked_pointer,
						       wl_fixed_from_double(x),
						       wl_fixed_from_double(y));
	wl_surface_commit(window->main_surface->surface);
}

static void
confined_pointer_confined(void *data,
			  struct zwp_confined_pointer_v1 *confined_pointer)
{
	struct input *input = data;
	struct window *window = input->confined_window;

	if (!window)
		return;

	window->confined = true;

	if (window->pointer_confined_handler) {
		window->pointer_confined_handler(window,
						 input,
						 window->user_data);
	}
}

static void
confined_pointer_unconfined(void *data,
			    struct zwp_confined_pointer_v1 *confined_pointer)
{
	struct input *input = data;
	struct window *window = input->confined_window;

	if (!window)
		return;

	window_unconfine_pointer(window);

	window->confined = false;
	input->confined_window = NULL;

	if (window->pointer_unconfined_handler) {
		window->pointer_unconfined_handler(window,
						   input,
						   window->user_data);
	}
}

static const struct zwp_confined_pointer_v1_listener confined_pointer_listener = {
	confined_pointer_confined,
	confined_pointer_unconfined,
};

int
window_confine_pointer_to_rectangles(struct window *window,
				     struct input *input,
				     struct rectangle *rectangles,
				     int num_rectangles)
{
	struct zwp_pointer_constraints_v1 *pointer_constraints =
		window->display->pointer_constraints;
	struct zwp_confined_pointer_v1 *confined_pointer;
	struct wl_compositor *compositor = window->display->compositor;
	struct wl_region *region = NULL;
	int i;

	if (!window->display->pointer_constraints)
		return -1;

	if (window->locked_pointer)
		return -1;

	if (window->confined_pointer)
		return -1;

	if (!input->pointer)
		return -1;

	if (num_rectangles >= 1) {
		region = wl_compositor_create_region(compositor);
		for (i = 0; i < num_rectangles; i++) {
			wl_region_add(region,
				      rectangles[i].x,
				      rectangles[i].y,
				      rectangles[i].width,
				      rectangles[i].height);
		}
	}

	confined_pointer =
		zwp_pointer_constraints_v1_confine_pointer(pointer_constraints,
							   window->main_surface->surface,
							   input->pointer,
							   region,
							   ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT);
	if (region)
		wl_region_destroy(region);

	zwp_confined_pointer_v1_add_listener(confined_pointer,
					     &confined_pointer_listener,
					     input);

	window->confined_pointer = confined_pointer;
	window->confined_widget = NULL;
	input->confined_window = window;

	return 0;
}

void
window_update_confine_rectangles(struct window *window,
				 struct rectangle *rectangles,
				 int num_rectangles)
{
	struct wl_compositor *compositor = window->display->compositor;
	struct wl_region *region;
	int i;

	region = wl_compositor_create_region(compositor);
	for (i = 0; i < num_rectangles; i++) {
		wl_region_add(region,
			      rectangles[i].x,
			      rectangles[i].y,
			      rectangles[i].width,
			      rectangles[i].height);
	}

	zwp_confined_pointer_v1_set_region(window->confined_pointer, region);

	wl_region_destroy(region);
}

int
window_confine_pointer_to_widget(struct window *window,
				 struct widget *widget,
				 struct input *input)
{
	int ret;

	if (widget) {
		ret = window_confine_pointer_to_rectangles(window,
							   input,
							   &widget->allocation,
							   1);
		window->confined_widget = widget;
		return ret;
	} else {
		return window_confine_pointer_to_rectangles(window,
							    input,
							    NULL,
							    0);
	}
}

void
window_unconfine_pointer(struct window *window)
{
	if (!window->confined_pointer)
		return;

	zwp_confined_pointer_v1_destroy(window->confined_pointer);
	window->confined_pointer = NULL;
	window->confined = false;
}

static void
surface_enter(void *data,
	      struct wl_surface *wl_surface, struct wl_output *wl_output)
{
	struct window *window = data;
	struct output *output;
	struct output *output_found = NULL;
	struct window_output *window_output;

	wl_list_for_each(output, &window->display->output_list, link) {
		if (output->output == wl_output) {
			output_found = output;
			break;
		}
	}

	if (!output_found)
		return;

	window_output = xmalloc(sizeof *window_output);
	window_output->output = output_found;

	wl_list_insert (&window->window_output_list, &window_output->link);

	if (window->output_handler)
		window->output_handler(window, output_found, 1,
				       window->user_data);
}

static void
surface_leave(void *data,
	      struct wl_surface *wl_surface, struct wl_output *output)
{
	struct window *window = data;
	struct window_output *window_output;
	struct window_output *window_output_found = NULL;

	wl_list_for_each(window_output, &window->window_output_list, link) {
		if (window_output->output->output == output) {
			window_output_found = window_output;
			break;
		}
	}

	if (window_output_found) {
		wl_list_remove(&window_output_found->link);

		if (window->output_handler)
			window->output_handler(window, window_output->output,
					       0, window->user_data);

		free(window_output_found);
	}
}

static const struct wl_surface_listener surface_listener = {
	surface_enter,
	surface_leave
};

static void
surface_preferred_scale(void *data,
	struct wp_fractional_scale_v1 *fractional_scale, uint32_t scale)
{
	struct surface *surface = data;
	int32_t scale_percent;

	(void)fractional_scale;

	if (surface == NULL || scale == 0)
		return;

	scale_percent = (int32_t)((scale * 100 + 60) / 120);
	surface->preferred_scale_percent = scale_percent_clamp(scale_percent);
	window_schedule_redraw(surface->window);
}

static const struct wp_fractional_scale_v1_listener fractional_scale_listener = {
	surface_preferred_scale
};

static struct surface *
surface_create(struct window *window)
{
	struct display *display = window->display;
	struct surface *surface;

	surface = xzalloc(sizeof *surface);
	surface->window = window;
	surface->surface = wl_compositor_create_surface(display->compositor);
	surface->buffer_scale = 1;
	surface->scale_percent = 100;
	surface->preferred_scale_percent = 0;
	wl_surface_add_listener(surface->surface, &surface_listener, window);
	if (display->fractional_scale_manager != NULL) {
		surface->fractional_scale =
			wp_fractional_scale_manager_v1_get_fractional_scale(
				display->fractional_scale_manager, surface->surface);
		wp_fractional_scale_v1_add_listener(surface->fractional_scale,
			&fractional_scale_listener, surface);
	}

	wl_list_insert(&window->subsurface_list, &surface->link);
	surface->viewport = NULL;

	return surface;
}

static enum window_buffer_type
get_preferred_buffer_type(struct display *display)
{
	return WINDOW_BUFFER_TYPE_SHM;
}

static struct window *
window_create_internal(struct display *display, int custom)
{
	struct window *window;
	struct surface *surface;

	window = xzalloc(sizeof *window);
	pthread_mutex_init(&window->text_input_lock, NULL);
	wl_list_init(&window->subsurface_list);
	window->display = display;
	window->cosmoe_flags = 0;
	window->panel_placement = COSMOE_PANEL_PLACEMENT_LEFT_TOP;
	window->look = 0;
	window->feel = 0;
	window->desktop_mode = 0;

	surface = surface_create(window);
	window->main_surface = surface;

	assert(custom || display->xdg_shell);

	window->custom = custom;

	surface->buffer_type = get_preferred_buffer_type(display);

	wl_surface_set_user_data(surface->surface, window);
	wl_list_insert(display->window_list.prev, &window->link);
	wl_list_init(&window->redraw_task.link);

	wl_list_init (&window->window_output_list);

	/* Windows start hidden - call window_show() to map them */
	window->hidden = 1;
	window->redraw_inhibited = 1;

	return window;
}

struct window *
window_create(struct display *display)
{
	/* Window is created hidden (no xdg_surface/toplevel yet).
	 * Call window_show() to map it on screen. */
	return window_create_internal(display, 0);
}

void
window_show(struct window *window)
{
	if (!window->hidden)
		return;

	if (window->desktop_mode && window->display->layer_shell && !window->custom) {
		const char *desktopNamespace = window->appid != NULL && window->appid[0] != '\0'
			? window->appid : "cosmoe-desktop";

		window->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
			window->display->layer_shell, window->main_surface->surface,
			NULL, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, desktopNamespace);
		abort_oom_if_null(window->layer_surface);

		zwlr_layer_surface_v1_add_listener(window->layer_surface,
			&layer_surface_listener, window);
		window_apply_desktop_state(window);

		window->last_parent = NULL;
		memset(&window->last_geometry, 0, sizeof(window->last_geometry));
		window_inhibit_redraw(window);
		wl_surface_commit(window->main_surface->surface);
	} else if (window_uses_panel(window) && window->display->layer_shell && !window->custom) {
		const char *panelNamespace = window->appid != NULL && window->appid[0] != '\0'
			? window->appid : COSMOE_PANEL_NAMESPACE;

		window->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
			window->display->layer_shell, window->main_surface->surface,
			NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, panelNamespace);
		abort_oom_if_null(window->layer_surface);

		zwlr_layer_surface_v1_add_listener(window->layer_surface,
			&layer_surface_listener, window);
		window_apply_panel_state(window);

		window->last_parent = NULL;
		memset(&window->last_geometry, 0, sizeof(window->last_geometry));
		window_inhibit_redraw(window);
		wl_surface_commit(window->main_surface->surface);
	} else if (window_uses_panel(window) && !window->custom) {
		fprintf(stderr,
			"Wayland: panel window requested, but compositor (Mutter?) does not expose "
			"zwlr_layer_shell_v1; falling back to xdg_toplevel (edge anchoring unavailable)\n");
	} else if (window->display->xdg_shell && !window->custom) {
		if (window->desktop_mode && window->display->layer_shell == NULL) {
			fprintf(stderr,
				"Wayland: desktop window requested, but compositor does not expose "
				"zwlr_layer_shell_v1; falling back to xdg_toplevel "
				"(back-most ordering unavailable)\n");
		}

		/* Create xdg_surface and xdg_toplevel from the existing wl_surface */
		window->xdg_surface =
			xdg_wm_base_get_xdg_surface(window->display->xdg_shell,
						    window->main_surface->surface);
		abort_oom_if_null(window->xdg_surface);

		xdg_surface_add_listener(window->xdg_surface,
					 &xdg_surface_listener, window);

		window->xdg_toplevel =
			xdg_surface_get_toplevel(window->xdg_surface);
		abort_oom_if_null(window->xdg_toplevel);

		xdg_toplevel_add_listener(window->xdg_toplevel,
					  &xdg_toplevel_listener, window);

		if (window->display->decoration_manager != NULL) {
			window->xdg_toplevel_decoration =
				zxdg_decoration_manager_v1_get_toplevel_decoration(
					window->display->decoration_manager,
					window->xdg_toplevel);
			abort_oom_if_null(window->xdg_toplevel_decoration);
			zxdg_toplevel_decoration_v1_add_listener(
				window->xdg_toplevel_decoration,
				&toplevel_decoration_listener, window);
			zxdg_toplevel_decoration_v1_set_mode(
				window->xdg_toplevel_decoration,
				window->desktop_mode
					? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
					: ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
		}

		/* Re-apply saved properties */
		if (window->title)
			xdg_toplevel_set_title(window->xdg_toplevel, window->title);
		if (window->appid)
			xdg_toplevel_set_app_id(window->xdg_toplevel, window->appid);
		if (window->desktop_mode)
			xdg_toplevel_set_fullscreen(window->xdg_toplevel, NULL);

		/* Force window_sync_parent / window_sync_geometry to re-send after configure */
		window->last_parent = NULL;
		memset(&window->last_geometry, 0, sizeof(window->last_geometry));

		/* Stay inhibited until the compositor sends configure */
		window_inhibit_redraw(window);

		/* Commit to trigger the compositor to configure the surface */
		wl_surface_commit(window->main_surface->surface);
	} else {
		/* Custom/popup window: xdg objects already created in window_popup_create,
		 * including a wl_surface_commit that is still pending in the client's
		 * outgoing buffer. Set hidden=0 and redraw_needed=1 so that when
		 * xdg_surface::configure fires -> window_uninhibit_redraw it sees
		 * redraw_needed and schedules idle_redraw. Do NOT clear redraw_inhibited
		 * here — let xdg_surface_handle_configure do it via window_uninhibit_redraw
		 * so we never commit a buffer before ack_configure.
		 * Wake the display thread's epoll_wait so it flushes the pending commit
		 * to the compositor on its next iteration (safe: only writes to pipe). */
		DBG("window_show: popup - setting hidden=0, redraw_needed=1, waking display thread\n");
		window->hidden = 0;
		window->redraw_needed = 1;
		display_trigger_redraw(window->display, NULL, NULL, NULL);
	}

	window->hidden = 0;
}

void
window_hide(struct window *window)
{
	if (window->hidden)
		return;

	/* Mark hidden before tearing down xdg roles so any in-flight close events
	 * are treated as stale and ignored. */
	window->hidden = 1;

	/* Stop any pending redraws */
	window_inhibit_redraw(window);

	/* Cancel any pending frame callback so it doesn't fire after hide */
	if (window->main_surface->frame_cb) {
		wl_callback_destroy(window->main_surface->frame_cb);
		window->main_surface->frame_cb = NULL;
	}

	/* For toplevel windows, destroy the xdg role objects to unmap them.
	 * For popup/menu windows, keep the popup role alive until popup_done or
	 * deferred destroy so Mutter's popup stack can unwind in compositor order. */
	if (window->xdg_popup == NULL) {
		window_destroy_layer_surface(window);
		if (window->xdg_toplevel_decoration) {
			wl_proxy_set_user_data((struct wl_proxy *)window->xdg_toplevel_decoration, NULL);
			zxdg_toplevel_decoration_v1_destroy(window->xdg_toplevel_decoration);
			window->xdg_toplevel_decoration = NULL;
			window->decoration_mode = 0;
		}
		if (window->xdg_toplevel) {
			wl_proxy_set_user_data((struct wl_proxy *)window->xdg_toplevel, NULL);
			xdg_toplevel_destroy(window->xdg_toplevel);
			window->xdg_toplevel = NULL;
		}
		if (window->xdg_surface) {
			wl_proxy_set_user_data((struct wl_proxy *)window->xdg_surface, NULL);
			xdg_surface_destroy(window->xdg_surface);
			window->xdg_surface = NULL;
		}
	}

	/* Detach the buffer and commit - frees compositor-side buffer while hidden */
	wl_surface_attach(window->main_surface->surface, NULL, 0, 0);
	wl_surface_commit(window->main_surface->surface);
}

struct window *
window_create_custom(struct display *display)
{
	return window_create_internal(display, 1);
}


struct window *
window_popup_create(struct display *display, struct window *parent_window, int x, int y,
		    int width, int height)
{
	struct window *window;
	struct xdg_positioner *positioner;
	struct input *input;
	struct rectangle parent_geometry;
	struct wl_seat *grab_seat = NULL;
	uint32_t grab_serial = 0;
	enum xdg_positioner_anchor nested_anchor = XDG_POSITIONER_ANCHOR_TOP_LEFT;
	enum xdg_positioner_gravity nested_gravity = XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT;
	int parent_interior_x = 0;
	int parent_interior_y = 0;
	int parent_width = 0;
	int parent_height = 0;
	int anchor_x = x;
	int anchor_y = y;
	int anchor_width = 1;

	/* Create a custom window (undecorated) for popups/tooltips */
	window = window_create_internal(display, 1);
	if (window == NULL)
		return NULL;

	/* Store the requested position */
	window->x = x;
	window->y = y;
	window->popup_parent = parent_window;
	
	/* If no parent or no xdg_shell support, return basic window */
	if (!parent_window || !display->xdg_shell) {
		return window;
	}
	
	/* Create xdg_surface immediately (like window_show_menu does) */
	window->xdg_surface =
		xdg_wm_base_get_xdg_surface(display->xdg_shell,
					    window->main_surface->surface);
	if (!window->xdg_surface) {
		window_destroy(window);
		return NULL;
	}

	xdg_surface_add_listener(window->xdg_surface,
				 &xdg_surface_listener, window);

	/* Create positioner for popup positioning (relative to parent) */
	positioner = xdg_wm_base_create_positioner(display->xdg_shell);
	if (!positioner) {
		window_destroy(window);
		return NULL;
	}

	/* popup x/y are already in the parent content coordinate space from
	 * AS_CREATE_POPUP_WINDOW; do not add frame interior offsets here. */

	/* Use requested popup content size from AS_CREATE_POPUP_WINDOW.
	 * Fallback to conservative defaults when dimensions are not yet known. */
	if (width <= 0)
		width = 200;
	if (height <= 0)
		height = 120;

	memset(&parent_geometry, 0, sizeof(parent_geometry));
	if (parent_window->main_surface != NULL) {
		parent_width = parent_window->main_surface->allocation.width;
		parent_height = parent_window->main_surface->allocation.height;
	}

	/* AS_CREATE_POPUP_WINDOW passes popup coordinates relative to the parent
	 * content area. xdg_positioner anchor rects, however, are relative to the
	 * parent window geometry. For client-side-decorated parents, convert from
	 * content coordinates to geometry-relative coordinates using the frame
	 * interior offset, excluding any shadow margin already omitted from the
	 * window geometry. */
	window_get_geometry(parent_window, &parent_geometry);
	if (parent_window->frame != NULL && parent_window->frame->frame != NULL) {
		frame_interior(parent_window->frame->frame, &parent_interior_x,
			&parent_interior_y, NULL, NULL);
		anchor_x += parent_interior_x - parent_geometry.x;
		anchor_y += parent_interior_y - parent_geometry.y;
	}

	if ((parent_window->xdg_popup != NULL || parent_window->layer_surface != NULL)
		&& parent_width > 0 && parent_height > 0) {
		if (anchor_x < 0) {
			anchor_x = 0;
			nested_anchor = XDG_POSITIONER_ANCHOR_TOP_LEFT;
			nested_gravity = XDG_POSITIONER_GRAVITY_BOTTOM_LEFT;
		} else if (anchor_x >= parent_width) {
			/* A submenu beside its item. Anchored to the parent's whole
			 * width, a flip puts it beside the parent's other edge rather
			 * than over the parent. It opens to the side the parent opened
			 * to, as Haiku's frameShiftedLeft keeps a cascade going one way:
			 * the Deskbar's menu opens left of the Deskbar, and so do its
			 * submenus (and ZSnake's path steps down one way). */
			anchor_x = 0;
			anchor_width = parent_width;
			if (parent_window->xdg_popup != NULL
			    && parent_window->popup_placed
			    && parent_window->popup_x < 0) {
				nested_anchor = XDG_POSITIONER_ANCHOR_TOP_LEFT;
				nested_gravity = XDG_POSITIONER_GRAVITY_BOTTOM_LEFT;
			} else {
				nested_anchor = XDG_POSITIONER_ANCHOR_TOP_RIGHT;
				nested_gravity = XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT;
			}
		}

		if (anchor_y < 0) {
			anchor_y = 0;
			if (nested_gravity == XDG_POSITIONER_GRAVITY_BOTTOM_LEFT)
				nested_gravity = XDG_POSITIONER_GRAVITY_TOP_LEFT;
			else
				nested_gravity = XDG_POSITIONER_GRAVITY_TOP_RIGHT;
		}
	}

	xdg_positioner_set_size(positioner, width, height);
	xdg_positioner_set_anchor_rect(positioner, anchor_x, anchor_y,
		anchor_width, 1);

	if (parent_window->xdg_popup != NULL || parent_window->layer_surface != NULL) {
		xdg_positioner_set_anchor(positioner, nested_anchor);
		xdg_positioner_set_gravity(positioner, nested_gravity);
	} else {
		xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
		xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
	}
	/* Wayland does not expose a toplevel's global position, so the Interface
	 * Kit cannot reliably clip menus in screen coordinates. Let the compositor
	 * flip or slide the popup into the available vertical space and constrain
	 * its height when necessary. */
	xdg_positioner_set_constraint_adjustment(positioner,
		XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);

	/* Create xdg_popup (like window_show_menu does) */
	window->xdg_popup = xdg_surface_get_popup(window->xdg_surface,
					  parent_window->layer_surface != NULL
						? NULL
						: parent_window->xdg_surface,
					  positioner);
	xdg_positioner_destroy(positioner);
	
	if (!window->xdg_popup) {
		window_destroy(window);
		return NULL;
	}

	if (parent_window->layer_surface != NULL)
		zwlr_layer_surface_v1_get_popup(parent_window->layer_surface,
			window->xdg_popup);

	/* Propagate the original popup grab serial down the popup tree. Nested
	 * submenu popups are created on hover, where the current display serial is
	 * typically no longer a valid popup grab serial on Mutter. */
	if (parent_window != NULL && parent_window->xdg_popup != NULL
		&& parent_window->popup_grab_seat != NULL
		&& parent_window->popup_grab_serial != 0) {
		grab_seat = parent_window->popup_grab_seat;
		grab_serial = parent_window->popup_grab_serial;
	} else {
		wl_list_for_each(input, &display->input_list, link) {
			if (input->seat == NULL || input->drag_serial == 0)
				continue;

			/* Grab with the button-press serial. display->serial is also
			 * updated for motion and is rejected by the compositor. */
			grab_seat = input->seat;
			grab_serial = input->drag_serial;
			break;
		}
	}

	window->popup_grab_seat = grab_seat;
	window->popup_grab_serial = grab_serial;

	/* Nested submenus belong to the existing popup chain via their popup
	 * parent relationship; issuing an additional xdg_popup_grab here with an
	 * older serial is accepted by Mutter but can trigger a Wayland protocol
	 * disconnect on Weston. Keep the propagated seat/serial for bookkeeping,
	 * but only the top-level popup/menu should establish the explicit grab. */

	{
		struct popup_callback_data *popup_callback_data =
			window_get_popup_callback_data(window);
		abort_oom_if_null(popup_callback_data);
		popup_callback_data->menu = window->popup_menu;
		xdg_popup_add_listener(window->xdg_popup,
			       &xdg_popup_listener, popup_callback_data);
	}

	/* Commit to trigger configure event from compositor, which via
	 * xdg_surface_handle_configure -> window_uninhibit_redraw will schedule
	 * the first redraw once window_show() is called. */
	window_inhibit_redraw(window);
	wl_surface_commit(window->main_surface->surface);

	return window;
}

/* Find a window by its BWindow object token */
struct window *
display_find_window_by_token(struct display *display, int32_t token)
{
	struct window *window;
	if (!display || token < 0)
		return NULL;
	wl_list_for_each(window, &display->window_list, link) {
		if (window->token == token)
			return window;
	}
	return NULL;
}

void
window_set_token(struct window *window, int32_t token)
{
	if (window)
		window->token = token;
}

void
window_get_position(struct window *window, int *x, int *y)
{
	if (!x || !y)
		return;

	/* For Wayland, return 0,0 as a consistent backend choice: compositor
	   coordinates aren't directly exposed in a global root coordinate system
	   accessible to clients. */
	*x = 0;
	*y = 0;
}

void
window_get_decorator_size(struct window *window, int *borderWidth, int *tabHeight)
{
	/* Wayland does not provide explicit frame extents; use the defined
	   approximate values for the content decoration offsets (top/left). */
	(void)window;
}

int
window_is_custom(struct window *window)
{
	return window ? window->custom : 0;
}

int
window_uses_panel(struct window *window)
{
	return window ? window_uses_panel_flags(window->cosmoe_flags) : 0;
}

int
window_uses_client_side_decorations(struct window *window)
{
	if (window == NULL || window->custom || window_uses_panel(window)
		|| window->desktop_mode) {
		return 0;
	}

	return window->frame != NULL && window->frame->frame != NULL;
}

void
window_set_flags(struct window *window, uint32_t flags)
{
	if (window == NULL)
		return;

	window->cosmoe_flags = flags;
	window->panel_placement = window_panel_placement_from_flags(flags);

	if (window->frame != NULL && window->frame->frame != NULL) {
		if (flags & COSMOE_WINDOW_FLAG_NOT_RESIZABLE)
			frame_set_flag(window->frame->frame, FRAME_FLAG_NO_RESIZE);
		else
			frame_unset_flag(window->frame->frame, FRAME_FLAG_NO_RESIZE);
		window_frame_disable_client_side_decorations(window);
		window_frame_enable_client_side_decorations(window);
	}
	if (window->layer_surface != NULL) {
		if (window->desktop_mode)
			window_apply_desktop_state(window);
		else
			window_apply_panel_state(window);
		wl_surface_commit(window->main_surface->surface);
	}
}

void
window_set_parent(struct window *window,
		  struct window *parent_window)
{
	window->parent = parent_window;
	window_sync_parent(window);
}

void
cosmoe_window_set_parent_handles(cosmoe_window_t window_handle, cosmoe_window_t parent_handle)
{
	struct window *window = (struct window *)window_handle;
	struct window *parent = (struct window *)parent_handle;
	
	if (window && parent) {
		window_set_parent(window, parent);
	}
}

struct window *
window_get_parent(struct window *window)
{
	return window->parent;
}

static void
menu_set_item(struct menu *menu, int sy)
{
	int32_t x, y, width, height;
	int next;

	frame_interior(menu->frame, &x, &y, &width, &height);
	next = (sy - y) / 20;
	if (menu->current != next) {
		menu->current = next;
		widget_schedule_redraw(menu->widget);
	}
}

static int
menu_motion_handler(struct widget *widget,
		    struct input *input, uint32_t time,
		    float x, float y, void *data)
{
	struct menu *menu = data;

	if (widget == menu->widget)
		menu_set_item(data, y);

	return CURSOR_LEFT_PTR;
}

static int
menu_enter_handler(struct widget *widget,
		   struct input *input, float x, float y, void *data)
{
	struct menu *menu = data;

	if (widget == menu->widget)
		menu_set_item(data, y);

	return CURSOR_LEFT_PTR;
}

static void
menu_leave_handler(struct widget *widget, struct input *input, void *data)
{
	struct menu *menu = data;

	if (widget == menu->widget)
		menu_set_item(data, -200);
}

static void
menu_button_handler(struct widget *widget,
		    struct input *input, uint32_t time,
		    uint32_t button, enum wl_pointer_button_state state,
		    void *data)

{
	struct menu *menu = data;

	if (state == WL_POINTER_BUTTON_STATE_RELEASED &&
	    (menu->release_count > 0 || time - menu->time > 500)) {
		/* Either release after press-drag-release or
		 * click-motion-click. */
		menu->func(menu->user_data, input, menu->current);
		input_ungrab(menu->input);
		menu_destroy(menu);
	} else if (state == WL_POINTER_BUTTON_STATE_RELEASED) {
		menu->release_count++;
	}
}

static void
menu_touch_up_handler(struct widget *widget,
					  struct input *input,
					  uint32_t serial,
					  uint32_t time,
					  int32_t id,
					  void *data)
{
	struct menu *menu = data;

	input_ungrab(input);
	menu_destroy(menu);
}

static void
menu_tablet_tool_up_handler(struct widget *widget, struct tablet_tool *tool,
			    void *data)
{
	struct menu *menu = data;

	input_ungrab(tool->input);
	menu_destroy(menu);
}

static void
menu_redraw_handler(struct widget *widget, void *data)
{
	cairo_t *cr;
	struct menu *menu = data;
	int32_t x, y, width, height, i;

	DBG("menu_redraw_handler: menu=%p window=%p current=%d count=%d\n",
		menu, menu != NULL ? menu->window : NULL,
		menu != NULL ? menu->current : -1,
		menu != NULL ? menu->count : -1);

	cr = widget_cairo_create(widget);

	frame_repaint(menu->frame, cr);
	frame_interior(menu->frame, &x, &y, &width, &height);

	theme_set_background_source(menu->window->display->theme,
				    cr, THEME_FRAME_ACTIVE);
	cairo_rectangle(cr, x, y, width, height);
	cairo_fill(cr);

	cairo_select_font_face(cr, "sans-serif",
			       CAIRO_FONT_SLANT_NORMAL,
			       CAIRO_FONT_WEIGHT_NORMAL);
	cairo_set_font_size(cr, 12);

	for (i = 0; i < menu->count; i++) {
		if (i == menu->current && strlen(menu->entries[i])) {
			cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
			cairo_rectangle(cr, x, y + i * 20, width, 20);
			cairo_fill(cr);
			cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
			cairo_move_to(cr, x + 10, y + i * 20 + 16);
			cairo_set_font_size(cr, 14);
			cairo_show_text(cr, menu->entries[i]);
		} else if (strlen(menu->entries[i]) == 0) {
			static const double dashes[] = {1.0};

			cairo_set_source_rgb(cr, 0.1, 0.1, 0.1);
			cairo_set_line_width(cr, 1.0);
			cairo_set_dash(cr, dashes, 1, 0);
			cairo_move_to(cr, x, y + i * 20 + 10.5);
			cairo_line_to(cr, x + width, y + i * 20 + 10.5);
			cairo_stroke(cr);
		} else {
			cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
			cairo_move_to(cr, x + 10, y + i * 20 + 16);
			cairo_show_text(cr, menu->entries[i]);
		}
	}

	cairo_destroy(cr);
}

static void
xdg_popup_handle_configure(void *data,
			   struct xdg_popup *xdg_popup,
			   int32_t x,
			   int32_t y,
			   int32_t width,
			   int32_t height)
{
	struct popup_callback_data *popup_callback_data = data;
	struct window *window;

	if (popup_callback_data == NULL)
		return;

	window = popup_callback_data->window;
	if (window == NULL)
		return;

	DBG("xdg_popup_handle_configure: x=%d y=%d w=%d h=%d\n", x, y, width, height);

	/* where the compositor placed it, for touch_window_under() */
	window->popup_x = x;
	window->popup_y = y;
	window->popup_placed = true;

	/* Use the compositor-provided size for the popup surface.
	 * If width/height are zero the compositor defers to the positioner size;
	 * we still mark resize_needed so uninhibit_redraw schedules a redraw. */
	/* x/y are popup geometry coordinates relative to the anchor rectangle;
	 * popup content allocation must remain surface-local at (0,0). */
	window->pending_allocation.x = 0;
	window->pending_allocation.y = 0;
	if (width > 0 && height > 0) {
		window->pending_allocation.width = width;
		window->pending_allocation.height = height;
	}
	/* Always trigger resize+redraw so uninhibit_redraw sees something to do */
	window->resize_needed = 1;
	window->redraw_needed = 1;
}

static void
xdg_popup_handle_popup_done(void *data, struct xdg_popup *xdg_popup)
{
	struct popup_callback_data *popup_callback_data = data;
	struct window *window;
	struct menu *menu;

	if (popup_callback_data == NULL)
		return;

	window = popup_callback_data->window;
	menu = popup_callback_data->menu;

	if (window == NULL)
		return;

	if (window->xdg_popup != xdg_popup)
		return;
	
	if (menu != NULL && menu->window == window && menu->input != NULL) {
		input_ungrab(menu->input);
		menu_destroy(menu);
		return;
	}

	/* Compositor dismissed a mapped menu. Tooltips hide themselves first,
	 * so their later popup_done is ignored. */
	if (!window->hidden
		&& (window->cosmoe_flags & COSMOE_WINDOW_FLAG_NOT_MOVABLE)
		&& window->move_start_handler != NULL) {
		window->move_start_handler(window, window->move_start_user_data);
	}
}

static const struct xdg_popup_listener xdg_popup_listener = {
	xdg_popup_handle_configure,
	xdg_popup_handle_popup_done,
};

static struct menu *
create_menu(struct display *display,
	    struct input *input, uint32_t time,
	    menu_func_t func, const char **entries, int count,
	    void *user_data)
{
	struct window *window;
	struct menu *menu;

	menu = malloc(sizeof *menu);
	if (!menu)
		return NULL;

	window = window_create_internal(display, 0);
	if (!window) {
		free(menu);
		return NULL;
	}

	menu->window = window;
	menu->window->popup_menu = menu;
	menu->window->popup_callback_data = window_get_popup_callback_data(menu->window);
	if (menu->window->popup_callback_data != NULL)
		menu->window->popup_callback_data->menu = menu;
	menu->user_data = user_data;
	menu->widget = window_add_widget(menu->window, menu);
	menu->frame = frame_create(window->display->theme, 0, 0,
	                           FRAME_BUTTON_NONE, NULL, NULL);
	abort_oom_if_null(menu->frame);
	menu->entries = entries;
	menu->count = count;
	menu->release_count = 0;
	menu->current = -1;
	menu->time = time;
	menu->func = func;
	menu->input = input;

	input_ungrab(input);

	widget_set_redraw_handler(menu->widget, menu_redraw_handler);
	widget_set_enter_handler(menu->widget, menu_enter_handler);
	widget_set_leave_handler(menu->widget, menu_leave_handler);
	widget_set_motion_handler(menu->widget, menu_motion_handler);
	widget_set_button_handler(menu->widget, menu_button_handler);
	widget_set_touch_up_handler(menu->widget, menu_touch_up_handler);
	widget_set_tablet_tool_up_handler(menu->widget, menu_tablet_tool_up_handler);

	input_grab(input, menu->widget, 0);
	frame_resize_inside(menu->frame, 200, count * 20);
	frame_set_flag(menu->frame, FRAME_FLAG_ACTIVE);
	window_schedule_resize(window, frame_width(menu->frame),
			       frame_height(menu->frame));

	return menu;
}

static struct xdg_positioner *
create_simple_positioner(struct display *display,
			 int x, int y, int w, int h)
{
	struct xdg_positioner *positioner;

	positioner = xdg_wm_base_create_positioner(display->xdg_shell);
	abort_oom_if_null(positioner);
	xdg_positioner_set_anchor_rect(positioner, x, y, 1, 1);
	xdg_positioner_set_size(positioner, w, h);
	xdg_positioner_set_anchor(positioner,
				  XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
	xdg_positioner_set_gravity(positioner,
				   XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
	xdg_positioner_set_constraint_adjustment(positioner,
		XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);

	return positioner;
}

void
window_show_menu(struct display *display,
		 struct input *input, uint32_t time, struct window *parent,
		 int32_t x, int32_t y,
		 menu_func_t func, void* user_data, const char **entries, int count)
{
	struct menu *menu;
	struct window *window;
	int32_t ix, iy;
	struct rectangle parent_geometry;
	struct xdg_positioner *positioner;

	menu = create_menu(display, input, time, func, entries, count, user_data);

	if (menu == NULL)
		return;

	window = menu->window;

	window_set_display_scale_percent(menu->window, parent->main_surface->scale_percent);
	window_set_buffer_transform (menu->window, window_get_buffer_transform (parent));

	window->x = x;
	window->y = y;

	frame_interior(menu->frame, &ix, &iy, NULL, NULL);
	window_get_geometry(parent, &parent_geometry);

	if (!display->xdg_shell)
		return;

	window->xdg_surface =
		xdg_wm_base_get_xdg_surface(display->xdg_shell,
					    window->main_surface->surface);
	abort_oom_if_null(window->xdg_surface);

	xdg_surface_add_listener(window->xdg_surface,
				 &xdg_surface_listener, window);

	positioner = create_simple_positioner(display,
					      window->x - (ix + parent_geometry.x),
					      window->y - (iy + parent_geometry.y),
					      frame_width(menu->frame),
					      frame_height(menu->frame));
	window->xdg_popup = xdg_surface_get_popup(window->xdg_surface,
					  parent->layer_surface != NULL
						? NULL
						: parent->xdg_surface,
					  positioner);
	abort_oom_if_null(window->xdg_popup);
	xdg_positioner_destroy(positioner);
	if (parent->layer_surface != NULL)
		zwlr_layer_surface_v1_get_popup(parent->layer_surface,
			window->xdg_popup);
	xdg_popup_grab(window->xdg_popup, input->seat,
		       display_get_serial(window->display));
	{
		struct popup_callback_data *popup_callback_data =
			window_get_popup_callback_data(window);
		abort_oom_if_null(popup_callback_data);
		popup_callback_data->menu = window->popup_menu;
		xdg_popup_add_listener(window->xdg_popup,
			       &xdg_popup_listener, popup_callback_data);
	}

	window_inhibit_redraw(window);

	wl_surface_commit(window->main_surface->surface);
}

void
window_set_buffer_type(struct window *window, enum window_buffer_type type)
{
	window->main_surface->buffer_type = type;
}

enum window_buffer_type
window_get_buffer_type(struct window *window)
{
	return window->main_surface->buffer_type;
}

static void
set_empty_input_region(struct widget *widget, struct display *display)
{
	struct wl_compositor *compositor;
	struct wl_surface *surface;
	struct wl_region *region;

	compositor = display_get_compositor(display);
	surface = widget_get_wl_surface(widget);
	region = wl_compositor_create_region(compositor);
	wl_surface_set_input_region(surface, region);
	wl_region_destroy(region);
}

struct widget *
window_add_subsurface(struct window *window, void *data,
		      enum subsurface_mode default_mode)
{
	struct widget *widget;
	struct surface *surface;
	struct wl_surface *parent;
	struct wl_subcompositor *subcompo = window->display->subcompositor;

	surface = surface_create(window);
	surface->buffer_type = window_get_buffer_type(window);
	widget = widget_create(window, surface, data);
	wl_list_init(&widget->link);
	surface->widget = widget;

	parent = window->main_surface->surface;
	surface->subsurface = wl_subcompositor_get_subsurface(subcompo,
							      surface->surface,
							      parent);
	surface->synchronized = 1;

	switch (default_mode) {
	case SUBSURFACE_SYNCHRONIZED:
		surface->synchronized_default = 1;
		break;
	case SUBSURFACE_DESYNCHRONIZED:
		surface->synchronized_default = 0;
		break;
	default:
		assert(!"bad enum subsurface_mode");
	}

	window->resize_needed = 1;
	window_schedule_redraw(window);

	/* Set empty input region for subsurface so input goes to parent */
	set_empty_input_region(widget, window->display);

	return widget;
}

static void
display_handle_geometry(void *data,
			struct wl_output *wl_output,
			int x, int y,
			int physical_width,
			int physical_height,
			int subpixel,
			const char *make,
			const char *model,
			int transform)
{
	struct output *output = data;

	output->allocation.x = x;
	output->allocation.y = y;
	output->transform = transform;
	output->configure_pending = 1;

	if (output->make)
		free(output->make);
	output->make = strdup(make);

	if (output->model)
		free(output->model);
	output->model = strdup(model);
}

static void
display_handle_done(void *data,
		     struct wl_output *wl_output)
{
	struct output *output = data;
	struct display *display = output->display;

	if (!output->configure_pending)
		return;

	output->configure_pending = 0;
	if (output->allocation.width == 0 && output->allocation.height == 0)
		return;

	display_notify_screen_change(display, output);
	if (display->output_configure_handler)
		(*display->output_configure_handler)(output, display->user_data);

	{
		struct window *window, *tmp;

		wl_list_for_each_safe(window, tmp, &display->window_list, link)
			window_restore_layer_surface(window);
	}
}

static void
display_handle_scale(void *data,
		     struct wl_output *wl_output,
		     int32_t scale)
{
	struct output *output = data;

	output->scale = scale;
	output->configure_pending = 1;
}

static void
display_notify_screen_change(struct display *display, struct output *changedOutput)
{
	struct window *window;

	wl_list_for_each(window, &display->window_list, link) {
		struct window_output *windowOutput;
		bool matchesOutput = changedOutput == NULL;

		if (window->screen_handler == NULL)
			continue;

		wl_list_for_each(windowOutput, &window->window_output_list, link) {
			if (windowOutput->output == changedOutput) {
				matchesOutput = true;
				break;
			}
		}

		if (matchesOutput)
			window->screen_handler(window->user_data);
	}
}

static void
display_handle_mode(void *data,
		    struct wl_output *wl_output,
		    uint32_t flags,
		    int width,
		    int height,
		    int refresh)
{
	struct output *output = data;

	if (flags & WL_OUTPUT_MODE_CURRENT) {
		output->allocation.width = width;
		output->allocation.height = height;
		output->configure_pending = 1;
	}
}

static const struct wl_output_listener output_listener = {
	display_handle_geometry,
	display_handle_mode,
	display_handle_done,
	display_handle_scale
};

static void
display_add_output(struct display *d, uint32_t id)
{
	struct output *output;

	output = xzalloc(sizeof *output);
	output->display = d;
	output->scale = 1;
	output->output =
		wl_registry_bind(d->registry, id, &wl_output_interface, 2);
	output->server_output_id = id;
	wl_list_insert(d->output_list.prev, &output->link);

	wl_output_add_listener(output->output, &output_listener, output);
}

static void
output_destroy(struct output *output)
{
	if (output->destroy_handler)
		(*output->destroy_handler)(output, output->user_data);

	wl_output_destroy(output->output);
	wl_list_remove(&output->link);
	free(output->make);
	free(output->model);
	free(output);
}

static void
display_destroy_output(struct display *d, uint32_t id)
{
	struct output *output;

	wl_list_for_each(output, &d->output_list, link) {
		if (output->server_output_id == id) {
			struct window *window;

			/* If a window was on a destroyed output, we need to
			 * make sure the output doesn't linger on the window's
			 * output list.
			 * surface_leave does nothing if the output isn't on
			 * the list, so we can call it for all windows to remove
			 * this output.
			 */
			if (output == display_get_output(d)) {
				struct rectangle screen;

				output_get_allocation(output, &screen);
				if (screen.width > 0 && screen.height > 0)
					d->last_screen = screen;
			}

			wl_list_for_each(window, &d->window_list, link) {
				bool wasOnOutput = false;
				struct window_output *windowOutput;

				wl_list_for_each(windowOutput,
					&window->window_output_list, link) {
					if (windowOutput->output == output)
						wasOnOutput = true;
				}

				surface_leave(window, NULL, output->output);

				/* No closed event comes for a layer surface
				 * whose output is gone */
				if (wasOnOutput && window->layer_surface != NULL
				    && wl_list_empty(&window->window_output_list))
					window->layer_surface_lost = 1;
			}

			output_destroy(output);
			break;
		}
	}
}

void
display_set_global_handler(struct display *display,
			   display_global_handler_t handler)
{
	struct global *global;

	display->global_handler = handler;
	if (!handler)
		return;

	wl_list_for_each(global, &display->global_list, link)
		display->global_handler(display,
					global->name, global->interface,
					global->version, display->user_data);
}

void
display_set_global_handler_remove(struct display *display,
			   display_global_handler_t remove_handler)
{
	display->global_handler_remove = remove_handler;
	if (!remove_handler)
		return;
}

void
display_set_output_configure_handler(struct display *display,
				     display_output_handler_t handler)
{
	struct output *output;

	display->output_configure_handler = handler;
	if (!handler)
		return;

	wl_list_for_each(output, &display->output_list, link) {
		if (output->allocation.width == 0 &&
		    output->allocation.height == 0)
			continue;

		(*display->output_configure_handler)(output,
						     display->user_data);
	}
}

void
window_set_move_handler(struct window *window, void (*handler)(struct window*, int, int, void*), void *user_data)
{
	if (!window)
		return;
	window->move_handler = handler;
	window->move_user_data = user_data;
}

void
window_set_move_start_handler(struct window *window,
	void (*handler)(struct window*, void*), void *user_data)
{
	if (!window)
		return;
	window->move_start_handler = handler;
	window->move_start_user_data = user_data;
}

void *window_get_focus_user_data(struct window *window)
{
	if (!window)
		return NULL;
	return window->focus_user_data;
}

void
display_get_screen_dimensions(struct display *display, struct rectangle *allocation)
{
	if (!allocation)
		return;
	allocation->x = 0;
	allocation->y = 0;
	allocation->width = 0;
	allocation->height = 0;
	if (!display)
		return;
	struct output *output = display_get_output(display);
	if (output)
		output_get_allocation(output, allocation);
	if (allocation->width > 0 && allocation->height > 0)
		return;

	/* No output: labwc removes them all while a text console has the
	 * screen. What is laid out against the screen then (Tracker's desktop
	 * icons) would pile up at 0,0 on an empty one, so give the last
	 * screen, or Haiku's default size if there was none. */
	if (display->last_screen.width > 0 && display->last_screen.height > 0) {
		*allocation = display->last_screen;
	} else {
		allocation->x = 0;
		allocation->y = 0;
		allocation->width = 1024;
		allocation->height = 768;
	}
}

void
output_set_user_data(struct output *output, void *data)
{
	output->user_data = data;
}

void *
output_get_user_data(struct output *output)
{
	return output->user_data;
}


void
window_set_screen_handler(struct window *window,
			 window_screen_handler_t handler)
{
	if (window == NULL)
		return;

	window->screen_handler = handler;
}
void
output_set_destroy_handler(struct output *output,
			   display_output_handler_t handler)
{
	output->destroy_handler = handler;
	/* FIXME: implement this, once we have way to remove outputs */
}

void
output_get_allocation(struct output *output, struct rectangle *base)
{
	struct rectangle allocation = output->allocation;

	switch (output->transform) {
	case WL_OUTPUT_TRANSFORM_90:
	case WL_OUTPUT_TRANSFORM_270:
	case WL_OUTPUT_TRANSFORM_FLIPPED_90:
	case WL_OUTPUT_TRANSFORM_FLIPPED_270:
	        /* Swap width and height */
	        allocation.width = output->allocation.height;
	        allocation.height = output->allocation.width;
	        break;
	}

	*base = allocation;
}

struct wl_output *
output_get_wl_output(struct output *output)
{
	return output->output;
}

enum wl_output_transform
output_get_transform(struct output *output)
{
	return output->transform;
}

uint32_t
output_get_scale(struct output *output)
{
	return output->scale;
}

const char *
output_get_make(struct output *output)
{
	return output->make;
}

const char *
output_get_model(struct output *output)
{
	return output->model;
}

static void
fini_xkb(struct input *input)
{
	xkb_compose_state_unref(input->xkb.compose_state);
	xkb_compose_table_unref(input->xkb.compose_table);
	xkb_state_unref(input->xkb.state);
	xkb_keymap_unref(input->xkb.keymap);
}

static void
display_add_input(struct display *d, uint32_t id, int display_seat_version)
{
	struct input *input;
	int seat_version = MIN(display_seat_version, 7);

	input = xzalloc(sizeof *input);
	input->display = d;
	input->seat = wl_registry_bind(d->registry, id, &wl_seat_interface,
				       seat_version);
	input->touch_focus = NULL;
	input->pointer_focus = NULL;
	input->keyboard_focus = NULL;
	input->seat_version = seat_version;

	wl_list_init(&input->touch_point_list);
	wl_list_insert(d->input_list.prev, &input->link);

	wl_list_init(&input->tablet_list);
	wl_list_init(&input->tablet_tool_list);

	wl_seat_add_listener(input->seat, &seat_listener, input);
	wl_seat_set_user_data(input->seat, input);

	if (d->data_device_manager) {
		input->data_device =
			wl_data_device_manager_get_data_device(d->data_device_manager,
							       input->seat);
		wl_data_device_add_listener(input->data_device,
					    &data_device_listener,
					    input);
	}

	input->pointer_surface_has_role = false;

	toytimer_init(&input->cursor_timer, CLOCK_MONOTONIC, d,
		      cursor_timer_func);

	set_repeat_info(input, 40, 400);
	toytimer_init(&input->repeat_timer, CLOCK_MONOTONIC, d,
		      keyboard_repeat_func);

	input->idle_timer_running = false;
	toytimer_init(&input->idle_timer, CLOCK_MONOTONIC, d,
		      idle_timer_func);
	toytimer_init(&input->touch_hold_timer, CLOCK_MONOTONIC, d,
		      touch_hold_timer_func);

	display_input_add_text_input(d, input);
}

static void
display_add_data_device(struct display *d, uint32_t id, int ddm_version)
{
	struct input *input;

	d->data_device_manager_version = MIN(ddm_version, 3);
	d->data_device_manager =
		wl_registry_bind(d->registry, id,
				 &wl_data_device_manager_interface,
				 d->data_device_manager_version);

	wl_list_for_each(input, &d->input_list, link) {
		if (!input->data_device) {
			input->data_device =
				wl_data_device_manager_get_data_device(d->data_device_manager,
								       input->seat);
			wl_data_device_add_listener(input->data_device,
						    &data_device_listener,
						    input);
		}
	}
}

static void
input_destroy(struct input *input)
{
	input_remove_keyboard_focus(input);
	input_remove_pointer_focus(input);

	if (input->text_input != NULL) {
		zwp_text_input_v3_destroy(input->text_input);
		input->text_input = NULL;
	}
	reset_pending_text_input(input);

	if (input->drag_offer)
		data_offer_destroy(input->drag_offer);

	if (input->selection_offer)
		data_offer_destroy(input->selection_offer);

	if (input->data_device) {
		if (input->display->data_device_manager_version >= 2)
			wl_data_device_release(input->data_device);
		else
			wl_data_device_destroy(input->data_device);
	}
	if (input->seat_version >= WL_POINTER_RELEASE_SINCE_VERSION) {
		if (input->touch)
			wl_touch_release(input->touch);
		if (input->pointer)
			wl_pointer_release(input->pointer);
		if (input->keyboard)
			wl_keyboard_release(input->keyboard);
	} else {
		if (input->touch)
			wl_touch_destroy(input->touch);
		if (input->pointer)
			wl_pointer_destroy(input->pointer);
		if (input->keyboard)
			wl_keyboard_destroy(input->keyboard);
	}

	fini_xkb(input);

	if (input->pointer_surface)
		wl_surface_destroy(input->pointer_surface);

	wl_list_remove(&input->link);
	wl_seat_destroy(input->seat);
	toytimer_fini(&input->repeat_timer);
	toytimer_fini(&input->cursor_timer);
	toytimer_fini(&input->idle_timer);
	toytimer_fini(&input->touch_hold_timer);
	free(input);
}

static void
xdg_wm_base_ping(void *data, struct xdg_wm_base *shell, uint32_t serial)
{
	xdg_wm_base_pong(shell, serial);
}

static const struct xdg_wm_base_listener wm_base_listener = {
	xdg_wm_base_ping,
};

static void
tablet_handle_name(void *data, struct zwp_tablet_v2 *zwp_tablet_v2, const char *name)
{
	struct tablet *tablet = data;

	tablet->name = xstrdup(name);
}

static void
tablet_handle_id(void *data, struct zwp_tablet_v2 *zwp_tablet_v2,
		 uint32_t vid, uint32_t pid)
{
	struct tablet *tablet = data;

	tablet->vid = vid;
	tablet->pid = pid;
}

static void
tablet_handle_path(void *data, struct zwp_tablet_v2 *zwp_tablet_v2, const char *path)
{
}

static void
tablet_handle_done(void *data, struct zwp_tablet_v2 *zwp_tablet_v2)
{
}

static void
tablet_handle_removed(void *data, struct zwp_tablet_v2 *zwp_tablet_v2)
{
	struct tablet *tablet = data;

	zwp_tablet_v2_destroy(zwp_tablet_v2);

	wl_list_remove(&tablet->link);
	free(tablet->name);
	free(tablet);
}

static const struct zwp_tablet_v2_listener tablet_listener = {
	tablet_handle_name,
	tablet_handle_id,
	tablet_handle_path,
	tablet_handle_done,
	tablet_handle_removed,
};

static void
tablet_added(void *data, struct zwp_tablet_seat_v2 *zwp_tablet_seat1,
	     struct zwp_tablet_v2 *id)
{
	struct input *input = data;
	struct tablet *tablet;

	tablet = zalloc(sizeof *tablet);

	zwp_tablet_v2_add_listener(id, &tablet_listener, tablet);
	wl_list_insert(&input->tablet_list, &tablet->link);
	zwp_tablet_v2_set_user_data(id, tablet);
}

uint32_t
tablet_tool_get_type(struct tablet_tool *tool)
{
	return tool->type;
}

uint64_t
tablet_tool_get_serial(struct tablet_tool *tool)
{
	return tool->serial;
}

uint64_t
tablet_tool_get_hwid(struct tablet_tool *tool)
{
	return tool->hwid;
}

static void
tablet_tool_handle_type(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			uint32_t tool_type)
{
	struct tablet_tool *tool = data;

	tool->type = tool_type;
}

static void
tablet_tool_handle_serialid(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			    uint32_t serial_msb, uint32_t serial_lsb)
{
	struct tablet_tool *tool = data;

	tool->serial = ((uint64_t)serial_msb << 32) | serial_lsb;
}

static void
tablet_tool_handle_hardware_id_wacom(void *data,
				     struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
				     uint32_t hwid_msb, uint32_t hwid_lsb)
{
	struct tablet_tool *tool = data;

	tool->serial = ((uint64_t)hwid_msb << 32) | hwid_lsb;
}

static void
tablet_tool_handle_capability(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			      uint32_t capability)
{
}

static void
tablet_tool_handle_done(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2)
{
}

static void
tablet_tool_handle_removed(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2)
{
	struct tablet_tool *tool = data;

	zwp_tablet_tool_v2_destroy(zwp_tablet_tool_v2);
	wl_list_remove(&tool->link);
	free(tool);
}

static const struct wl_callback_listener tablet_tool_cursor_surface_listener;

static void
tablet_tool_set_cursor_image_index(struct tablet_tool *tool, int index)
{
	struct wl_buffer *buffer;
	struct wl_cursor *cursor;
	struct wl_cursor_image *image;

	cursor = display_get_cursor_for_id(tool->input->display,
		tool->current_cursor);
	if (!cursor)
		return;
	if (index >= (int)cursor->image_count) {
		fprintf(stderr, "cursor index out of range\n");
		return;
	}

	image = cursor->images[index];
	buffer = display_get_cursor_buffer_for_id(tool->input->display,
		tool->current_cursor, image);
	if (!buffer)
		return;

	wl_surface_attach(tool->cursor_surface, buffer, 0, 0);
	wl_surface_damage(tool->cursor_surface, 0, 0,
			  image->width, image->height);
	wl_surface_commit(tool->cursor_surface);
	zwp_tablet_tool_v2_set_cursor(tool->tool, tool->enter_serial,
				      tool->cursor_surface,
				      image->hotspot_x, image->hotspot_y);
}

static void
tablet_tool_surface_frame_callback(void *data, struct wl_callback *callback,
				   uint32_t time)
{
	struct tablet_tool *tool = data;
	struct wl_cursor *cursor;
	int i;

	if (callback) {
		assert(callback == tool->cursor_frame_cb);
		wl_callback_destroy(callback);
		tool->cursor_frame_cb = NULL;
	}

	if (tool->current_cursor == CURSOR_BLANK) {
		zwp_tablet_tool_v2_set_cursor(tool->tool, tool->enter_serial,
					      NULL, 0, 0);
		return;
	}

	if (tool->current_cursor == CURSOR_UNSET)
		return;

	cursor = display_get_cursor_for_id(tool->input->display,
		tool->current_cursor);
	if (!cursor)
		return;

	/* FIXME We don't have the current time on the first call so we set
	 * the animation start to the time of the first frame callback. */
	if (time == 0)
		tool->cursor_anim_start = 0;
	else if (tool->cursor_anim_start == 0)
		tool->cursor_anim_start = time;

	if (time == 0 || tool->cursor_anim_start == 0)
		i = 0;
	else
		i = wl_cursor_frame(cursor, time - tool->cursor_anim_start);

	if (cursor->image_count > 1) {
		tool->cursor_frame_cb =
			wl_surface_frame(tool->cursor_surface);
		wl_callback_add_listener(tool->cursor_frame_cb,
					 &tablet_tool_cursor_surface_listener,
					 tool);
	}

	tablet_tool_set_cursor_image_index(tool, i);
}

static const struct wl_callback_listener tablet_tool_cursor_surface_listener =  {
	tablet_tool_surface_frame_callback,
};

void
tablet_tool_set_cursor_image(struct tablet_tool *tool, int cursor)
{
	bool force = false;

	if (tool->enter_serial > tool->cursor_serial)
		force = true;

	if (!force && cursor == tool->current_cursor)
		return;

	tool->current_cursor = cursor;
	tool->cursor_serial = tool->enter_serial;

	if (!tool->cursor_frame_cb) {
		tablet_tool_surface_frame_callback(tool, NULL, 0);
	} else if (force) {
		/* The current frame callback may be stuck if, for instance,
		 * the set cursor request was processed by the server after
		 * this client lost the focus. In this case the cursor surface
		 * might not be mapped and the frame callback wouldn't ever
		 * complete. Send a set_cursor and attach to try to map the
		 * cursor surface again so that the callback will finish
		 */
		tablet_tool_set_cursor_image_index(tool, 0);
	}
}

static void
tablet_tool_set_focus_widget(struct tablet_tool *tool, struct window *window,
			     wl_fixed_t sx, wl_fixed_t sy)
{
	struct widget *widget, *old;

	if (tool->input->grab)
		widget = tool->input->grab;
	else
		widget = window_find_widget(window, sx, sy);

	if (tool->focus_widget == widget)
		return;

	old = tool->focus_widget;
	if (old && old->tablet_tool_prox_out_handler)
		old->tablet_tool_prox_out_handler(old, tool,
						  widget_get_user_data(old));

	if (widget && widget->tablet_tool_prox_in_handler)
		widget->tablet_tool_prox_in_handler(widget, tool,
						    tool->current_tablet,
						    widget_get_user_data(widget));

	tool->focus_widget = widget;
}

static void
tablet_tool_handle_proximity_in(void *data,
				struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
				uint32_t serial,
				struct zwp_tablet_v2 *zwp_tablet_v2,
				struct wl_surface *surface)
{
	struct tablet_tool *tool = data;
	struct tablet *tablet = zwp_tablet_v2_get_user_data(zwp_tablet_v2);
	struct window *window;

	window = wl_surface_get_user_data(surface);
	if (surface != window->main_surface->surface)
		return;

	tool->focus = window;
	tool->current_tablet = tablet;
	tool->enter_serial = serial;

	if (window->main_surface->widget)
		tablet_tool_set_cursor_image(tool,
			window->main_surface->widget->default_tablet_cursor);
}

static void
tablet_tool_handle_proximity_out(void *data,
				 struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2)
{
	struct tablet_tool *tool = data;

	tool->focus = NULL;
	tool->current_tablet = NULL;
}

static void
tablet_tool_handle_down(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			uint32_t serial)
{
	struct tablet_tool *tool = data;
	struct widget *focus = tool->focus_widget;

	tool->input->display->serial = serial;

	if (focus && focus->tablet_tool_down_handler)
		focus->tablet_tool_down_handler(focus, tool, focus->user_data);
}

static void
tablet_tool_handle_up(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2)
{
	struct tablet_tool *tool = data;
	struct widget *focus = tool->focus_widget;

	if (focus && focus->tablet_tool_up_handler)
		focus->tablet_tool_up_handler(focus, tool, focus->user_data);
}

static void
tablet_tool_handle_motion(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			  wl_fixed_t x, wl_fixed_t y)
{
	struct tablet_tool *tool = data;
	double sx = wl_fixed_to_double(x);
	double sy = wl_fixed_to_double(y);
	struct window *window = tool->focus;
	struct widget *widget;
	int cursor;

	if (!window)
		return;

	tool->sx = sx;
	tool->sy = sy;

	if (sx > window->main_surface->allocation.width ||
	    sy > window->main_surface->allocation.height)
		return;

	tablet_tool_set_focus_widget(tool, window, sx, sy);
	widget = tool->focus_widget;
	if (widget && widget->tablet_tool_motion_handler) {
		cursor = widget->tablet_tool_motion_handler(widget, tool,
							    sx, sy,
							    widget->user_data);
	} else {
		cursor = widget->default_tablet_cursor;
	}

	tablet_tool_set_cursor_image(tool, cursor);
}

static void
tablet_tool_handle_pressure(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			    uint32_t pressure)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_pressure_handler)
		widget->tablet_tool_pressure_handler(widget, tool, pressure,
						     widget->user_data);
}

static void
tablet_tool_handle_distance(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			    uint32_t distance)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_distance_handler)
		widget->tablet_tool_distance_handler(widget, tool,
						     distance,
						     widget->user_data);
}

static void
tablet_tool_handle_tilt(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			int32_t tilt_x, int32_t tilt_y)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_tilt_handler)
		widget->tablet_tool_tilt_handler(widget, tool,
						 tilt_x, tilt_y,
						 widget->user_data);
}

static void
tablet_tool_handle_rotation(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			    int32_t rotation)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_rotation_handler)
		widget->tablet_tool_rotation_handler(widget, tool,
						 rotation,
						 widget->user_data);
}

static void
tablet_tool_handle_slider(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			  int32_t slider)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_slider_handler)
		widget->tablet_tool_slider_handler(widget, tool,
						   slider,
						   widget->user_data);
}

static void
tablet_tool_handle_wheel(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			 wl_fixed_t degrees, int32_t clicks)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_wheel_handler)
		widget->tablet_tool_wheel_handler(widget, tool,
						  degrees, clicks,
						  widget->user_data);
}

static void
tablet_tool_handle_button(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			  uint32_t serial, uint32_t button, uint32_t state)
{
	struct tablet_tool *tool = data;
	struct widget *focus = tool->focus_widget;

	tool->input->display->serial = serial;

	if (focus && focus->tablet_tool_button_handler)
		focus->tablet_tool_button_handler(focus, tool, button, state,
						  focus->user_data);
}

static void
tablet_tool_handle_frame(void *data, struct zwp_tablet_tool_v2 *zwp_tablet_tool_v2,
			 uint32_t time)
{
	struct tablet_tool *tool = data;
	struct widget *widget = tool->focus_widget;

	if (widget && widget->tablet_tool_frame_handler)
		widget->tablet_tool_frame_handler(widget, tool, time,
						  widget->user_data);
}

static const struct zwp_tablet_tool_v2_listener tablet_tool_listener = {
	tablet_tool_handle_type,
	tablet_tool_handle_serialid,
	tablet_tool_handle_hardware_id_wacom,
	tablet_tool_handle_capability,
	tablet_tool_handle_done,
	tablet_tool_handle_removed,
	tablet_tool_handle_proximity_in,
	tablet_tool_handle_proximity_out,
	tablet_tool_handle_down,
	tablet_tool_handle_up,
	tablet_tool_handle_motion,
	tablet_tool_handle_pressure,
	tablet_tool_handle_distance,
	tablet_tool_handle_tilt,
	tablet_tool_handle_rotation,
	tablet_tool_handle_slider,
	tablet_tool_handle_wheel,
	tablet_tool_handle_button,
	tablet_tool_handle_frame,
};

static void
tablet_tool_added(void *data, struct zwp_tablet_seat_v2 *zwp_tablet_seat1,
		  struct zwp_tablet_tool_v2 *id)
{
	struct input *input = data;
	struct tablet_tool *tool;

	tool = zalloc(sizeof *tool);
	zwp_tablet_tool_v2_add_listener(id, &tablet_tool_listener, tool);
	wl_list_insert(&input->tablet_tool_list, &tool->link);

	tool->tool = id;
	tool->input = input;
	tool->cursor_surface =
		wl_compositor_create_surface(input->display->compositor);
}

static const struct zwp_tablet_seat_v2_listener tablet_seat_listener = {
	tablet_added,
	tablet_tool_added,
};

static void
display_bind_tablets(struct display *d, uint32_t id)
{
	struct input *input;

	d->tablet_manager = wl_registry_bind(d->registry, id,
					     &zwp_tablet_manager_v2_interface, 1);

	wl_list_for_each(input, &d->input_list, link) {
		input->tablet_seat =
			zwp_tablet_manager_v2_get_tablet_seat(d->tablet_manager,
							  input->seat);
		zwp_tablet_seat_v2_add_listener(input->tablet_seat,
						&tablet_seat_listener,
						input);
	}
}

static void
cm_supported_intent(void *data, struct xx_color_manager_v4 *xx_color_manager_v4,
		    uint32_t render_intent)
{
	struct display *d = data;

	d->color_manager_rendering_intents |= (1 << render_intent);
}

static void
cm_supported_feature(void *data, struct xx_color_manager_v4 *xx_color_manager_v4,
		     uint32_t feature)
{
	struct display *d = data;

	d->color_manager_features |= (1 << feature);
}

static void
cm_supported_tf_named(void *data, struct xx_color_manager_v4 *xx_color_manager_v4,
		      uint32_t tf_code)
{
	/* unused in this file */
}

static void
cm_supported_primaries_named(void *data, struct xx_color_manager_v4 *xx_color_manager_v4,
			     uint32_t primaries_code)
{
	/* unused in this file */
}

static const struct xx_color_manager_v4_listener cm_listener = {
	.supported_intent = cm_supported_intent,
	.supported_feature = cm_supported_feature,
	.supported_tf_named = cm_supported_tf_named,
	.supported_primaries_named = cm_supported_primaries_named,
};

static void
global_destroy(struct display *disp, struct global *g)
{
	if (disp->global_handler_remove) {
		disp->global_handler_remove(disp, g->name, g->interface,
					    g->version, disp->user_data);
	}

	wl_list_remove(&g->link);
	free(g->interface);
	free(g);
}

static void
registry_handle_global(void *data, struct wl_registry *registry, uint32_t id,
		       const char *interface, uint32_t version)
{
	struct display *d = data;
	struct global *global;

	global = xmalloc(sizeof *global);
	global->name = id;
	global->interface = strdup(interface);
	global->version = version;
	wl_list_insert(d->global_list.prev, &global->link);

	if (strcmp(interface, "wl_compositor") == 0) {
		/* Version 5 adds wl_surface.offset, which places a cursor image or a
		 * drag icon by its hotspot. Not 6: its new wl_surface events
		 * (preferred_buffer_scale and _transform) have no listener here and
		 * libwayland aborts on them. */
		d->compositor = wl_registry_bind(registry, id,
						 &wl_compositor_interface, MIN(version, 5));
	} else if (strcmp(interface, "wl_output") == 0) {
		display_add_output(d, id);
	} else if (strcmp(interface, "wl_seat") == 0) {
		display_add_input(d, id, version);
	} else if (strcmp(interface, "zwp_relative_pointer_manager_v1") == 0 &&
		   version == ZWP_RELATIVE_POINTER_MANAGER_V1_VERSION) {
		d->relative_pointer_manager =
			wl_registry_bind(registry, id,
					 &zwp_relative_pointer_manager_v1_interface,
					 1);
	} else if (strcmp(interface, "zwp_pointer_constraints_v1") == 0 &&
		   version == ZWP_POINTER_CONSTRAINTS_V1_VERSION)  {
		d->pointer_constraints =
			wl_registry_bind(registry, id,
					 &zwp_pointer_constraints_v1_interface,
					 1);
	} else if (strcmp(interface, "wl_shm") == 0) {
		d->shm = wl_registry_bind(registry, id, &wl_shm_interface, 1);
	} else if (strcmp(interface, "wl_data_device_manager") == 0) {
		display_add_data_device(d, id, version);
	} else if (strcmp(interface, "xdg_wm_base") == 0) {
		d->xdg_shell = wl_registry_bind(registry, id,
						&xdg_wm_base_interface,
						MIN(version, 5));
		xdg_wm_base_add_listener(d->xdg_shell, &wm_base_listener, d);
	} else if (strcmp(interface, "zxdg_decoration_manager_v1") == 0) {
		d->decoration_manager = wl_registry_bind(registry, id,
			&zxdg_decoration_manager_v1_interface, 1);
	} else if (strcmp(interface, "zwlr_layer_shell_v1") == 0) {
		d->layer_shell = wl_registry_bind(registry, id,
			&zwlr_layer_shell_v1_interface, MIN(version, 4));
	} else if (strcmp(interface, "zwlr_foreign_toplevel_manager_v1") == 0) {
		d->foreign_toplevel_manager = wl_registry_bind(registry, id,
			&zwlr_foreign_toplevel_manager_v1_interface,
			MIN(version, ZWLR_FOREIGN_TOPLEVEL_MANAGER_V1_VERSION));
		zwlr_foreign_toplevel_manager_v1_add_listener(
			d->foreign_toplevel_manager,
			&foreign_toplevel_manager_listener, d);
	} else if (strcmp(interface, "text_cursor_position") == 0) {
		d->text_cursor_position =
			wl_registry_bind(registry, id,
					 &text_cursor_position_interface, 1);
	} else if (strcmp(interface, "zwp_text_input_manager_v3") == 0) {
		struct input *input;
		d->text_input_manager = wl_registry_bind(registry, id,
			&zwp_text_input_manager_v3_interface, 1);
		wl_list_for_each(input, &d->input_list, link)
			display_input_add_text_input(d, input);
	} else if (strcmp(interface, "wl_subcompositor") == 0) {
		d->subcompositor =
			wl_registry_bind(registry, id,
					 &wl_subcompositor_interface, 1);
	} else if (!strcmp(interface, "wp_viewporter")) {
		d->viewporter =
			wl_registry_bind(registry, id,
					&wp_viewporter_interface, 1);
	} else if (strcmp(interface, "wp_fractional_scale_manager_v1") == 0) {
		d->fractional_scale_manager =
			wl_registry_bind(registry, id,
					&wp_fractional_scale_manager_v1_interface, 1);
	} else if (strcmp(interface, "zwp_tablet_manager_v2") == 0) {
		display_bind_tablets(d, id);
	} else if (strcmp(interface, "xx_color_manager_v4") == 0) {
		d->color_manager =
			wl_registry_bind(registry, id,
					 &xx_color_manager_v4_interface, 1);
		xx_color_manager_v4_add_listener(d->color_manager,
						 &cm_listener, d);
	}

	if (d->global_handler)
		d->global_handler(d, id, interface, version, d->user_data);
}

static void
registry_handle_global_remove(void *data, struct wl_registry *registry,
			      uint32_t name)
{
	struct display *d = data;
	struct global *global;
	struct global *tmp;

	wl_list_for_each_safe(global, tmp, &d->global_list, link) {
		if (global->name != name)
			continue;

		if (strcmp(global->interface, "wl_output") == 0)
			display_destroy_output(d, name);
		else if (strcmp(global->interface,
			"zwlr_foreign_toplevel_manager_v1") == 0) {
			d->foreign_toplevel_manager = NULL;
			display_clear_foreign_toplevel_state(d, true);
		}

		global_destroy(d, global);
	}
}

void *
display_bind(struct display *display, uint32_t name,
	     const struct wl_interface *interface, uint32_t version)
{
	return wl_registry_bind(display->registry, name, interface, version);
}

static const struct wl_registry_listener registry_listener = {
	registry_handle_global,
	registry_handle_global_remove
};

static void
init_dummy_surface(struct display *display)
{
	int len;
	void *data;

	len = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, 1);
	data = xmalloc(len);
	display->dummy_surface =
		cairo_image_surface_create_for_data(data, CAIRO_FORMAT_ARGB32,
						    1, 1, len);
	display->dummy_surface_data = data;
}

static void
handle_display_data(struct task *task, uint32_t events)
{
	struct display *display =
		container_of(task, struct display, display_task);
	struct epoll_event ep;
	int ret;

	display->display_fd_events = events;

	if (events & EPOLLERR || events & EPOLLHUP) {
		display_exit(display);
		return;
	}

	if (events & EPOLLIN) {
		ret = wl_display_read_events(display->display);
		display->display_fd_was_read = true;
		if (ret == -1) {
			display_exit(display);
			return;
		}
	}

	if (events & EPOLLOUT) {
		ret = wl_display_flush(display->display);
		if (ret == 0) {
			ep.events = EPOLLIN | EPOLLERR | EPOLLHUP;
			ep.data.ptr = &display->display_task;
			epoll_ctl(display->epoll_fd, EPOLL_CTL_MOD,
				  display->display_fd, &ep);
		} else if (ret == -1 && errno != EAGAIN) {
			display_exit(display);
			return;
		}
	}
}

static void
log_handler(const char *format, va_list args)
{
	vfprintf(stderr, format, args);
}

struct display *
display_create(const int *argc, const char *argv[])
{
	struct display *d;

	wl_log_set_handler_client(log_handler);

	d = zalloc(sizeof *d);
	if (d == NULL)
		return NULL;

	d->backend_port = -1;
	d->app_port = -1;

	wl_list_init(&d->window_list);
	wl_list_init(&d->deferred_list);
	wl_list_init(&d->input_list);
	wl_list_init(&d->output_list);
	wl_list_init(&d->global_list);
	wl_list_init(&d->foreign_toplevel_list);
	wl_list_init(&d->foreign_app_list);
	wl_list_init(&d->popup_callback_data_list);
	wl_list_init(&d->deferred_widget_deletion_list);
	wl_list_init(&d->deferred_window_deletion_list);
	d->next_foreign_team_id = -2;
	d->next_foreign_toplevel_id = 1;
	d->next_window_info_id = -1;

	d->display = wl_display_connect(NULL);
	if (d->display == NULL) {
		fprintf(stderr, "failed to connect to Wayland display: %s\n",
			strerror(errno));
		free(d);
		return NULL;
	}

	d->xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (d->xkb_context == NULL) {
		fprintf(stderr, "Failed to create XKB context\n");
		free(d);
		return NULL;
	}

	d->epoll_fd = os_epoll_create_cloexec();
	d->display_fd = wl_display_get_fd(d->display);
	d->display_task.run = handle_display_data;
	display_watch_fd(d, d->display_fd, EPOLLIN | EPOLLERR | EPOLLHUP,
			 &d->display_task);

	d->registry = wl_display_get_registry(d->display);
	wl_registry_add_listener(d->registry, &registry_listener, d);

	/* Two roundtrips to get the global and then the events of listeners
	 * that we register on such globals. */
	if (wl_display_roundtrip(d->display) < 0 ||
	    wl_display_roundtrip(d->display) < 0) {
		fprintf(stderr, "Failed to process Wayland connection: %s\n",
			strerror(errno));
		display_destroy(d);
		return NULL;
	}

	create_cursors(d);
	s_custom_cursor_display = d;

	d->theme = theme_create();

	init_dummy_surface(d);

	return d;
}

static void
display_destroy_outputs(struct display *display)
{
	struct output *tmp;
	struct output *output;

	wl_list_for_each_safe(output, tmp, &display->output_list, link)
		output_destroy(output);
}

static void
display_destroy_inputs(struct display *display)
{
	struct input *tmp;
	struct input *input;

	wl_list_for_each_safe(input, tmp, &display->input_list, link)
		input_destroy(input);
}

void
display_destroy(struct display *display)
{
	struct global *global, *tmp;
	struct popup_callback_data *popup_callback_data, *popup_callback_data_tmp;

	if (!wl_list_empty(&display->window_list))
		fprintf(stderr, "wayland warning: %d windows exist.\n",
			wl_list_length(&display->window_list));

	if (!wl_list_empty(&display->deferred_list))
		fprintf(stderr, "wayland warning: deferred tasks exist.\n");

	if (display->dummy_surface)
		cairo_surface_destroy(display->dummy_surface);
	if (display->dummy_surface_data)
		free(display->dummy_surface_data);

	display_clear_foreign_toplevel_state(display, false);
	display_destroy_outputs(display);
	display_destroy_inputs(display);

	wl_list_for_each_safe(popup_callback_data, popup_callback_data_tmp,
			      &display->popup_callback_data_list, link) {
		wl_list_remove(&popup_callback_data->link);
		free(popup_callback_data);
	}

	wl_list_for_each_safe(global, tmp, &display->global_list, link)
		global_destroy(display, global);

	xkb_context_unref(display->xkb_context);

	if (display->theme)
		theme_destroy(display->theme);
	if (display == s_custom_cursor_display) {
		custom_cursor_destroy_all();
		s_custom_cursor_display = NULL;
	}
	destroy_cursors(display);

	cleanup_after_cairo();

	if (display->relative_pointer_manager)
		zwp_relative_pointer_manager_v1_destroy(display->relative_pointer_manager);

	if (display->pointer_constraints)
		zwp_pointer_constraints_v1_destroy(display->pointer_constraints);

	if (display->text_input_manager)
		zwp_text_input_manager_v3_destroy(display->text_input_manager);

	if (display->viewporter)
		wp_viewporter_destroy(display->viewporter);
	if (display->fractional_scale_manager)
		wp_fractional_scale_manager_v1_destroy(display->fractional_scale_manager);

	if (display->foreign_toplevel_manager)
		zwlr_foreign_toplevel_manager_v1_destroy(
			display->foreign_toplevel_manager);

	if (display->subcompositor)
		wl_subcompositor_destroy(display->subcompositor);

	if (display->decoration_manager)
		zxdg_decoration_manager_v1_destroy(display->decoration_manager);

	if (display->xdg_shell)
		xdg_wm_base_destroy(display->xdg_shell);

	if (display->color_manager)
		xx_color_manager_v4_destroy(display->color_manager);

	if (display->shm)
		wl_shm_destroy(display->shm);

	if (display->data_device_manager)
		wl_data_device_manager_destroy(display->data_device_manager);

	if (display->compositor)
		wl_compositor_destroy(display->compositor);
	wl_registry_destroy(display->registry);

	close(display->epoll_fd);

	if (!(display->display_fd_events & EPOLLERR) &&
	    !(display->display_fd_events & EPOLLHUP))
		wl_display_flush(display->display);

	wl_display_disconnect(display->display);
	free(display);
}

void
display_set_user_data(struct display *display, void *data)
{
	display->user_data = data;
}

void *
display_get_user_data(struct display *display)
{
	return display->user_data;
}

void
display_set_port(struct display *display, int32_t sender_port_id, int32_t receiver_port_id)
{
	if (!display)
		return;
	display->backend_port = sender_port_id;
	display->app_port = receiver_port_id;
	// printf("Wayland: display_set_port: backend reads from port %d, writes to port %d\n",
	//        (int)sender_port_id, (int)receiver_port_id);
}

struct wl_display *
display_get_display(struct display *display)
{
	return display->display;
}

int
display_has_subcompositor(struct display *display)
{
	if (display->subcompositor)
		return 1;

	wl_display_roundtrip(display->display);

	return display->subcompositor != NULL;
}

struct output *
display_get_output(struct display *display)
{
	if (wl_list_empty(&display->output_list))
		return NULL;

	return container_of(display->output_list.next, struct output, link);
}

struct wl_compositor *
display_get_compositor(struct display *display)
{
	return display->compositor;
}

uint32_t
display_get_serial(struct display *display)
{
	return display->serial;
}

struct wl_data_source *
display_create_data_source(struct display *display)
{
	if (display->data_device_manager)
		return wl_data_device_manager_create_data_source(display->data_device_manager);
	else
		return NULL;
}

void
display_defer(struct display *display, struct task *task)
{
	wl_list_insert(&display->deferred_list, &task->link);
}

void
display_watch_fd(struct display *display,
		 int fd, uint32_t events, struct task *task)
{
	struct epoll_event ep;

	ep.events = events;
	ep.data.ptr = task;
	epoll_ctl(display->epoll_fd, EPOLL_CTL_ADD, fd, &ep);
}

void
display_unwatch_fd(struct display *display, int fd)
{
	epoll_ctl(display->epoll_fd, EPOLL_CTL_DEL, fd, NULL);
}

pthread_mutex_t surface_lock = PTHREAD_MUTEX_INITIALIZER;

void
display_surface_lock()
{
	pthread_mutex_lock(&surface_lock);
}

void
display_surface_unlock()
{
	pthread_mutex_unlock(&surface_lock);
}

static void
run_deferred_tasks(struct display *display)
{
	struct task *task;

	while (!wl_list_empty(&display->deferred_list)) {
		task = container_of(display->deferred_list.prev,
				    struct task, link);
		wl_list_remove(&task->link);
		if (task->run != NULL) {
			task->run(task, 0);
		} else {
			fprintf(stderr, "[BUG] task %p has NULL run pointer\n", task);
		}
	}
}

int efd_pipe[2] = {-1, -1};

/* Defined in WaylandBackend.cpp, called from display_run */
extern void wayland_process_backend_messages(int32_t backend_port, int32_t app_port);

static void
dismiss_open_menus_if_focus_left(struct display *display)
{
	struct input *input;

	wl_list_for_each(input, &display->input_list, link) {
		struct window *window = input->menu_dismiss_window;

		if (window == NULL)
			continue;

		input->menu_dismiss_window = NULL;

		/* Focus moved to another of our surfaces, or the pointer is
		 * still over one. A titlebar hover keeps keyboard focus, and
		 * a menu popup keeps pointer focus. */
		if (input->keyboard_focus != NULL || input->pointer_focus != NULL)
			continue;

		if (window->move_start_handler != NULL)
			window->move_start_handler(window, window->move_start_user_data);
	}
}

void
display_run(struct display *display)
{
	struct task *task;
	struct epoll_event ep[16];
	int i, count, ret = 0;
	struct widget *widgetToDelete, *widgetPos;
	struct window *windowToDelete, *windowPos;

	// Set up a pipe to allow us to break out of the event loop and transfer data
	if (pipe(efd_pipe) == -1) {
		fprintf(stderr, "pipe creation failed: %s (%d)\n", strerror(errno), errno);
	}

	// Make read end non-blocking
	int flags = fcntl(efd_pipe[0], F_GETFL, 0);
	fcntl(efd_pipe[0], F_SETFL, flags | O_NONBLOCK);

	struct epoll_event event;

	event.events = EPOLLIN;
	event.data.ptr = NULL;

	int ret2 = epoll_ctl(display->epoll_fd, EPOLL_CTL_ADD, efd_pipe[0], &event);
	if (ret2 == -1) {
		fprintf(stderr, "epoll_ctl failed: %s (%d)\n", strerror(errno), errno);
	}

	display->running = 1;
	while (1) {
		bool prepared_read = false;
		/*
		 * Run deferred widget and window deletion tasks from other threads
		 */
		if (!wl_list_empty(&display->deferred_widget_deletion_list)) {
			wl_list_for_each_safe(widgetToDelete, widgetPos,
				&display->deferred_widget_deletion_list, delete_link)
				widget_destroy(widgetToDelete);

			wl_list_init(&display->deferred_widget_deletion_list);
		}

		if (!wl_list_empty(&display->deferred_window_deletion_list)) {
			wl_list_for_each_safe(windowToDelete, windowPos,
				&display->deferred_window_deletion_list, delete_link)
				window_destroy(windowToDelete);

			wl_list_init(&display->deferred_window_deletion_list);
		}

		/*
		 * Run the deferred tasks at least once. The loop below also run
		 * deferred tasks, but it will handle the deferred tasks created
		 * by the Wayland event handlers. With this call we make sure
		 * that deferred tasks will run even if there are no Wayland
		 * events to dispatch.
		 */
		run_deferred_tasks(display);

		/* Check for backend messages from BWindow via PortLink */
		if (display->backend_port >= 0)
			wayland_process_backend_messages(display->backend_port, display->app_port);

		display_process_text_input(display);

		/*
		 * wl_display_prepare_read() fails until the default queue is
		 * empty. So we loop dispatching Wayland events and also running
		 * the deferred tasks that the Wayland event handlers may
		 * create. We do that until wl_display_prepare_read() succeeds.
		 * It is important to handle both the Wayland events and the
		 * deferred tasks before wl_display_prepare_read() succeeds, as
		 * the Wayland event handlers or the deferred tasks may lead to
		 * functions that try reading from the display fd (with
		 * wl_display_prepare_read() as well). That would cause a
		 * deadlock, because we only cancel/read at the end of this main
		 * event loop.
		 */
		while (wl_display_prepare_read(display->display) == -1) {
			ret = wl_display_dispatch_pending(display->display);
			run_deferred_tasks(display);
			if (ret == -1) {
				fprintf(stderr, "wl_display_dispatch_pending failed -- exiting loop\n");
				break;
			}
		}

		/* Leave and enter in one batch are both dispatched above.
		 * Close menus only when focus did not come back. */
		dismiss_open_menus_if_focus_left(display);

		if (ret == -1)
			break;

		prepared_read = true;

		if (!display->running) {
			if (prepared_read)
				wl_display_cancel_read(display->display);
			break;
		}

		ret = wl_display_flush(display->display);
		if (ret < 0 && errno == EAGAIN) {
			ep[0].events =
				EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP;
			ep[0].data.ptr = &display->display_task;

			epoll_ctl(display->epoll_fd, EPOLL_CTL_MOD,
				  display->display_fd, &ep[0]);
		} else if (ret < 0) {
			if (prepared_read)
				wl_display_cancel_read(display->display);
			fprintf(stderr, "wl_display_flush failure: %s (%d)\n", strerror(errno), errno);
			break;
		}

		count = epoll_wait(display->epoll_fd,
				   ep, ARRAY_LENGTH(ep), 10);
		
		display->display_fd_was_read = false;
		for (i = 0; i < count; i++) {
			// Is this more than a fake event to break us out of epoll_wait?
			if (ep[i].data.ptr != NULL) {
				task = ep[i].data.ptr;
				task->run(task, ep[i].events);
			} else {
				// Read the payload from the pipe
				if (efd_pipe[0] != -1) {
					typedef struct {
						struct window *win;
						struct widget *wid;
					} payload;
					payload p;
					ssize_t s = read(efd_pipe[0], &p, sizeof(payload));
					if (s != sizeof(payload)) {
						fprintf(stderr, "pipe read failed or incomplete: %zd (expected %zu)\n", s, sizeof(payload));
					} else {
						if (p.wid != NULL)
							widget_schedule_redraw(p.wid);
						if (p.win != NULL)
							window_schedule_redraw(p.win);
					}
				}
			}
		}
		if (prepared_read && !display->display_fd_was_read)
			wl_display_cancel_read(display->display);
	}
}

void
display_trigger_redraw(struct display *display, struct window *win,
                        struct widget *wid, const struct rectangle *damage)
{
	(void)damage;
	if (efd_pipe[1] != -1) {
		typedef struct {
			struct window *win;
			struct widget *wid;
		} payload;

		payload p;
		p.win = win;
		p.wid = wid;

		ssize_t written = write(efd_pipe[1], &p, sizeof(payload));
		if (written != sizeof(payload)) {
			printf("pipe write failed or incomplete: %zd (expected %zu)\n", written, sizeof(payload));
		}
	}
}

void
display_exit(struct display *display)
{
	display->running = 0;
}

int
display_get_data_device_manager_version(struct display *display)
{
	return display->data_device_manager_version;
}

void
keysym_modifiers_add(struct wl_array *modifiers_map,
		     const char *name)
{
	size_t len = strlen(name) + 1;
	char *p;

	p = wl_array_add(modifiers_map, len);

	if (p == NULL)
		return;

	strncpy(p, name, len);
}

static xkb_mod_index_t
keysym_modifiers_get_index(struct wl_array *modifiers_map,
			   const char *name)
{
	xkb_mod_index_t index = 0;
	char *p = modifiers_map->data;
	const char *end = (const char *)modifiers_map->data + modifiers_map->size;

	while ((const char *)p < end) {
		if (strcmp(p, name) == 0)
			return index;

		index++;
		p += strlen(p) + 1;
	}

	return XKB_MOD_INVALID;
}

xkb_mod_mask_t
keysym_modifiers_get_mask(struct wl_array *modifiers_map,
			  const char *name)
{
	xkb_mod_index_t index = keysym_modifiers_get_index(modifiers_map, name);

	if (index == XKB_MOD_INVALID)
		return XKB_MOD_INVALID;

	return 1 << index;
}

static void
toytimer_fire(struct task *tsk, uint32_t events)
{
	uint64_t e;
	struct toytimer *tt;

	tt = container_of(tsk, struct toytimer, tsk);

	if (events != EPOLLIN)
		fprintf(stderr, "unexpected timerfd events %x\n", events);

	if (!(events & EPOLLIN))
		return;

	if (read(tt->fd, &e, sizeof e) != sizeof e) {
		/* If we change the timer between the fd becoming
		 * readable and getting here, there'll be nothing to
		 * read and we get EAGAIN. */
		if (errno != EAGAIN)
			fprintf(stderr, "timer read failed: %s\n",
				strerror(errno));
		return;
	}

	tt->callback(tt);
}

void
toytimer_init(struct toytimer *tt, clockid_t clock, struct display *display,
	      toytimer_cb callback)
{
	memset(tt, 0, sizeof *tt);

	tt->fd = timerfd_create(clock, TFD_CLOEXEC | TFD_NONBLOCK);
	if (tt->fd == -1) {
		fprintf(stderr, "creating timer failed: %s\n",
			strerror(errno));
		abort();
	}

	tt->display = display;
	tt->callback = callback;
	tt->tsk.run = toytimer_fire;
	display_watch_fd(display, tt->fd, EPOLLIN, &tt->tsk);
}

void
toytimer_fini(struct toytimer *tt)
{
	display_unwatch_fd(tt->display, tt->fd);
	close(tt->fd);
	tt->fd = -1;
}

void
toytimer_arm(struct toytimer *tt, const struct itimerspec *its)
{
	int ret;

	ret = timerfd_settime(tt->fd, 0, its, NULL);
	if (ret < 0) {
		fprintf(stderr, "timer setup failed: %s\n", strerror(errno));
		abort();
	}
}

#define USEC_PER_SEC 1000000

void
toytimer_arm_once_usec(struct toytimer *tt, uint32_t usec)
{
	struct itimerspec its;

	its.it_interval.tv_sec = 0;
	its.it_interval.tv_nsec = 0;
	its.it_value.tv_sec = usec / USEC_PER_SEC;
	its.it_value.tv_nsec = (usec % USEC_PER_SEC) * 1000;
	toytimer_arm(tt, &its);
}

void
toytimer_disarm(struct toytimer *tt)
{
	struct itimerspec its = {};

	toytimer_arm(tt, &its);
}
/* Clipboard support */
struct clipboard_data {
	char *text;
	size_t length;
};

static struct clipboard_data clipboard_storage = {NULL, 0};
static struct wl_data_source *clipboard_source = NULL;
static struct display *clipboard_display = NULL;

static void
clipboard_data_source_target(void *data, struct wl_data_source *source, const char *mime_type)
{
	/* Target acknowledged our offer */
	(void)data;
	(void)source;
	(void)mime_type;
}

static void
clipboard_data_source_send(void *data, struct wl_data_source *source,
			    const char *mime_type, int32_t fd)
{
	struct clipboard_data *clip = data;
	
	(void)source;
	(void)mime_type;
	
	if (clip && clip->text) {
		write(fd, clip->text, clip->length);
	}
	close(fd);
}

static void
clipboard_data_source_cancelled(void *data, struct wl_data_source *source)
{
	(void)data;
	
	/* The compositor cancelled our source: another client took the selection,
	 * so the next selection event is not just the echo of our own copy. */
	if (clipboard_display != NULL)
		clipboard_display->clipboard_lost = true;

	if (source == clipboard_source) {
		wl_data_source_destroy(source);
		clipboard_source = NULL;
	}
}

static const struct wl_data_source_listener clipboard_data_source_listener = {
	clipboard_data_source_target,
	clipboard_data_source_send,
	clipboard_data_source_cancelled,
};

int
display_set_clipboard_text(struct display *display, const char *text, size_t length)
{
	if (!display || !display->data_device_manager)
		return -1;
	
	/* Free old clipboard data */
	if (clipboard_storage.text) {
		free(clipboard_storage.text);
		clipboard_storage.text = NULL;
		clipboard_storage.length = 0;
	}
	
	/* Store new clipboard data */
	clipboard_storage.text = malloc(length + 1);
	if (!clipboard_storage.text)
		return -1;
	
	memcpy(clipboard_storage.text, text, length);
	clipboard_storage.text[length] = '\0';
	clipboard_storage.length = length;
	
	/* Destroy old data source if exists */
	if (clipboard_source) {
		wl_data_source_destroy(clipboard_source);
		clipboard_source = NULL;
	}
	
	/* Create new data source */
	clipboard_source = display_create_data_source(display);
	if (!clipboard_source) {
		free(clipboard_storage.text);
		clipboard_storage.text = NULL;
		return -1;
	}
	
	wl_data_source_add_listener(clipboard_source,
				     &clipboard_data_source_listener,
				     &clipboard_storage);
	
	/* Offer text/plain MIME type */
	wl_data_source_offer(clipboard_source, "text/plain;charset=utf-8");
	wl_data_source_offer(clipboard_source, "text/plain");
	wl_data_source_offer(clipboard_source, "STRING");
	wl_data_source_offer(clipboard_source, "UTF8_STRING");
	
	/* Set the selection - need to get input device from first window */
	bool tookSelection = false;
	if (display->input_list.next != &display->input_list) {
		struct input *input = container_of(display->input_list.next,
						   struct input, link);
		if (input->data_device) {
			wl_data_device_set_selection(input->data_device,
						      clipboard_source,
						      display->serial);
			tookSelection = true;
		}
	}

	/* Commit() reports this change itself; remembering that we own the
	 * selection lets us ignore the compositor's echo of it. */
	clipboard_display = display;
	display->clipboard_owned = tookSelection;
	display->clipboard_lost = false;

	return 0;
}


status_t
display_set_clipboard_listener(struct display *display,
	display_clipboard_change_handler_t handler, void *user_data)
{
	if (display == NULL)
		return B_BAD_VALUE;

	display->clipboard_change_handler = handler;
	display->clipboard_change_user_data = user_data;

	return B_OK;
}


status_t
display_clear_clipboard_listener(struct display *display)
{
	if (display == NULL)
		return B_BAD_VALUE;

	display->clipboard_change_handler = NULL;
	display->clipboard_change_user_data = NULL;

	return B_OK;
}

struct clipboard_read_data {
	char *buffer;
	size_t size;
	size_t capacity;
	bool complete;
};

static void
clipboard_receive_func(void *data, size_t len, int32_t x, int32_t y, void *user_data)
{
	struct clipboard_read_data *clip_data = user_data;
	
	(void)x;
	(void)y;
	
	if (len == 0) {
		clip_data->complete = true;
		return;
	}
	
	/* Expand buffer if needed */
	if (clip_data->size + len > clip_data->capacity) {
		size_t new_capacity = clip_data->capacity * 2;
		if (new_capacity < clip_data->size + len)
			new_capacity = clip_data->size + len + 1024;
		
		char *new_buffer = realloc(clip_data->buffer, new_capacity);
		if (!new_buffer)
			return;
		
		clip_data->buffer = new_buffer;
		clip_data->capacity = new_capacity;
	}
	
	memcpy(clip_data->buffer + clip_data->size, data, len);
	clip_data->size += len;
}

char*
display_get_clipboard_text(struct display *display, size_t *out_length)
{
	if (!display)
		return NULL;
	
	if (out_length)
		*out_length = 0;
	
	/* Get input device from first window */
	if (display->input_list.next == &display->input_list)
		return NULL;
	
	struct input *input = container_of(display->input_list.next,
					   struct input, link);
	
	if (!input->selection_offer)
		return NULL;
	
	/* Try to find text/plain mime type */
	const char *mime_type = NULL;
	char **p;
	wl_array_for_each(p, &input->selection_offer->types) {
		if (*p == NULL)
			break;
		if (strcmp(*p, "text/plain;charset=utf-8") == 0 ||
		    strcmp(*p, "text/plain") == 0 ||
		    strcmp(*p, "UTF8_STRING") == 0 ||
		    strcmp(*p, "STRING") == 0) {
			mime_type = *p;
			break;
		}
	}
	
	if (!mime_type)
		return NULL;
	
	/* Set up clipboard read */
	struct clipboard_read_data clip_data = {
		.buffer = malloc(4096),
		.size = 0,
		.capacity = 4096,
		.complete = false
	};
	
	if (!clip_data.buffer)
		return NULL;
	
	/* Request the data */
	data_offer_receive_data(input->selection_offer, mime_type,
				clipboard_receive_func, &clip_data);
	
	/* Process events until data is complete (with timeout) */
	int timeout = 100; /* 1 second */
	while (!clip_data.complete && timeout-- > 0) {
		wl_display_dispatch_pending(display->display);
		wl_display_flush(display->display);
		usleep(10000); /* 10ms */
	}
	
	if (!clip_data.complete) {
		free(clip_data.buffer);
		return NULL;
	}
	
	/* Null-terminate */
	if (clip_data.size + 1 > clip_data.capacity) {
		char *new_buffer = realloc(clip_data.buffer, clip_data.size + 1);
		if (new_buffer)
			clip_data.buffer = new_buffer;
	}
	
	if (clip_data.buffer) {
		clip_data.buffer[clip_data.size] = '\0';
		if (out_length)
			*out_length = clip_data.size;
	}
	
	return clip_data.buffer;
}

int32_t
display_get_app_list(struct display *display, int32_t *team_ids, int32_t max_count)
{
	struct foreign_app *app;
	int32_t count = 0;

	if (display == NULL || team_ids == NULL || max_count <= 0)
		return 0;
	if (display->foreign_toplevel_manager == NULL)
		return 0;

	wl_list_for_each(app, &display->foreign_app_list, link) {
		if (count >= max_count)
			break;
		team_ids[count++] = app->team_id;
	}

	return count;
}


status_t
display_set_app_watcher(struct display *display, display_app_watcher_t watcher,
	void *user_data)
{
	if (display == NULL || watcher == NULL)
		return B_BAD_VALUE;
	if (display->foreign_toplevel_manager == NULL)
		return B_UNSUPPORTED;

	display->app_watcher = watcher;
	display->app_watcher_user_data = user_data;
	return B_OK;
}


status_t
display_clear_app_watcher(struct display *display)
{
	if (display == NULL)
		return B_BAD_VALUE;

	display->app_watcher = NULL;
	display->app_watcher_user_data = NULL;
	return B_OK;
}


status_t
display_get_app_info(struct display *display, int32_t team_id,
	struct cosmoe_backend_app_info *info)
{
	struct foreign_app *app;
	const char *signature;
	const char *name;

	if (display == NULL || info == NULL)
		return B_BAD_VALUE;
	if (display->foreign_toplevel_manager == NULL)
		return B_UNSUPPORTED;

	app = display_find_foreign_app_by_team(display, team_id);
	if (app == NULL)
		return B_ENTRY_NOT_FOUND;

	memset(info, 0, sizeof(*info));
	info->team_id = app->team_id;

	signature = app->app_id != NULL && app->app_id[0] != '\0'
		? app->app_id : app->identifier;
	name = app->title != NULL && app->title[0] != '\0'
		? app->title : signature;

	if (signature != NULL)
		strlcpy(info->signature, signature, sizeof(info->signature));
	if (name != NULL)
		strlcpy(info->name, name, sizeof(info->name));
	if (app->identifier != NULL)
		strlcpy(info->identifier, app->identifier,
			sizeof(info->identifier));

	return B_OK;
}


int32_t
display_get_window_list(struct display *display, int32_t *window_ids,
	int32_t max_count)
{
	struct foreign_toplevel *toplevel;
	int32_t count = 0;

	if (display == NULL || window_ids == NULL || max_count <= 0)
		return 0;

	wl_list_for_each(toplevel, &display->foreign_toplevel_list, link) {
		if (count >= max_count)
			break;

		window_ids[count++] = toplevel->info_id;
	}

	return count;
}


status_t
display_get_window_info(struct display *display, int32_t window_id,
	struct cosmoe_backend_window_info *info)
{
	struct foreign_toplevel *toplevel;
	const char *identifier;
	const char *name;

	if (display == NULL || info == NULL)
		return B_BAD_VALUE;

	wl_list_for_each(toplevel, &display->foreign_toplevel_list, link) {
		if (toplevel->info_id != window_id)
			continue;

		memset(info, 0, sizeof(*info));
		identifier = foreign_toplevel_identifier(toplevel);
		name = toplevel->title;
		if ((name == NULL || name[0] == '\0') && identifier != NULL)
			name = identifier;

		info->window_id = toplevel->info_id;
		info->team_id = toplevel->app != NULL ? toplevel->app->team_id : 0;
		info->workspaces = 0xffffffffu;
		info->feel = 0;
		info->show_hide_level = 0;
		info->is_mini = toplevel->is_minimized ? 1 : 0;
		if (identifier != NULL)
			strlcpy(info->identifier, identifier, sizeof(info->identifier));
		if (name != NULL)
			strlcpy(info->name, name, sizeof(info->name));

		return info->name[0] != '\0' ? B_OK : B_ENTRY_NOT_FOUND;
	}

	return B_ENTRY_NOT_FOUND;
}


static struct wl_seat *
display_get_action_seat(struct display *display)
{
	struct input *input;

	if (display == NULL)
		return NULL;

	wl_list_for_each(input, &display->input_list, link) {
		if (input->seat != NULL)
			return input->seat;
	}

	return NULL;
}


status_t
display_activate_window(struct display *display, int32_t window_id)
{
	struct foreign_toplevel *toplevel;
	struct wl_seat *seat;

	if (display == NULL)
		return B_BAD_VALUE;

	seat = display_get_action_seat(display);
	if (seat == NULL)
		return B_UNSUPPORTED;

	wl_list_for_each(toplevel, &display->foreign_toplevel_list, link) {
		if (toplevel->info_id != window_id)
			continue;

		if (toplevel->is_minimized)
			wl_proxy_marshal_flags((struct wl_proxy *)toplevel->handle,
				ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_UNSET_MINIMIZED, NULL,
				wl_proxy_get_version((struct wl_proxy *)toplevel->handle), 0);
		wl_proxy_marshal_flags((struct wl_proxy *)toplevel->handle,
			ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_ACTIVATE, NULL,
			wl_proxy_get_version((struct wl_proxy *)toplevel->handle), 0,
			seat);
		wl_display_flush(display->display);
		return B_OK;
	}

	return B_ENTRY_NOT_FOUND;
}


status_t
display_minimize_window(struct display *display, int32_t window_id,
	bool minimize)
{
	struct foreign_toplevel *toplevel;

	if (display == NULL)
		return B_BAD_VALUE;

	wl_list_for_each(toplevel, &display->foreign_toplevel_list, link) {
		if (toplevel->info_id != window_id)
			continue;

		if (minimize)
			wl_proxy_marshal_flags((struct wl_proxy *)toplevel->handle,
				ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_SET_MINIMIZED, NULL,
				wl_proxy_get_version((struct wl_proxy *)toplevel->handle), 0);
		else
			wl_proxy_marshal_flags((struct wl_proxy *)toplevel->handle,
				ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_UNSET_MINIMIZED, NULL,
				wl_proxy_get_version((struct wl_proxy *)toplevel->handle), 0);

		wl_display_flush(display->display);
		return B_OK;
	}

	return B_ENTRY_NOT_FOUND;
}


status_t
display_close_window(struct display *display, int32_t window_id)
{
	struct foreign_toplevel *toplevel;

	if (display == NULL)
		return B_BAD_VALUE;

	wl_list_for_each(toplevel, &display->foreign_toplevel_list, link) {
		if (toplevel->info_id != window_id)
			continue;

		wl_proxy_marshal_flags((struct wl_proxy *)toplevel->handle,
			ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_CLOSE, NULL,
			wl_proxy_get_version((struct wl_proxy *)toplevel->handle), 0);
		wl_display_flush(display->display);
		return B_OK;
	}

	return B_NAME_NOT_FOUND;
}



char*
display_get_keymap_text(struct display *display, size_t *out_length)
{
	struct input *input;

	if (out_length != NULL)
		*out_length = 0;
	if (display == NULL)
		return NULL;

	wl_list_for_each(input, &display->input_list, link) {
		if (input->xkb.keymap == NULL)
			continue;

		char* keymapText = xkb_keymap_get_as_string(input->xkb.keymap,
			XKB_KEYMAP_FORMAT_TEXT_V1);
		if (keymapText == NULL)
			return NULL;

		if (out_length != NULL)
			*out_length = strlen(keymapText);
		return keymapText;
	}

	return NULL;
}
