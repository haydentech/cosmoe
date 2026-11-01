/*
 * Copyright 2025, Bill Hayden
 * Distributed under the terms of the MIT License.
 *
 * Graphics backend abstraction interface for supporting multiple
 * windowing systems (Wayland, X11, etc.)
 */

#ifndef _COSMOE_BACKEND_H_
#define _COSMOE_BACKEND_H_

#include <stdint.h>
#include <cairo.h>
#include <stddef.h> /* for size_t */
#include <SupportDefs.h>  // for status_t
#include "rectangle.h"
#include "CosmoeTextInput.h"

// Forward declarations
class BRect;
struct cosmoe_backend_app_info;
struct cosmoe_backend_window_info;
struct cosmoe_native_menu_item;

namespace BPrivate {
	class CosmoeBackend;
	class CosmoeBackendFactory;
}

namespace BPrivate {

// Opaque handle types - each backend will cast these to their own types
typedef void* backend_display_t;
typedef void* backend_window_t;
typedef void* backend_windowframe_t;
typedef void* backend_widget_t;

// Backend types
enum backend_type {
	BACKEND_AUTO = 0,     // Auto-detect based on environment
	BACKEND_WAYLAND,
	BACKEND_X11,
	BACKEND_COCOA,        // macOS Cocoa backend
	BACKEND_WINDOWS       // Windows backend
};

// Callback function types (unified across backends)
typedef void (*key_handler_t)(backend_window_t window, void* input,
			     uint32_t time, uint32_t key, uint32_t unicode,
			     uint32_t state, void *data);

typedef void (*close_handler_t)(void *data);

typedef void (*screen_handler_t)(void *data);

typedef void (*redraw_handler_t)(backend_widget_t widget, void *data);

typedef void (*resize_handler_t)(backend_widget_t widget, int32_t width,
				int32_t height, void *data);

// Windowframe-specific resize handler (frames are distinct from widgets)
typedef void (*windowframe_resize_handler_t)(backend_windowframe_t frame, int32_t width,
                                             int32_t height, void *data);
typedef void (*move_handler_t)(backend_window_t window, int32_t x, int32_t y, void* user_data);
typedef void (*move_start_handler_t)(backend_window_t window, void* user_data);
typedef void (*focus_handler_t)(backend_window_t window, bool focused, void* user_data);
// files dropped on a window from another application: their paths, where
// they were dropped in `widget`'s surface coordinates
typedef void (*file_drop_handler_t)(backend_widget_t widget, float x, float y,
				const char* const* paths, int32_t count, void* user_data);

typedef void (*button_handler_t)(backend_widget_t widget, void* input,
				uint32_t time, uint32_t button,
				uint32_t state, void *data);

typedef int (*motion_handler_t)(backend_widget_t widget, void* input,
				uint32_t time, float x, float y,
				void *data);

typedef void (*axis_handler_t)(backend_widget_t widget, void* input,
			      uint32_t time, uint32_t axis,
			      double value, void *data);

typedef void (*idle_handler_t)(backend_widget_t widget, void* input,
			      uint32_t time, int32_t x, int32_t y,
			      void *data);

typedef void (*data_handler_t)(backend_window_t window, void* input,
			      float x, float y, const char** types, void* data);

typedef void (*drop_handler_t)(backend_window_t window, void* input,
			      int32_t x, int32_t y, void* data);

typedef void (*drag_end_handler_t)(backend_window_t window, void* data);

enum backend_app_watch_event {
	BACKEND_APP_WATCH_LAUNCHED = 1,
	BACKEND_APP_WATCH_QUIT = 2,
};

typedef void (*app_watcher_t)(backend_display_t display, int32_t event,
	int32_t team_id, void* user_data);

// Clipboard notification: called when the clipboard content changed
typedef void (*clipboard_change_handler_t)(void* user_data);

// Menu callback typed in terms of user_data and input pointer; index is selected
typedef void (*window_menu_func_t)(void* user_data, void* input, int index);


/**
 * CosmoeBackend - Abstract interface for windowing system backends
 * 
 * This class defines the interface that all backend implementations
 * (Wayland, X11, etc.) must implement. Each backend is loaded as a
 * shared library plugin at runtime.
 */
class CosmoeBackend {
public:
	virtual ~CosmoeBackend() {}

	// Display management
	virtual backend_display_t DisplayCreate(int* argc, char** argv) = 0;
	virtual void DisplayDestroy(backend_display_t display) = 0;
	virtual void DisplayRun(backend_display_t display) = 0;
	virtual void DisplayExit(backend_display_t display) = 0;
	virtual void DisplayTriggerRedraw(backend_display_t display,
					 backend_window_t window,
										 backend_widget_t widget,
										 const struct rectangle* damage) = 0;
	// Get main screen/surface size for the display
	virtual void DisplayGetScreenDimensions(backend_display_t display, struct rectangle* allocation) = 0;
	virtual void* DisplayGetUserData(backend_display_t display) = 0;
	virtual void DisplaySetUserData(backend_display_t display, void* data) = 0;
	virtual void DisplaySetPort(backend_display_t display, int32_t sender_port_id, int32_t receiver_port_id) = 0;

	// Cursor management
	virtual int32_t DisplayConvertCursor(int32_t beCursorID) = 0;
	virtual int32_t DisplayCreateCustomCursor(const uint8_t* bits,
		size_t bitsLength, int32_t width, int32_t height,
		int32_t bytesPerRow, int32_t colorSpace,
		int32_t hotX, int32_t hotY)
	{
		(void)bits;
		(void)bitsLength;
		(void)width;
		(void)height;
		(void)bytesPerRow;
		(void)colorSpace;
		(void)hotX;
		(void)hotY;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayDeleteCustomCursor(int32_t backendCursorID)
	{
		(void)backendCursorID;
		return B_UNSUPPORTED;
	}

	// Clipboard management
	virtual int DisplaySetClipboardText(backend_display_t display, const char* text, size_t length) = 0;
	virtual char* DisplayGetClipboardText(backend_display_t display, size_t* out_length) = 0;

	// Clipboard change notification. Backends that can observe changes made by
	// other applications call handler for each one; backends that cannot return
	// B_UNSUPPORTED.
	virtual status_t DisplaySetClipboardListener(backend_display_t display,
		clipboard_change_handler_t handler, void* userData)
	{
		(void)display;
		(void)handler;
		(void)userData;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayClearClipboardListener(backend_display_t display)
	{
		(void)display;
		return B_UNSUPPORTED;
	}
	virtual int32_t DisplayGetAppList(backend_display_t display, int32_t* teamIDs,
		int32_t maxCount) = 0;
	virtual status_t DisplaySetAppWatcher(backend_display_t display,
		app_watcher_t watcher, void* userData)
	{
		(void)display;
		(void)watcher;
		(void)userData;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayClearAppWatcher(backend_display_t display)
	{
		(void)display;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayGetAppInfo(backend_display_t display, int32_t teamID,
		::cosmoe_backend_app_info* info)
	{
		(void)display;
		(void)teamID;
		(void)info;
		return B_UNSUPPORTED;
	}

	virtual int32_t DisplayGetWindowList(backend_display_t display,
		int32_t* windowIDs, int32_t maxCount)
	{
		(void)display;
		(void)windowIDs;
		(void)maxCount;
		return 0;
	}

	virtual status_t DisplayGetWindowInfo(backend_display_t display,
		int32_t windowID, ::cosmoe_backend_window_info* info)
	{
		(void)display;
		(void)windowID;
		(void)info;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayActivateWindow(backend_display_t display,
		int32_t windowID)
	{
		(void)display;
		(void)windowID;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayMinimizeWindow(backend_display_t display,
		int32_t windowID, bool minimize)
	{
		(void)display;
		(void)windowID;
		(void)minimize;
		return B_UNSUPPORTED;
	}

	virtual status_t DisplayCloseWindow(backend_display_t display,
		int32_t windowID)
	{
		(void)display;
		(void)windowID;
		return B_UNSUPPORTED;
	}

	// Rect tracking's dashed outline (BView::BeginRectTracking()) over
	// every window, as app_server draws it, even out of `window`: x, y,
	// width and height in the window's content coordinates. False if the
	// backend can't; the window then draws the outline inside itself.
	virtual bool WindowShowTrackingOutline(backend_window_t window,
		int32_t x, int32_t y, int32_t width, int32_t height)
	{
		(void)window; (void)x; (void)y; (void)width; (void)height;
		return false;
	}
	virtual void WindowHideTrackingOutline(backend_window_t window)
	{
		(void)window;
	}

	// Copy part of the screen into B_RGB32 pixels (BScreen::ReadBitmap()).
	// Wayland doesn't let a client read the screen, so most backends can't.
	virtual status_t DisplayReadScreen(backend_display_t display, int32_t x,
		int32_t y, int32_t width, int32_t height, void* bits,
		int32_t bytesPerRow)
	{
		(void)display;
		(void)x;
		(void)y;
		(void)width;
		(void)height;
		(void)bits;
		(void)bytesPerRow;
		return B_UNSUPPORTED;
	}

	// Window management
	virtual backend_window_t WindowLookupByToken(backend_display_t display, int32_t token) = 0;
	virtual backend_window_t WindowCreate(backend_display_t display,
		int32_t token, uint32_t look, uint32_t feel, uint32_t flags, bool offscreen,
		void* data) = 0;
	virtual backend_window_t WindowPopupCreate(backend_display_t display, int32_t token, int32_t parent_token, int32_t x, int32_t y, int32_t width, int32_t height, void* data) = 0;
	virtual void WindowGetPosition(backend_window_t window, int32_t* x, int32_t* y) = 0;
	// Set window position in absolute screen coordinates (may be a no-op on some backends)
	virtual void WindowSetPosition(backend_window_t window, int32_t x, int32_t y) = 0;
    // Get decorator sizes: border width (left side) and tab/title bar height
    virtual void WindowGetDecoratorSize(backend_window_t window, int32_t* borderWidth, int32_t* tabHeight) = 0;
	virtual void WindowDestroy(backend_window_t window) = 0;
	virtual void WindowShow(backend_window_t window) = 0;
	virtual void WindowHide(backend_window_t window) = 0;
	virtual void WindowSetAppId(backend_window_t window, const char* appId) = 0;
	virtual void WindowSetParent(backend_window_t window, backend_window_t parent_window) = 0;
	virtual void WindowScheduleResize(backend_window_t window, int width, int height) = 0;
	virtual void WindowSetMinMaxAllocation(backend_window_t window,
					      int min_width, int min_height,
					      int max_width, int max_height) = 0;
	virtual void WindowVerifySize(backend_window_t window,
					      struct rectangle& frame) = 0;
	
	// PortLink message handling virtual methods
	virtual void WindowSetTitle(backend_window_t window, const char* title) = 0;
	virtual void WindowSetLook(backend_window_t window, uint32_t look)
	{
		(void)window;
		(void)look;
	}

	virtual void WindowSetFeel(backend_window_t window, uint32_t feel)
	{
		(void)window;
		(void)feel;
	}

	virtual void WindowSetFlags(backend_window_t window, uint32_t flags)
	{
		(void)window;
		(void)flags;
	}

	virtual void WindowResize(backend_window_t window, float width, float height,
					  float* outWidth, float* outHeight) = 0;
	virtual void WindowMinimize(backend_window_t window, bool minimize) = 0;
	virtual void WindowActivate(backend_window_t window, bool active) = 0;
	virtual bool WindowIsFront(backend_window_t window) = 0;
	virtual void WindowSetSizeLimits(backend_window_t window,
	                                  float minWidth, float maxWidth,
	                                  float minHeight, float maxHeight,
	                                  BRect* outFrame,
	                                  float* outMinWidth, float* outMaxWidth,
	                                  float* outMinHeight, float* outMaxHeight) = 0;

	
	virtual void WindowSetKeyHandler(backend_window_t window,
					 key_handler_t handler) = 0;

	// Text input (IME) support
	virtual bool SupportsTextInput() const { return false; }

	virtual status_t TextInputEnable(backend_window_t window, bool enabled)
	{
		(void)window;
		(void)enabled;
		return B_UNSUPPORTED;
	}

	virtual status_t TextInputSetCaretRect(backend_window_t window,
		int32_t x, int32_t y, int32_t width, int32_t height)
	{
		(void)window;
		(void)x;
		(void)y;
		(void)width;
		(void)height;
		return B_UNSUPPORTED;
	}

	virtual status_t TextInputCancel(backend_window_t window)
	{
		(void)window;
		return B_UNSUPPORTED;
	}

	virtual void WindowSetTextInputHandler(backend_window_t window,
		cosmoe_text_input_handler_t handler)
	{
		(void)window;
		(void)handler;
	}
	virtual void WindowSetCloseHandler(backend_window_t window,
					   close_handler_t handler) = 0;
	virtual void WindowSetScreenHandler(backend_window_t window,
				   screen_handler_t handler) = 0;
	virtual backend_display_t WindowGetDisplay(backend_window_t window) = 0;
	virtual void* WindowGetUserData(backend_window_t window) = 0;
	virtual cairo_surface_t* WindowGetSurface(backend_window_t window) = 0;
	virtual void WindowGetTopviewOffset(backend_window_t window,
					    int32_t* offset_h, int32_t* offset_v) = 0;

	// Window frame management
	virtual void WindowframeSetResizeHandler(backend_window_t window,
						 windowframe_resize_handler_t handler) = 0;

	// Movement callback
	virtual void WindowSetMoveHandler(backend_window_t window, move_handler_t handler, void* user_data) = 0;
	virtual void WindowSetMoveStartHandler(backend_window_t window,
		move_start_handler_t handler, void* user_data)
	{
		(void)window;
		(void)handler;
		(void)user_data;
	}
	
	// Focus callback
	virtual void WindowSetFocusHandler(backend_window_t window, focus_handler_t handler, void* user_data) = 0;

	// Starts a compositor-managed drag from this window. pixels is optional
	// premultiplied ARGB32 data used as the drag icon.
	virtual void WindowStartDrag(backend_window_t window, const void* pixels,
		int32_t width, int32_t height, int32_t hotspotX, int32_t hotspotY)
	{
		(void)window;
		(void)pixels;
		(void)width;
		(void)height;
		(void)hotspotX;
		(void)hotspotY;
	}

	virtual void WindowSetDragEndHandler(backend_window_t window,
		drag_end_handler_t handler)
	{
		(void)window;
		(void)handler;
	}

	virtual void WindowSetDataHandler(backend_window_t window,
		data_handler_t handler)
	{
		(void)window;
		(void)handler;
	}

	virtual void WindowSetDropHandler(backend_window_t window,
		drop_handler_t handler)
	{
		(void)window;
		(void)handler;
	}

	// Widget management
	virtual backend_widget_t WindowAddWidget(backend_window_t window, void* data) = 0;
	virtual void WidgetDestroy(backend_widget_t widget) = 0;
	virtual void WidgetSetRedrawHandler(backend_widget_t widget,
					   redraw_handler_t handler) = 0;
	virtual void WidgetSetResizeHandler(backend_widget_t widget,
					   resize_handler_t handler) = 0;
	virtual void WidgetSetButtonHandler(backend_widget_t widget,
					   button_handler_t handler) = 0;
	virtual void WidgetSetMotionHandler(backend_widget_t widget,
					   motion_handler_t handler) = 0;
	virtual void WidgetSetAxisHandler(backend_widget_t widget,
				 axis_handler_t handler) = 0;
	virtual void WidgetSetIdleHandler(backend_widget_t widget,
				 idle_handler_t handler) = 0;
	virtual backend_window_t WidgetGetWindow(backend_widget_t widget) = 0;
	virtual void WidgetGetAllocation(backend_widget_t widget, struct rectangle* allocation) = 0;
	virtual void WidgetSetUserData(backend_widget_t widget, void *user_data) = 0;
	virtual void WidgetSetAllocation(backend_widget_t widget,
					int32_t x, int32_t y,
					int32_t width, int32_t height) = 0;
	virtual void WidgetScheduleResize(backend_widget_t widget,
					 int32_t width, int32_t height) = 0;
	virtual void WidgetScheduleRedraw(backend_widget_t widget) = 0;

	// Input management
	virtual void InputGetPosition(void* input, int32_t* x, int32_t* y) = 0;

	virtual cairo_t* WidgetCairoCreate(backend_widget_t widget) = 0;

	// Display scaling support
	virtual void WindowSetBufferScale(backend_window_t window, int32_t scale) = 0;
	virtual void WidgetSetBufferScale(backend_widget_t widget, int32_t scale) = 0;
	// Get the display scale percent for this window (100, 200, 300, etc.)
	virtual int32_t WindowGetDisplayScale(backend_window_t window) = 0;

	virtual status_t WindowSetNativeMenuBar(backend_window_t window,
		const ::cosmoe_native_menu_item* items, int32_t count,
		window_menu_func_t func, void* userData)
	{
		(void)window;
		(void)items;
		(void)count;
		(void)func;
		(void)userData;
		return B_UNSUPPORTED;
	}

	virtual status_t WindowClearNativeMenuBar(backend_window_t window)
	{
		(void)window;
		return B_UNSUPPORTED;
	}

	virtual status_t GetCurrentKeymap(char** keymapText, size_t* keymapLength)
	{
		if (keymapText != NULL)
			*keymapText = NULL;
		if (keymapLength != NULL)
			*keymapLength = 0;
		return B_UNSUPPORTED;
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
		return B_UNSUPPORTED;
	}

	virtual status_t SetKeymap(const char* layout, const char* variant,
		const char* options, const char* model)
	{
		(void)layout;
		(void)variant;
		(void)options;
		(void)model;
		return B_UNSUPPORTED;
	}

	// Backend identification
	virtual backend_type GetType() const = 0;
	virtual const char* GetName() const = 0;
	
	// Shared message processing (non-virtual helper defined in libbe)
	void ProcessBackendMessages(int32_t backend_port, int32_t app_port);
};


/**
 * CosmoeBackendFactory - Creates and manages backend instances
 * 
 * This factory class handles:
 * - Auto-detection of available windowing systems
 * - Loading backend plugins (shared libraries)
 * - Singleton backend instance management
 */
class CosmoeBackendFactory {
public:
	// Get the singleton instance
	static CosmoeBackendFactory* Instance();

	// Create/get backend (auto-detect or explicit type)
	CosmoeBackend* GetBackend(backend_type type = BACKEND_AUTO);

	// Explicitly set which backend to use
	void SetPreferredBackend(backend_type type);

	// Check if a specific backend is available
	bool IsBackendAvailable(backend_type type);

	// Release the current backend
	void ReleaseBackend();

private:
	CosmoeBackendFactory();
	~CosmoeBackendFactory();

	// Auto-detect best available backend
	backend_type DetectBackend();

	// Load backend from shared library
	CosmoeBackend* LoadBackend(backend_type type);

	static CosmoeBackendFactory* sInstance;
	CosmoeBackend* fCurrentBackend;
	backend_type fPreferredType;
	void* fBackendLibHandle;  // Library handle (dlopen/LoadLibrary)
};

} // namespace BPrivate

#endif // _WINDOW_BACKEND_H_
