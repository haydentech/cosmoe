/*
 * Copyright 2025-2026, Bill Hayden
 * Distributed under the terms of the MIT License.
 *
 * X11 backend implementation - wraps X11 window code
 */

#include "CosmoeBackend.h"
#include "FileURIList.h"
#include <Rect.h>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <string.h>
#include <vector>
#include <sys/wait.h>

// Include X11 window header from src/system/X11/
extern "C" {
#include "window.h"
#include <X11/Xresource.h>
#ifdef HAVE_XRANDR
#include <X11/extensions/Xrandr.h>
#endif
}

// Forward declare the move shim so it can be used by the C++ backend
// class before the shim is defined below.
extern "C" void x11_move_shim(struct window* w, int x, int y, void* user_data);
extern "C" void x11_focus_shim(struct window* w, bool focused, void* user_data);

// Hokku: files dropped from other applications (XDND), as Wayland's
struct X11FileDropTarget {
	BPrivate::file_drop_handler_t	handler;
	BPrivate::backend_widget_t	widget;
	void*				userData;
};

// (only the display thread sets them and receives drops)
static std::map<struct window*, X11FileDropTarget*> sFileDropTargets;


static void
x11_uri_dropped(struct window* window, int x, int y, const char* data,
	size_t length, void* userData)
{
	(void)window;
	X11FileDropTarget* target = (X11FileDropTarget*)userData;
	if (target == NULL || target->handler == NULL)
		return;
	std::vector<std::string> paths = BPrivate::paths_for_uri_list(data,
		length);
	if (paths.empty())
		return;
	std::vector<const char*> list;
	for (size_t i = 0; i < paths.size(); i++)
		list.push_back(paths[i].c_str());
	target->handler(target->widget, (float)x, (float)y, list.data(),
		(int32_t)list.size(), target->userData);
}


static std::string
single_quote(const char* value)
{
	std::string quoted("'");
	if (value != NULL) {
		for (const char* ch = value; *ch != '\0'; ch++) {
			if (*ch == '\'')
				quoted += "'\\''";
			else
				quoted += *ch;
		}
	}
	quoted += "'";
	return quoted;
}


static std::vector<std::string>
split_csv_list(const char* value)
{
	std::vector<std::string> tokens;
	if (value == NULL || value[0] == '\0')
		return tokens;

	std::string text(value);
	size_t start = 0;
	while (start <= text.size()) {
		size_t comma = text.find(',', start);
		std::string token = text.substr(start,
			comma == std::string::npos ? std::string::npos : comma - start);
		const size_t first = token.find_first_not_of(" \t");
		const size_t last = token.find_last_not_of(" \t");
		if (first != std::string::npos)
			tokens.push_back(token.substr(first, last - first + 1));
		if (comma == std::string::npos)
			break;
		start = comma + 1;
	}

	return tokens;
}


static bool
read_command_output(const char* command, std::string& output)
{
	FILE* pipe = popen(command, "r");
	if (pipe == NULL)
		return false;

	output.clear();
	char buffer[512];
	while (fgets(buffer, sizeof(buffer), pipe) != NULL)
		output += buffer;

	const int status = pclose(pipe);
	return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}


static std::string
trim_string(const std::string& value)
{
	const std::string::size_type start = value.find_first_not_of(" \t\r\n");
	if (start == std::string::npos)
		return std::string();

	const std::string::size_type end = value.find_last_not_of(" \t\r\n");
	return value.substr(start, end - start + 1);
}

namespace BPrivate {

class X11Backend : public CosmoeBackend {
public:
	X11Backend() {}
	virtual ~X11Backend() {}

	// Display management
	virtual backend_display_t DisplayCreate(int* argc, char** argv)
	{
		return (backend_display_t)display_create(argc, argv);
	}

	virtual void DisplayDestroy(backend_display_t display)
	{
		// X11 window.h doesn't have display_destroy yet - may need to add
		// For now, do nothing - X will clean up on exit
		(void)display;
	}

	virtual void DisplayRun(backend_display_t display)
	{
		display_run((struct display*)display);
	}

	virtual void DisplayExit(backend_display_t display)
	{
		display_exit((struct display*)display);
	}

	virtual void DisplayTriggerRedraw(backend_display_t display,
				 backend_window_t window,
				 backend_widget_t widget,
				 const struct rectangle* damage)
	{
		display_trigger_redraw((struct display*)display,
				      (struct window*)window,
				      (struct widget*)widget, damage);
	}

	virtual void DisplayGetScreenDimensions(backend_display_t display, struct rectangle* allocation)
	{
		if (!allocation) return;
		allocation->x = 0;
		allocation->y = 0;
		if (!display) {
			allocation->width = 0;
			allocation->height = 0;
			return;
		}
		display_get_screen_dimensions((struct display*)display, allocation);
	}

	virtual void* DisplayGetUserData(backend_display_t display)
	{
		// X11 window.h doesn't have user data APIs yet
		// May need to add these, or maintain separate mapping
		(void)display;
		return NULL;
	}

	virtual void DisplaySetUserData(backend_display_t display, void* data)
	{
		// X11 window.h doesn't have user data APIs yet
		(void)display;
		(void)data;
	}

	virtual void DisplaySetPort(backend_display_t display, int32_t sender_port_id, int32_t receiver_port_id)
	{
		display_set_port((struct display*)display, sender_port_id, receiver_port_id);
	}

	// Cursor management
	virtual int32_t DisplayConvertCursor(int32_t beCursorID)
	{
		// TODO: Implement X11 cursor mapping
		// For now, just return the Be cursor ID
		return beCursorID;
	}

	virtual int32_t DisplayCreateCustomCursor(const uint8_t* bits,
		size_t bitsLength, int32_t width, int32_t height,
		int32_t bytesPerRow, int32_t colorSpace,
		int32_t hotX, int32_t hotY)
	{
		return window_create_custom_cursor(bits, bitsLength, width, height,
			bytesPerRow, colorSpace, hotX, hotY);
	}

	virtual status_t DisplayDeleteCustomCursor(int32_t backendCursorID)
	{
		return window_delete_custom_cursor(backendCursorID) == 0 ? B_OK : B_ERROR;
	}

	// Clipboard management
	virtual int DisplaySetClipboardText(backend_display_t display, const char* text, size_t length)
	{
		return display_set_clipboard_text((struct display*)display, text, length);
	}

	virtual char* DisplayGetClipboardText(backend_display_t display, size_t* out_length)
	{
		return display_get_clipboard_text((struct display*)display, out_length);
	}

	virtual status_t DisplaySetClipboardListener(backend_display_t display,
		clipboard_change_handler_t handler, void* userData)
	{
		return display_set_clipboard_listener((struct display*)display,
			(display_clipboard_change_handler_t)handler, userData);
	}

	virtual status_t DisplayClearClipboardListener(backend_display_t display)
	{
		return display_clear_clipboard_listener((struct display*)display);
	}

	virtual int32_t DisplayGetAppList(backend_display_t display, int32_t* teamIDs,
		int32_t maxCount)
	{
		return display_get_app_list((struct display*)display, teamIDs,
			maxCount);
	}

	virtual status_t DisplaySetAppWatcher(backend_display_t display,
		app_watcher_t watcher, void* userData)
	{
		return display_set_app_watcher((struct display*)display,
			(display_app_watcher_t)watcher, userData);
	}

	virtual status_t DisplayClearAppWatcher(backend_display_t display)
	{
		return display_clear_app_watcher((struct display*)display);
	}

	virtual status_t DisplayGetAppInfo(backend_display_t display, int32_t teamID,
		::cosmoe_backend_app_info* info)
	{
		return display_get_app_info((struct display*)display, teamID, info);
	}

	virtual int32_t DisplayGetWindowList(backend_display_t display,
		int32_t* windowIDs, int32_t maxCount)
	{
		return display_get_window_list((struct display*)display, windowIDs,
			maxCount);
	}

	virtual status_t DisplayGetWindowInfo(backend_display_t display,
		int32_t windowID, ::cosmoe_backend_window_info* info)
	{
		return display_get_window_info((struct display*)display, windowID,
			info);
	}

	virtual status_t DisplayActivateWindow(backend_display_t display,
		int32_t windowID)
	{
		return display_activate_window((struct display*)display, windowID);
	}

	virtual status_t DisplayMinimizeWindow(backend_display_t display,
		int32_t windowID, bool minimize)
	{
		return display_minimize_window((struct display*)display, windowID,
			minimize);
	}

	virtual status_t DisplayCloseWindow(backend_display_t display,
		int32_t windowID)
	{
		return display_close_window((struct display*)display, windowID);
	}

	// (on the screen: the content's position plus the window's coordinates)
	virtual bool WindowShowTrackingOutline(backend_window_t window,
		int32_t x, int32_t y, int32_t width, int32_t height)
	{
		struct window* w = (struct window*)window;
		int wx = 0, wy = 0;
		window_get_position(w, &wx, &wy);
		display_show_tracking_outline(window_get_display(w), wx + x, wy + y,
			width, height);
		return true;
	}

	virtual void WindowHideTrackingOutline(backend_window_t window)
	{
		display_hide_tracking_outline(window_get_display((struct window*)window));
	}

	virtual status_t DisplayReadScreen(backend_display_t display, int32_t x,
		int32_t y, int32_t width, int32_t height, void* bits,
		int32_t bytesPerRow)
	{
		return display_read_screen((struct display*)display, x, y, width,
			height, bits, bytesPerRow);
	}

	virtual status_t SetKeymap(const char* layout, const char* variant,
		const char* options, const char* model)
	{
		if (layout == NULL || layout[0] == '\0')
			return B_BAD_VALUE;

		std::string command("setxkbmap");
		if (model != NULL && model[0] != '\0') {
			command += " -model ";
			command += single_quote(model);
		}

		command += " -layout ";
		command += single_quote(layout);

		if (variant != NULL && variant[0] != '\0') {
			command += " -variant ";
			command += single_quote(variant);
		}

		command += " -option ''";
		std::vector<std::string> optionList = split_csv_list(options);
		for (size_t i = 0; i < optionList.size(); i++) {
			command += " -option ";
			command += single_quote(optionList[i].c_str());
		}

		const int status = system(command.c_str());
		if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
			return B_ERROR;

		return B_OK;
	}

	virtual status_t GetKeymapSettings(char** layout, char** variant,
		char** options, char** model)
	{
		if (layout != NULL)
			*layout = NULL;
		if (variant != NULL)
			*variant = NULL;
		if (options != NULL)
			*options = NULL;
		if (model != NULL)
			*model = NULL;

		std::string output;
		if (!read_command_output("setxkbmap -query 2>/dev/null", output))
			return B_ERROR;

		std::string layoutValue;
		std::string variantValue;
		std::string optionsValue;
		std::string modelValue;

		std::stringstream stream(output);
		std::string line;
		while (std::getline(stream, line)) {
			const std::string::size_type colon = line.find(':');
			if (colon == std::string::npos)
				continue;

			const std::string key = trim_string(line.substr(0, colon));
			const std::string value = trim_string(line.substr(colon + 1));
			if (key == "layout")
				layoutValue = value;
			else if (key == "variant")
				variantValue = value;
			else if (key == "options")
				optionsValue = value;
			else if (key == "model")
				modelValue = value;
		}

		if (layoutValue.empty())
			return B_ERROR;

		if (layout != NULL) {
			*layout = strdup(layoutValue.c_str());
			if (*layout == NULL)
				return B_NO_MEMORY;
		}
		if (variant != NULL)
			*variant = strdup(variantValue.c_str());
		if (options != NULL)
			*options = strdup(optionsValue.c_str());
		if (model != NULL)
			*model = strdup(modelValue.c_str());

		return B_OK;
	}

	// Window management
	virtual backend_window_t WindowLookupByToken(backend_display_t display, int32_t token)
	{
		return (backend_window_t)display_find_window_by_token((struct display*)display, token);
	}

	virtual backend_window_t WindowCreate(backend_display_t display,
		int32_t token, uint32_t look, uint32_t feel, uint32_t flags, bool offscreen,
		void* data)
	{
		(void)feel;
		// Create X11 window (offscreen parameter currently ignored)
		struct window* win = window_create((struct display*)display, look,
			flags);
		if (win) {
			window_set_token(win, token);
			window_set_user_data(win, data);
		}
		return (backend_window_t)win;
	}

	virtual backend_window_t WindowPopupCreate(backend_display_t display, int32_t token, int32_t parent_token, int32_t x, int32_t y, int32_t width, int32_t height, void* data)
	{
		(void)width;
		(void)height;
		struct window* parent = display_find_window_by_token((struct display*)display, parent_token);
		// Create a borderless override-redirect popup suitable for menus
		struct window* win = window_popup_create((struct display*)display, parent, x, y);
		if (win) {
			window_set_token(win, token);
			window_set_user_data(win, data);
		}
		return (backend_window_t)win;
	}

	virtual void WindowframeSetResizeHandler(backend_window_t window,
						 windowframe_resize_handler_t handler)
	{
		// X11 doesn't have separate window frames - set resize handler on window itself
		
		if (window) {
			// In X11, the window itself needs a resize handler, as there is no windowframe widget
			window_set_resize_handler((struct window*)window, (widget_resize_handler_t)handler);
		}
	}

	virtual void WindowDestroy(backend_window_t window)
	{
		std::map<struct window*, X11FileDropTarget*>::iterator target
			= sFileDropTargets.find((struct window*)window);
		if (target != sFileDropTargets.end()) {
			window_set_uri_drop_handler(target->first, NULL, NULL);
			delete target->second;
			sFileDropTargets.erase(target);
		}
		window_deferred_destroy((struct window*)window);
	}

	virtual void WindowShow(backend_window_t window)
	{
		window_show((struct window*)window);
	}

	virtual void WindowHide(backend_window_t window)
	{
		window_hide((struct window*)window);
	}

	virtual void WindowSetAppId(backend_window_t window, const char* appId)
	{
		window_set_appid((struct window*)window, appId);
	}

	virtual void WindowSetParent(backend_window_t window, backend_window_t parent_window)
	{
		window_set_parent((struct window*)window, (struct window*)parent_window);
	}

	virtual void WindowScheduleResize(backend_window_t window, int width, int height)
	{
		window_schedule_resize((struct window*)window, width, height);
	}

	virtual void WindowSetMinMaxAllocation(backend_window_t window,
				      int min_width, int min_height,
				      int max_width, int max_height)
	{
		window_set_min_max_allocation((struct window*)window,
				      min_width, min_height,
				      max_width, max_height);
	}

	virtual void WindowVerifySize(backend_window_t window, struct rectangle& frame)
	{
		(void)window;
		(void)frame;
	}

	// PortLink message handling implementations
	virtual void WindowSetTitle(backend_window_t window, const char* title)
	{
		window_set_title((struct window*)window, title);
	}

	virtual void WindowSetLook(backend_window_t window, uint32_t look)
	{
		window_set_look((struct window*)window, look);
	}

	virtual void WindowSetFeel(backend_window_t window, uint32_t feel)
	{
		window_set_feel((struct window*)window, feel);
	}

	virtual void WindowSetFlags(backend_window_t window, uint32_t flags)
	{
		window_set_flags((struct window*)window, flags);
	}

	virtual void WindowResize(backend_window_t window, float width, float height,
					  float* outWidth, float* outHeight)
	{
		int32_t scheduledWidth = (int32_t)width;
		int32_t scheduledHeight = (int32_t)height;
		window_schedule_resize((struct window*)window, scheduledWidth, scheduledHeight);
		if (outWidth)
			*outWidth = (float)scheduledWidth;
		if (outHeight)
			*outHeight = (float)scheduledHeight;
	}

	virtual void WindowMinimize(backend_window_t window, bool minimize)
	{
		window_minimize((struct window*)window, minimize);
	}

	virtual void WindowActivate(backend_window_t window, bool active)
	{
		window_activate((struct window*)window, active);
	}

	virtual bool WindowIsFront(backend_window_t window)
	{
		return window_is_front((struct window*)window);
	}

	virtual void WindowSetSizeLimits(backend_window_t window,
	                                  float minWidth, float maxWidth,
	                                  float minHeight, float maxHeight,
	                                  BRect* outFrame,
	                                  float* outMinWidth, float* outMaxWidth,
	                                  float* outMinHeight, float* outMaxHeight)
	{
		// Set the size limits
		window_set_min_max_allocation((struct window*)window,
			(int)minWidth, (int)minHeight,
			(int)maxWidth, (int)maxHeight);

		if (outFrame != NULL) {
			float adjustedWidth = outFrame->Width();
			float adjustedHeight = outFrame->Height();

			if (adjustedWidth < minWidth)
				adjustedWidth = minWidth;
			if (adjustedHeight < minHeight)
				adjustedHeight = minHeight;

			if (maxWidth > 0 && adjustedWidth > maxWidth)
				adjustedWidth = maxWidth;
			if (maxHeight > 0 && adjustedHeight > maxHeight)
				adjustedHeight = maxHeight;

			if (adjustedWidth != outFrame->Width()
				|| adjustedHeight != outFrame->Height()) {
				window_schedule_resize((struct window*)window,
					(int32_t)adjustedWidth, (int32_t)adjustedHeight);
				outFrame->right = outFrame->left + adjustedWidth;
				outFrame->bottom = outFrame->top + adjustedHeight;
			}
		}

		// Return the enforced limits (X11 doesn't modify them)
		if (outMinWidth) *outMinWidth = minWidth;
		if (outMaxWidth) *outMaxWidth = maxWidth;
		if (outMinHeight) *outMinHeight = minHeight;
		if (outMaxHeight) *outMaxHeight = maxHeight;
	}


	virtual void WindowSetKeyHandler(backend_window_t window,
				 key_handler_t handler)
	{
		window_set_key_handler((struct window*)window,
				      (window_key_handler_t)handler);
	}

	virtual void WindowSetCloseHandler(backend_window_t window,
				   close_handler_t handler)
	{
		window_set_close_handler((struct window*)window,
					(window_close_handler_t)handler);
	}

	virtual void WindowSetScreenHandler(backend_window_t window,
				   screen_handler_t handler)
	{
		window_set_screen_handler((struct window*)window,
					(window_screen_handler_t)handler);
	}

	virtual backend_display_t WindowGetDisplay(backend_window_t window)
	{
		return (backend_display_t)window_get_display((struct window*)window);
	}

	// For compatibility with BeOS/Haiku, this gets the position of the topview, i.e. excluding window decorations
	virtual void WindowGetPosition(backend_window_t window, int32_t* x, int32_t* y)
	{
		int wx = 0, wy = 0;
		window_get_position((struct window*)window, &wx, &wy);
		if (x) *x = wx;
		if (y) *y = wy;
	}

	// For compatibility with BeOS/Haiku, this sets the position of the topview, i.e. excluding window decorations
	virtual void WindowSetPosition(backend_window_t window, int32_t x, int32_t y)
	{
		/* Move the X11 window to the specified absolute coordinates */
		if (!window) return;
		int dx = 0, dy = 0;
		window_get_decorator_size((struct window*)window, &dx, &dy);
		window_set_position((struct window*)window, x - dx, y - dy);
	}

	virtual void WindowGetDecoratorSize(backend_window_t window, int32_t* borderWidth, int32_t* tabHeight)
	{
		// Delegate to the C implementation in window.c which performs the
		// actual X11 frame extents lookup (EWMH _NET_FRAME_EXTENTS) and other
		// fallbacks. This keeps the backend consistent with the C API layer.
		window_get_decorator_size((struct window*)window, borderWidth, tabHeight);
	}


	virtual void WindowSetMoveHandler(backend_window_t window, move_handler_t handler, void* user_data)
	{
		struct window* w = (struct window*)window;
		if (!w) return;

		window_set_move_handler(w, (void (*)(struct window*, int, int, void*))handler, user_data);
	}

	virtual void WindowSetMoveStartHandler(backend_window_t window,
		move_start_handler_t handler, void* user_data)
	{
		struct window* w = (struct window*)window;
		if (!w)
			return;

		window_set_move_start_handler(w,
			(void (*)(struct window*, void*))handler, user_data);
	}

	virtual void WindowSetFocusHandler(backend_window_t window, focus_handler_t handler, void* user_data)
	{
		struct window* w = (struct window*)window;
		if (!w) return;

		window_set_focus_handler(w, (void (*)(struct window*, bool, void*))handler, user_data);
	}

	virtual void WindowSetFileDropHandler(backend_window_t window,
		backend_widget_t widget, file_drop_handler_t handler, void* user_data)
	{
		struct window* w = (struct window*)window;
		if (w == NULL)
			return;
		X11FileDropTarget*& target = sFileDropTargets[w];
		if (handler == NULL) {
			delete target;
			sFileDropTargets.erase(w);
			window_set_uri_drop_handler(w, NULL, NULL);
			return;
		}
		if (target == NULL)
			target = new X11FileDropTarget;
		target->handler = handler;
		target->widget = widget;
		target->userData = user_data;
		window_set_uri_drop_handler(w, x11_uri_dropped, target);
	}

	virtual void* WindowGetUserData(backend_window_t window)
	{
		return window_get_user_data((struct window*)window);
	}

	virtual cairo_surface_t* WindowGetSurface(backend_window_t window)
	{
		// X11 doesn't expose cairo surfaces through this API yet
		(void)window;
		return NULL;
	}

	virtual void WindowGetTopviewOffset(backend_window_t window,
					    int32_t* offset_h, int32_t* offset_v)
	{
		// X11 doesn't need topview offsets
		if (offset_h) *offset_h = 0;
		if (offset_v) *offset_v = 0;
	}

	// Widget management
	virtual backend_widget_t WindowAddWidget(backend_window_t window, void* data)
	{
		// X11 doesn't distinguish between subsurfaces and regular widgets
		// Both just use window_add_widget
		return (backend_widget_t)window_add_widget((struct window*)window, data);
	}

	virtual void WidgetDestroy(backend_widget_t widget)
	{
		widget_deferred_destroy((struct widget*)widget);
	}

	virtual void WidgetSetRedrawHandler(backend_widget_t widget,
					   redraw_handler_t handler)
	{
		if (widget) {
			widget_set_redraw_handler((struct widget*)widget, (widget_redraw_handler_t)handler);
		}
	}

	virtual void WidgetSetResizeHandler(backend_widget_t widget,
					   resize_handler_t handler)
	{
		if (widget) {
			widget_set_resize_handler((struct widget*)widget, (widget_resize_handler_t)handler);
		}
	}

	virtual void WidgetSetButtonHandler(backend_widget_t widget,
					   button_handler_t handler)
	{
		widget_set_button_handler((struct widget*)widget, (widget_button_handler_t)handler);
	}


	virtual void WidgetSetMotionHandler(backend_widget_t widget, motion_handler_t handler)
	{
		widget_set_motion_handler((struct widget*)widget, (widget_motion_handler_t)handler);
	}

	virtual void WidgetSetAxisHandler(backend_widget_t widget, axis_handler_t handler)
	{
		widget_set_axis_handler((struct widget*)widget, (widget_axis_handler_t)handler);
	}

	virtual void WidgetSetIdleHandler(backend_widget_t widget, idle_handler_t handler)
	{
		widget_set_idle_handler((struct widget*)widget, (widget_idle_handler_t)handler);
	}


	virtual void WidgetGetAllocation(backend_widget_t widget,
					 struct rectangle* allocation) {
		widget_get_allocation((struct widget*)widget, allocation);
	}


	virtual void WidgetScheduleResize(backend_widget_t widget, int32_t width, int32_t height)
	{
		// TODO: Implement in X11 window.c
		(void)widget;
		(void)width;
		(void)height;
	}

	virtual void WidgetScheduleRedraw(backend_widget_t widget)
	{
		widget_schedule_redraw((struct widget*)widget);
	}

	virtual backend_window_t WidgetGetWindow(backend_widget_t widget)
	{
		// TODO: Implement X11 widget get window
		return NULL;
	}

	virtual void WidgetSetUserData(backend_widget_t widget, void *user_data)
	{
		widget_set_user_data((struct widget*)widget, user_data);
	}

	virtual void WidgetSetAllocation(backend_widget_t widget,
					 int32_t x, int32_t y,
					 int32_t width, int32_t height)
	{
		// TODO: Implement X11 widget allocation setter
	}

	// Input management
	virtual void InputGetPosition(void* input, int32_t* x, int32_t* y)
	{
		// In X11, input is actually a widget pointer
		// We get the mouse position from the widget's window
		if (input) {
			struct widget* widget = (struct widget*)input;
			struct window* window = widget_get_window(widget);
			if (window) {
				window_get_mouse_position(window, x, y);
				return;
			}
		}
		// Fallback
		if (x) *x = 0;
		if (y) *y = 0;
	}

	virtual cairo_t* WidgetCairoCreate(backend_widget_t widget)
	{
		return widget_cairo_create((struct widget*)widget);
	}

	// Display scaling support
	virtual void WindowSetBufferScale(backend_window_t window, int32_t scale)
	{
		// X11 doesn't have native buffer scale protocol like Wayland
		// Scaling is handled via Cairo device scale in the application
		(void)window;
		(void)scale;
	}

	virtual void WidgetSetBufferScale(backend_widget_t widget, int32_t scale)
	{
		// X11 doesn't have native buffer scale protocol like Wayland
		// Scaling is handled via Cairo device scale in the application
		(void)widget;
		(void)scale;
	}

	virtual int32_t WindowGetDisplayScale(backend_window_t window)
	{
	struct window* win = (struct window*)window;
	if (!win)
		return 100;
	
	Display* display = window_get_xdisplay(win);
	if (!display)
		return 100;
	
	int32_t scalePercent = 100;		// Method 1: Check Xft.dpi resource (set by desktop environment)
		char* resource = XResourceManagerString(display);
		if (resource) {
			XrmDatabase db = XrmGetStringDatabase(resource);
			if (db) {
				char* type = NULL;
				XrmValue value;
				if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value)) {
					if (type && strcmp(type, "String") == 0) {
						int dpi = atoi((char*)value.addr);
						if (dpi > 0) {
							// 96 DPI = 100%, 192 DPI = 200%, 288 DPI = 300%
							int scale = (dpi + 48) / 96;
							if (scale >= 1 && scale <= 4) {
								XrmDestroyDatabase(db);
								return scale * 100;
							}
						}
					}
				}
				XrmDestroyDatabase(db);
			}
		}
		
#ifdef HAVE_XRANDR
		// Method 2: Calculate DPI from monitor physical dimensions via XRandR
		Window x_window = window_get_xwindow(win);
		if (x_window != None) {
			// Get screen resources
			XRRScreenResources* resources = XRRGetScreenResourcesCurrent(
				display, DefaultRootWindow(display));
			
			if (resources) {
				// Get window position to determine which monitor it's on
				XWindowAttributes attrs;
				if (XGetWindowAttributes(display, x_window, &attrs)) {
					int window_x = attrs.x + attrs.width / 2;   // Center of window
					int window_y = attrs.y + attrs.height / 2;
					
					// Check each output to find the one containing the window
					for (int i = 0; i < resources->noutput; i++) {
						XRROutputInfo* output_info = XRRGetOutputInfo(
							display, resources, resources->outputs[i]);
						
						if (!output_info || output_info->connection != RR_Connected
							|| output_info->crtc == None) {
							if (output_info)
								XRRFreeOutputInfo(output_info);
							continue;
						}
						
						XRRCrtcInfo* crtc = XRRGetCrtcInfo(
							display, resources, output_info->crtc);
						
						if (crtc) {
							// Check if window center is on this CRTC
							if (window_x >= crtc->x 
								&& window_x < crtc->x + (int)crtc->width
								&& window_y >= crtc->y 
								&& window_y < crtc->y + (int)crtc->height) {
								
								// Calculate DPI from physical dimensions
								if (output_info->mm_width > 0 && crtc->width > 0) {
									double dpi = (crtc->width * 25.4) 
										/ output_info->mm_width;
									int calculated_scale = (int)((dpi + 48.0) / 96.0);
									
									if (calculated_scale >= 1 && calculated_scale <= 4) {
										scalePercent = calculated_scale * 100;
									}
								}
								
								XRRFreeCrtcInfo(crtc);
								XRRFreeOutputInfo(output_info);
								break;
							}
							
							XRRFreeCrtcInfo(crtc);
						}
						
						XRRFreeOutputInfo(output_info);
					}
				}
				
				XRRFreeScreenResources(resources);
			}
		}
		
		if (scalePercent > 100)
			return scalePercent;
#endif
		
		// Method 3: Check GDK_SCALE environment variable (GNOME/GTK)
		const char* gdk_scale = getenv("GDK_SCALE");
		if (gdk_scale) {
			int env_scale = atoi(gdk_scale);
			if (env_scale >= 1 && env_scale <= 4)
				return env_scale * 100;
		}
		
		// Method 4: Check QT_SCALE_FACTOR
		const char* qt_scale = getenv("QT_SCALE_FACTOR");
		if (qt_scale) {
			float qt_scale_f = atof(qt_scale);
			if (qt_scale_f >= 1.0) {
				int env_scale = (int)(qt_scale_f + 0.5);
				if (env_scale >= 1 && env_scale <= 4)
					return env_scale * 100;
			}
		}
		
		return 100;
	}

	// Backend identification
	virtual backend_type GetType() const
	{
		return BACKEND_X11;
	}

	virtual const char* GetName() const
	{
		return "X11";
	}
};

} // namespace BPrivate


// Export C functions for dynamic loading
extern "C" {
	/* C wrapper for processing backend messages - called from display_run in window.c */
	void x11_process_backend_messages(int32_t backend_port, int32_t app_port)
	{
		// Get the X11 backend instance from the factory
		BPrivate::CosmoeBackendFactory* factory = BPrivate::CosmoeBackendFactory::Instance();
		if (!factory) return;
		
		BPrivate::CosmoeBackend* backend = factory->GetBackend();
		if (!backend) return;
		
		// Call the shared message processor
		backend->ProcessBackendMessages(backend_port, app_port);
	}
	
	/* Factory function called by CosmoeBackendFactory for dynamic loading */
	BPrivate::CosmoeBackend* CreateCosmoeBackend()
	{
		return new BPrivate::X11Backend();
	}
}
