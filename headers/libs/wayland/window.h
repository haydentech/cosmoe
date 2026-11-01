/*
 * Copyright © 2008 Kristian Høgsberg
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

#ifndef _WINDOW_H_
#define _WINDOW_H_

#include "config.h"

#include <stdint.h>
#include <SupportDefs.h>
#include "CosmoeTextInput.h"
#include <time.h>
#include <xkbcommon/xkbcommon.h>
#include <wayland-client.h>
#include <cairo.h>
#include <zalloc.h>
//#include "shared/platform.h"
#include "stubs/wayland-stubs.h"

struct window;
struct widget;
struct display;
struct input;
struct output;
struct tablet;
struct tablet_tool;
struct window_frame;
struct cosmoe_backend_app_info;
struct cosmoe_backend_window_info;

struct task {
	void (*run)(struct task *task, uint32_t events);
	struct wl_list link;
};

#include "rectangle.h"

struct display *
display_create(const int *argc, const char *argv[]);

void
display_destroy(struct display *display);

void
display_set_user_data(struct display *display, void *data);

void *
display_get_user_data(struct display *display);

void
display_set_port(struct display *display, int32_t sender_port_id, int32_t receiver_port_id);

/* Find a window by its BWindow object token */
struct window *
display_find_window_by_token(struct display *display, int32_t token);

/* Set the BWindow object token on this window */
void
window_set_token(struct window *window, int32_t token);

/* Obtain an approximation of the window decorator sizes. Returns left border
	width in borderWidth and top area height in tabHeight (both in pixels). */
void
window_get_decorator_size(struct window *window, int *borderWidth, int *tabHeight);

/* Check if window is a custom (popup/menu) window */
int
window_is_custom(struct window *window);

void
window_set_move_handler(struct window *window, void (*handler)(struct window*, int, int, void*), void *user_data);

struct wl_display *
display_get_display(struct display *display);

int
display_has_subcompositor(struct display *display);

struct wl_compositor *
display_get_compositor(struct display *display);

struct output *
display_get_output(struct display *display);

uint32_t
display_get_serial(struct display *display);

typedef void (*display_global_handler_t)(struct display *display,
					 uint32_t name,
					 const char *interface,
					 uint32_t version, void *data);

void
display_set_global_handler(struct display *display,
			   display_global_handler_t handler);
void
display_set_global_handler_remove(struct display *display,
			   display_global_handler_t remove_handler);
void *
display_bind(struct display *display, uint32_t name,
	     const struct wl_interface *interface, uint32_t version);

typedef void (*display_output_handler_t)(struct output *output, void *data);

enum {
	DISPLAY_APP_WATCH_LAUNCHED = 1,
	DISPLAY_APP_WATCH_QUIT = 2,
};

typedef void (*display_app_watcher_t)(struct display *display, int32_t event,
	int32_t team_id, void *data);

/*
 * The output configure handler is called, when a new output is connected
 * and we know its current mode, or when the current mode changes.
 * Test and set the output user data in your handler to know, if the
 * output is new. Note: 'data' in the configure handler is the display
 * user data.
 */
void
display_set_output_configure_handler(struct display *display,
				     display_output_handler_t handler);

/* Get screen dimensions (primary output allocation) */
void
display_get_screen_dimensions(struct display *display, struct rectangle *allocation);

struct wl_data_source *
display_create_data_source(struct display *display);

#define SURFACE_OPAQUE 0x01
#define SURFACE_SHM    0x02

#define SURFACE_HINT_RESIZE 0x10

cairo_surface_t *
display_create_surface(struct display *display,
		       struct wl_surface *surface,
		       struct rectangle *rectangle,
		       uint32_t flags);

struct wl_buffer *
display_get_buffer_for_surface(struct display *display,
			       cairo_surface_t *surface);

struct wl_cursor_image *
display_get_pointer_image(struct display *display, int pointer);

int32_t
window_create_custom_cursor(const uint8_t* bits, size_t bitsLength,
	int32_t width, int32_t height, int32_t bytesPerRow,
	int32_t colorSpace, int32_t hotX, int32_t hotY);

int
window_delete_custom_cursor(int32_t cursorID);

void
display_defer(struct display *display, struct task *task);

void
display_watch_fd(struct display *display,
		 int fd, uint32_t events, struct task *task);

void
display_unwatch_fd(struct display *display, int fd);

void
display_run(struct display *d);

void
display_trigger_redraw(struct display *display, struct window *window,
	struct widget *widget, const struct rectangle *damage);

void
display_exit(struct display *d);

int
display_get_data_device_manager_version(struct display *d);

/* Clipboard management */
int
display_set_clipboard_text(struct display *display, const char *text, size_t length);

char*
display_get_clipboard_text(struct display *display, size_t *out_length);

/* Called from the display thread when the clipboard content changes */
typedef void (*display_clipboard_change_handler_t)(struct display *display,
	void *data);

status_t
display_set_clipboard_listener(struct display *display,
	display_clipboard_change_handler_t handler, void *user_data);

status_t
display_clear_clipboard_listener(struct display *display);

int32_t
display_get_app_list(struct display *display, int32_t *team_ids, int32_t max_count);

status_t
display_set_app_watcher(struct display *display, display_app_watcher_t watcher,
	void *user_data);

status_t
display_clear_app_watcher(struct display *display);

status_t
display_get_app_info(struct display *display, int32_t team_id,
	struct cosmoe_backend_app_info *info);

int32_t
display_get_window_list(struct display *display, int32_t *window_ids,
	int32_t max_count);

status_t
display_get_window_info(struct display *display, int32_t window_id,
	struct cosmoe_backend_window_info *info);

status_t
display_activate_window(struct display *display, int32_t window_id);

status_t
display_minimize_window(struct display *display, int32_t window_id,
	bool minimize);

status_t
display_close_window(struct display *display, int32_t window_id);

char*
display_get_keymap_text(struct display *display, size_t *out_length);


enum cursor_type {
	CURSOR_BOTTOM_LEFT,
	CURSOR_BOTTOM_RIGHT,
	CURSOR_BOTTOM,
	CURSOR_DRAGGING,
	CURSOR_LEFT_PTR,
	CURSOR_LEFT,
	CURSOR_RIGHT,
	CURSOR_TOP_LEFT,
	CURSOR_TOP_RIGHT,
	CURSOR_TOP,
	CURSOR_IBEAM,
	CURSOR_HAND1,
	CURSOR_WATCH,
	CURSOR_DND_MOVE,
	CURSOR_DND_COPY,
	CURSOR_DND_FORBIDDEN,
	CURSOR_CONTEXT_MENU,
	CURSOR_CROSSHAIR,
	CURSOR_VERTICAL_TEXT,
	CURSOR_ZOOM_IN,
	CURSOR_ZOOM_OUT,
	CURSOR_COLUMN_RESIZE,
	CURSOR_ROW_RESIZE,

	CURSOR_BLANK
};

typedef void (*window_key_handler_t)(struct window *window, struct input *input,
				     uint32_t time, uint32_t key, uint32_t unicode,
				     enum wl_keyboard_key_state state, void *data);

typedef void (*window_text_input_handler_t)(struct window *window,
					      const cosmoe_text_input_event *event,
					      void *data);

typedef void (*window_keyboard_focus_handler_t)(struct window *window,
						struct input *device, void *data);

typedef void (*window_data_handler_t)(struct window *window,
				      struct input *input,
				      float x, float y,
				      const char **types,
				      void *data);

typedef void (*window_drop_handler_t)(struct window *window,
				      struct input *input,
				      int32_t x, int32_t y, void *data);

typedef void (*window_drag_end_handler_t)(struct window *window, void *data);
typedef void (*window_close_handler_t)(void *data);
typedef void (*window_screen_handler_t)(void *data);
typedef void (*window_fullscreen_handler_t)(struct window *window, void *data);

typedef void (*window_output_handler_t)(struct window *window, struct output *output,
					int enter, void *data);
typedef void (*window_state_changed_handler_t)(struct window *window,
					       void *data);


typedef void (*window_locked_pointer_motion_handler_t)(struct window *window,
						       struct input *input,
						       uint32_t time,
						       float x, float y,
						       void *data);

typedef void (*locked_pointer_locked_handler_t)(struct window *window,
						struct input *input,
						void *data);

typedef void (*locked_pointer_unlocked_handler_t)(struct window *window,
						  struct input *input,
						  void *data);

typedef void (*confined_pointer_confined_handler_t)(struct window *window,
						    struct input *input,
						    void *data);

typedef void (*confined_pointer_unconfined_handler_t)(struct window *window,
						      struct input *input,
						      void *data);

typedef void (*widget_resize_handler_t)(struct widget *widget,
					int32_t width, int32_t height,
					void *data);
typedef void (*widget_redraw_handler_t)(struct widget *widget, void *data);

typedef int (*widget_enter_handler_t)(struct widget *widget,
				      struct input *input,
				      float x, float y, void *data);
typedef void (*widget_leave_handler_t)(struct widget *widget,
				       struct input *input, void *data);
typedef int (*widget_motion_handler_t)(struct widget *widget,
				       struct input *input, uint32_t time,
				       float x, float y, void *data);
typedef void (*widget_idle_handler_t)(struct widget *widget,
				      struct input *input, uint32_t time,
				      int32_t x, int32_t y, void *data);
typedef void (*widget_button_handler_t)(struct widget *widget,
					struct input *input, uint32_t time,
					uint32_t button,
					enum wl_pointer_button_state state,
					void *data);
typedef void (*widget_touch_down_handler_t)(struct widget *widget,
					    struct input *input,
					    uint32_t serial,
					    uint32_t time,
					    int32_t id,
					    float x,
					    float y,
					    void *data);
typedef void (*widget_touch_up_handler_t)(struct widget *widget,
					  struct input *input,
					  uint32_t serial,
					  uint32_t time,
					  int32_t id,
					  void *data);
typedef void (*widget_touch_motion_handler_t)(struct widget *widget,
					      struct input *input,
					      uint32_t time,
					      int32_t id,
					      float x,
					      float y,
					      void *data);
typedef void (*widget_touch_frame_handler_t)(struct widget *widget,
					     struct input *input, void *data);
typedef void (*widget_touch_cancel_handler_t)(struct widget *widget,
					      struct input *input, void *data);
typedef void (*widget_axis_handler_t)(struct widget *widget,
				      struct input *input, uint32_t time,
				      uint32_t axis,
				      wl_fixed_t value,
				      void *data);
typedef int (*widget_tablet_tool_motion_handler_t)(struct widget *widget,
						   struct tablet_tool *tool,
						   float x, float y,
						   void *data);
typedef void (*widget_tablet_tool_down_handler_t)(struct widget *widget,
						  struct tablet_tool *tool,
						  void *data);
typedef void (*widget_tablet_tool_up_handler_t)(struct widget *widget,
						struct tablet_tool *tool,
						void *data);
typedef void (*widget_tablet_tool_pressure_handler_t)(struct widget *widget,
						      struct tablet_tool *tool,
						      uint32_t pressure,
						      void *data);
typedef void (*widget_tablet_tool_distance_handler_t)(struct widget *widget,
						      struct tablet_tool *tool,
						      uint32_t distance,
						      void *data);
typedef void (*widget_tablet_tool_tilt_handler_t)(struct widget *widget,
						  struct tablet_tool *tool,
						  int32_t tilt_x, int32_t tilt_y,
						  void *data);
typedef void (*widget_tablet_tool_rotation_handler_t)(struct widget *widget,
						      struct tablet_tool *tool,
						      int32_t rotation,
						      void *data);
typedef void (*widget_tablet_tool_slider_handler_t)(struct widget *widget,
						    struct tablet_tool *tool,
						    int32_t slider,
						    void *data);
typedef void (*widget_tablet_tool_wheel_handler_t)(struct widget *widget,
						   struct tablet_tool *tool,
						   wl_fixed_t degrees,
						   int32_t clicks,
						   void *data);
typedef void (*widget_tablet_tool_proximity_in_handler_t)(struct widget *widget,
							  struct tablet_tool *tool,
							  struct tablet *tablet,
							  void *data);
typedef void (*widget_tablet_tool_proximity_out_handler_t)(struct widget *widget,
							   struct tablet_tool *tool,
							   void *data);
typedef void (*widget_tablet_tool_button_handler_t)(struct widget *widget,
						    struct tablet_tool *tool,
						    uint32_t button,
						    uint32_t state,
						    void *data);
typedef void (*widget_tablet_tool_frame_handler_t)(struct widget *widget,
						   struct tablet_tool *tool,
						   uint32_t time,
						   void *data);

typedef void (*widget_pointer_frame_handler_t)(struct widget *widget,
					       struct input *input,
					       void *data);

typedef void (*widget_axis_source_handler_t)(struct widget *widget,
					     struct input *input,
					     uint32_t source,
					     void *data);

typedef void (*widget_axis_stop_handler_t)(struct widget *widget,
					   struct input *input,
					   uint32_t time,
					   uint32_t axis,
					   void *data);

typedef void (*widget_axis_discrete_handler_t)(struct widget *widget,
					       struct input *input,
					       uint32_t axis,
					       int32_t discrete,
					       void *data);

struct window *
window_create(struct display *display);
struct window *
window_create_custom(struct display *display);

void
window_set_flags(struct window *window, uint32_t flags);

void
window_toggle_always_on_top(struct window *window, int enabled);

int
window_uses_panel(struct window *window);

/* rect tracking's outline over every window, out of `window` as well: a
 * popup of it at (x, y) of its content; 0 if it can't be made */
int
window_show_tracking_outline(struct window *window, int x, int y, int width,
	int height);
void
window_hide_tracking_outline(struct window *window);

int
window_uses_client_side_decorations(struct window *window);

/* Create a popup window at the given screen coordinates. The position will
	be used when creating xdg_popup to anchor the popup at the requested
	location. If parent_window is provided, creates an xdg_popup; otherwise
	creates an xdg_toplevel. */
struct window *
window_popup_create(struct display *display, struct window *parent_window, int x, int y,
		     int width, int height);

void
window_set_parent(struct window *window, struct window *parent_window);
struct window *
window_get_parent(struct window *window);

void
window_set_move_handler(struct window *window, void (*handler)(struct window*, int, int, void*), void *user_data);

void
window_set_move_start_handler(struct window *window,
	void (*handler)(struct window*, void*), void *user_data);

int
window_has_focus(struct window *window);

typedef void (*menu_func_t)(void *data, struct input *input, int index);

void
window_show_menu(struct display *display,
		 struct input *input, uint32_t time, struct window *parent,
		 int32_t x, int32_t y,
		 menu_func_t func, void* user_data, const char **entries, int count);

void
window_show_frame_menu(struct window *window,
		       struct input *input, uint32_t time);

int
window_get_buffer_transform(struct window *window);

void
window_set_buffer_transform(struct window *window,
			    enum wl_output_transform transform);

uint32_t
window_get_buffer_scale(struct window *window);

void
window_set_buffer_scale(struct window *window,
                        int32_t scale);

void
window_set_display_scale_percent(struct window *window,
								 int32_t scale_percent);

uint32_t
window_get_output_scale(struct window *window);

void
window_destroy(struct window *window);

void
window_deferred_destroy(struct window *window);

struct widget *
window_add_widget(struct window *window, void *data);
struct widget *
window_get_topview_widget(struct window *window);
void
window_set_topview_widget(struct window *window, struct widget *widget);
int
window_has_main_widget(struct window *window);

struct window *
widget_get_window(struct widget *widget);

enum subsurface_mode {
	SUBSURFACE_SYNCHRONIZED,
	SUBSURFACE_DESYNCHRONIZED
};

struct widget *
window_add_subsurface(struct window *window, void *data,
		      enum subsurface_mode default_mode);

typedef void (*data_func_t)(void *data, size_t len,
			    int32_t x, int32_t y, void *user_data);

struct display *
window_get_display(struct window *window);
void
window_move(struct window *window, struct input *input, uint32_t time);
void
window_get_allocation(struct window *window, struct rectangle *allocation);
void
window_schedule_redraw(struct window *window);
void
window_schedule_resize(struct window *window, int width, int height);

void window_set_min_max_allocation(struct window *window,
	int min_width, int min_height,
	int max_width, int max_height);

int
window_lock_pointer(struct window *window, struct input *input);

void
window_unlock_pointer(struct window *window);

void
widget_set_locked_pointer_cursor_hint(struct widget *widget,
				      float x, float y);

int
window_confine_pointer_to_rectangles(struct window *window,
				     struct input *input,
				     struct rectangle *rectangles,
				     int num_rectangles);

void
window_update_confine_rectangles(struct window *window,
				 struct rectangle *rectangles,
				 int num_rectangles);

int
window_confine_pointer_to_widget(struct window *window,
				 struct widget *widget,
				 struct input *input);

void
window_unconfine_pointer(struct window *window);

cairo_surface_t *
window_get_surface(struct window *window);

struct wl_surface *
window_get_wl_surface(struct window *window);

struct wl_subsurface *
widget_get_wl_subsurface(struct widget *widget);

enum window_buffer_type {
	WINDOW_BUFFER_TYPE_SHM,
};

void
display_surface_damage(struct display *display, cairo_surface_t *cairo_surface,
		       int32_t x, int32_t y, int32_t width, int32_t height);

void
window_set_buffer_type(struct window *window, enum window_buffer_type type);

enum window_buffer_type
window_get_buffer_type(struct window *window);

int
window_is_fullscreen(struct window *window);

void
window_set_fullscreen(struct window *window, int fullscreen);

int
window_is_maximized(struct window *window);

void
window_set_maximized(struct window *window, int maximized);

int
window_is_resizing(struct window *window);

void
window_set_minimized(struct window *window);

void
window_set_user_data(struct window *window, void *data);

void *
window_get_user_data(struct window *window);

void
window_set_key_handler(struct window *window,
		       window_key_handler_t handler);

void
window_set_text_input_handler(struct window *window,
			      window_text_input_handler_t handler);

void
window_text_input_enable(struct window *window, bool enabled);

void
window_text_input_set_caret_rect(struct window *window,
				 int32_t x, int32_t y, int32_t width, int32_t height);

void
window_text_input_cancel(struct window *window);

bool
display_supports_text_input(struct display *display);

void
window_set_keyboard_focus_handler(struct window *window,
				  window_keyboard_focus_handler_t handler);

void
window_set_data_handler(struct window *window,
			window_data_handler_t handler);

void
window_set_drop_handler(struct window *window,
			window_drop_handler_t handler);

/* Begins a native Wayland drag using the most recent pointer press on window.
 * pixels is optional premultiplied ARGB32 data (width * 4 byte stride) that the
 * compositor shows as the drag icon, with (hotspot_x, hotspot_y) under the
 * pointer. While the drag lasts the compositor owns the pointer and no pointer
 * motion events reach this client, so the drag visual cannot be client-driven. */
void
window_start_drag(struct window *window, const void *pixels,
		int32_t width, int32_t height,
		int32_t hotspot_x, int32_t hotspot_y);

/* Called when the native drag ends, whether it was dropped or cancelled. */
void
window_set_drag_end_handler(struct window *window,
		window_drag_end_handler_t handler);

void
window_set_close_handler(struct window *window,
			 window_close_handler_t handler);
void
window_set_screen_handler(struct window *window,
			 window_screen_handler_t handler);
void
window_set_fullscreen_handler(struct window *window,
			      window_fullscreen_handler_t handler);
void
window_set_output_handler(struct window *window,
			  window_output_handler_t handler);
void
window_set_state_changed_handler(struct window *window,
				 window_state_changed_handler_t handler);

void
window_set_pointer_locked_handler(struct window *window,
				  locked_pointer_locked_handler_t locked,
				  locked_pointer_unlocked_handler_t unlocked);

void
window_set_pointer_confined_handler(struct window *window,
				    confined_pointer_confined_handler_t confined,
				    confined_pointer_unconfined_handler_t unconfined);

void
window_set_locked_pointer_motion_handler(
	struct window *window, window_locked_pointer_motion_handler_t handler);

void
window_set_shadow(struct window *window);

void
window_unset_shadow(struct window *window);

void
window_set_title(struct window *window, const char *title);

void
window_set_appid(struct window *window, const char *appid);

const char *
window_get_title(struct window *window);

const char *
window_get_appid(struct window *window);

void
window_set_text_cursor_position(struct window *window, int32_t x, int32_t y);

enum render_intent {
	RENDER_INTENT_PERCEPTUAL,
	RENDER_INTENT_RELATIVE,
	RENDER_INTENT_RELATIVE_BPC,
	RENDER_INTENT_SATURATION,
	RENDER_INTENT_ABSOLUTE,
};

struct render_intent_info {
	enum render_intent intent;
	uint32_t protocol_intent;
	const char *desc;
};

const struct render_intent_info *
render_intent_info_from(enum render_intent intent);

bool
widget_set_image_description_icc(struct widget *widget, int icc_fd,
				 uint32_t length, uint32_t offset,
				 enum render_intent intent, char **err_msg);

int
widget_set_tooltip(struct widget *parent, char *entry, float x, float y);

void
widget_destroy_tooltip(struct widget *parent);

struct widget *
widget_add_widget(struct widget *parent, void *data);

void
widget_destroy(struct widget *widget);
void
widget_deferred_destroy(struct widget *widget);
void
widget_set_default_cursor(struct widget *widget, int cursor);
void
widget_set_default_tablet_cursor(struct widget *widget, int cursor);
void
widget_get_allocation(struct widget *widget, struct rectangle *allocation);

void
widget_set_user_data(struct widget *widget, void *user_data);

void
widget_set_allocation(struct widget *widget,
		      int32_t x, int32_t y, int32_t width, int32_t height);
void
widget_set_size(struct widget *widget, int32_t width, int32_t height);
void
widget_set_transparent(struct widget *widget, int transparent);
void
widget_schedule_resize(struct widget *widget, int32_t width, int32_t height);

void *
widget_get_user_data(struct widget *widget);

cairo_t *
widget_cairo_create(struct widget *widget);

struct wl_surface *
widget_get_wl_surface(struct widget *widget);

uint32_t
widget_get_last_time(struct widget *widget);

void
widget_input_region_add(struct widget *widget, const struct rectangle *rect);

void
widget_set_redraw_handler(struct widget *widget,
			  widget_redraw_handler_t handler);
void
widget_set_resize_handler(struct widget *widget,
			  widget_resize_handler_t handler);
void
widget_set_enter_handler(struct widget *widget,
			 widget_enter_handler_t handler);
void
widget_set_leave_handler(struct widget *widget,
			 widget_leave_handler_t handler);
void
widget_set_motion_handler(struct widget *widget,
			  widget_motion_handler_t handler);
void
widget_set_button_handler(struct widget *widget,
			  widget_button_handler_t handler);
void
widget_set_touch_down_handler(struct widget *widget,
			      widget_touch_down_handler_t handler);
void
widget_set_touch_up_handler(struct widget *widget,
			    widget_touch_up_handler_t handler);
void
widget_set_touch_motion_handler(struct widget *widget,
				widget_touch_motion_handler_t handler);
void
widget_set_touch_frame_handler(struct widget *widget,
			       widget_touch_frame_handler_t handler);
void
widget_set_touch_cancel_handler(struct widget *widget,
				widget_touch_cancel_handler_t handler);
void
widget_set_axis_handler(struct widget *widget,
			widget_axis_handler_t handler);
void
widget_set_idle_handler(struct widget *widget,
			widget_idle_handler_t handler);
void
widget_set_pointer_frame_handler(struct widget *widget,
				 widget_pointer_frame_handler_t handler);
void
widget_set_axis_handlers(struct widget *widget,
			widget_axis_handler_t axis_handler,
			widget_axis_source_handler_t axis_source_handler,
			widget_axis_stop_handler_t axis_stop_handler,
			widget_axis_discrete_handler_t axis_discrete_handler);
void
widget_set_tablet_tool_axis_handlers(struct widget *widget,
				     widget_tablet_tool_motion_handler_t motion,
				     widget_tablet_tool_pressure_handler_t pressure,
				     widget_tablet_tool_distance_handler_t distance,
				     widget_tablet_tool_tilt_handler_t tilt,
				     widget_tablet_tool_rotation_handler_t rotation,
				     widget_tablet_tool_slider_handler_t slider,
				     widget_tablet_tool_wheel_handler_t wheel);
void
widget_set_tablet_tool_up_handler(struct widget *widget,
				  widget_tablet_tool_up_handler_t handler);
void
widget_set_tablet_tool_down_handler(struct widget *widget,
				    widget_tablet_tool_down_handler_t handler);
void
widget_set_tablet_tool_proximity_handlers(struct widget *widget,
					  widget_tablet_tool_proximity_in_handler_t in_handler,
					  widget_tablet_tool_proximity_out_handler_t out_handler);
void
widget_set_tablet_tool_button_handler(struct widget *widget,
				      widget_tablet_tool_button_handler_t handler);
void
widget_set_tablet_tool_frame_handler(struct widget *widget,
				     widget_tablet_tool_frame_handler_t handler);

void
window_inhibit_redraw(struct window *window);
void
window_uninhibit_redraw(struct window *window);
void
widget_schedule_redraw(struct widget *widget);
void
widget_set_use_cairo(struct widget *widget, int use_cairo);

/*
 * Sets the viewport destination for the widget's surface
 * return 0 on success and -1 on failure. Set width and height to
 * -1 to reset the viewport.
 */
int
widget_set_viewport_destination(struct widget *widget, int width, int height);

void
widget_set_display_scale_percent(struct widget *widget, int32_t scale_percent);

struct widget *
window_frame_create(struct window *window, void *data);

struct widget *
window_frame_get_widget(struct window_frame *frame);

struct widget *
window_get_frame_child(struct window *window);

void
window_frame_set_child_size(struct widget *widget, int child_width,
			    int child_height);

void
input_set_pointer_image(struct input *input, int pointer);

void
input_get_position(struct input *input, int32_t *x, int32_t *y);

int
input_get_touch(struct input *input, int32_t id, float *x, float *y);

#define MOD_SHIFT_MASK		0x01
#define MOD_ALT_MASK		0x02
#define MOD_CONTROL_MASK	0x04

uint32_t
input_get_modifiers(struct input *input);

void
touch_grab(struct input *input, int32_t touch_id);

void
touch_ungrab(struct input *input);

void
input_grab(struct input *input, struct widget *widget, uint32_t button);

void
input_ungrab(struct input *input);

struct widget *
input_get_focus_widget(struct input *input);

struct display *
input_get_display(struct input *input);

struct wl_seat *
input_get_seat(struct input *input);

struct wl_data_device *
input_get_data_device(struct input *input);

void
input_set_selection(struct input *input,
		    struct wl_data_source *source, uint32_t time);

void
input_accept(struct input *input, const char *type);


void
input_receive_drag_data(struct input *input, const char *mime_type,
			data_func_t func, void *user_data);
int
input_receive_drag_data_to_fd(struct input *input,
			      const char *mime_type, int fd);

int
input_receive_selection_data(struct input *input, const char *mime_type,
			     data_func_t func, void *data);
int
input_receive_selection_data_to_fd(struct input *input,
				   const char *mime_type, int fd);

void
output_set_user_data(struct output *output, void *data);

void *
output_get_user_data(struct output *output);

void
output_set_destroy_handler(struct output *output,
			   display_output_handler_t handler);

void
output_get_allocation(struct output *output, struct rectangle *allocation);

struct wl_output *
output_get_wl_output(struct output *output);

enum wl_output_transform
output_get_transform(struct output *output);

uint32_t
output_get_scale(struct output *output);

const char *
output_get_make(struct output *output);

const char *
output_get_model(struct output *output);

void
keysym_modifiers_add(struct wl_array *modifiers_map,
		     const char *name);

xkb_mod_mask_t
keysym_modifiers_get_mask(struct wl_array *modifiers_map,
			  const char *name);

uint32_t
tablet_tool_get_type(struct tablet_tool *tool);

uint64_t
tablet_tool_get_serial(struct tablet_tool *tool);

uint64_t
tablet_tool_get_hwid(struct tablet_tool *tool);

void
tablet_tool_set_cursor_image(struct tablet_tool *tool, int cursor);

struct toytimer;
typedef void (*toytimer_cb)(struct toytimer *);

struct toytimer {
	struct display *display;
	struct task tsk;
	int fd;
	toytimer_cb callback;
};

void
toytimer_init(struct toytimer *tt, clockid_t clock, struct display *display,
	      toytimer_cb callback);

void
toytimer_fini(struct toytimer *tt);

void
toytimer_arm(struct toytimer *tt, const struct itimerspec *its);

void
toytimer_arm_once_usec(struct toytimer *tt, uint32_t usec);

void
toytimer_disarm(struct toytimer *tt);

#endif
