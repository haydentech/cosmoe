#include "IconTabView.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>

#include <ControlLook.h>
#include <Message.h>
#include <Window.h>

#include "IconTab.h"


BIconTabView::BIconTabView(const char* name, button_width width, uint32 flags)
	:
	BTabView(name, width, flags),
	fTrackingTab(NULL)
{
}


BIconTabView::BIconTabView(BRect frame, const char* name, button_width width,
	uint32 resizeMask, uint32 flags)
	:
	BTabView(frame, name, width, resizeMask, flags),
	fTrackingTab(NULL)
{
}


BRect
BIconTabView::TabFrame(int32 index) const
{
	if (index >= CountTabs() || index < 0)
		return BRect();

	const float padding = ceilf(be_control_look->DefaultLabelSpacing() * 3.3f);
	const float height = TabHeight();
	const float offset = BControlLook::ComposeSpacing(B_USE_WINDOW_SPACING);
	const BRect bounds(Bounds());

	float width = padding * 5.0f;
	switch (TabWidth()) {
		case B_WIDTH_FROM_LABEL:
		{
			float x = 0.0f;
			for (int32 i = 0; i < index; i++)
				x += _TabContentWidth(i, padding);

			const float tabWidth = _TabContentWidth(index, padding);
			switch (TabSide()) {
				case kTopSide:
					return BRect(offset + x, 0.0f,
						offset + x + tabWidth, height);
				case kBottomSide:
					return BRect(offset + x, bounds.bottom - height,
						offset + x + tabWidth, bounds.bottom);
				case kLeftSide:
					return BRect(0.0f, offset + x, height,
						offset + x + tabWidth);
				case kRightSide:
					return BRect(bounds.right - height, offset + x,
						bounds.right, offset + x + tabWidth);
				default:
					return BRect();
			}
		}

		case B_WIDTH_FROM_WIDEST:
		{
			width = 0.0f;
			for (int32 i = 0; i < CountTabs(); i++)
				width = std::max(width, _TabContentWidth(i, padding));
			break;
		}

		case B_WIDTH_AS_USUAL:
		default:
		{
			// Match stock BTabView behavior: fixed-width tabs in AS_USUAL mode.
			// Ensure width can at least fit the icon portion if present.
			const float iconWidth = IconTab::kDrawnIconBoundsWidth;
			const float iconSpacing = be_control_look->DefaultLabelSpacing()
				+ 1.0f;
			bool hasCloseButton = false;
			for (int32 i = 0; i < CountTabs(); i++) {
				IconTab* iconTab = dynamic_cast<IconTab*>(TabAt(i));
				if (iconTab == NULL)
					continue;

				hasCloseButton |= iconTab->IsCloseable();
				if (iconTab->Icon() != NULL) {
					const float iconOnlyWidth = iconWidth + iconSpacing + padding;
					width = std::max(width, iconOnlyWidth);
				}
			}
			if (hasCloseButton)
				width += IconTab::kCloseButtonWidth;
			break;
		}
	}

	switch (TabSide()) {
		case kTopSide:
			return BRect(offset + index * width, 0.0f,
				offset + index * width + width, height);
		case kBottomSide:
			return BRect(offset + index * width, bounds.bottom - height,
				offset + index * width + width, bounds.bottom);
		case kLeftSide:
			return BRect(0.0f, offset + index * width, height,
				offset + index * width + width);
		case kRightSide:
			return BRect(bounds.right - height, offset + index * width,
				bounds.right, offset + index * width + width);
		default:
			return BRect();
	}
}


void
BIconTabView::AddTab(BView* target, BTab* tab)
{
	BTabView::AddTab(target, tab);
	IconTab* iconTab = dynamic_cast<IconTab*>(tab);
	if (iconTab != NULL)
		iconTab->fOwner = this;
}


BTab*
BIconTabView::RemoveTab(int32 index)
{
	IconTab* iconTab = dynamic_cast<IconTab*>(TabAt(index));
	if (iconTab != NULL) {
		if (fTrackingTab == iconTab) {
			_SetClosePressed(false);
			fTrackingTab = NULL;
		}
		iconTab->fOwner = NULL;
	}
	BTab* removedTab = BTabView::RemoveTab(index);
	if (removedTab != NULL) {
		InvalidateLayout();
		Invalidate();
	}
	return removedTab;
}


void
BIconTabView::MouseDown(BPoint where)
{
	if (Window() == NULL)
		return;

	int32 buttons = B_PRIMARY_MOUSE_BUTTON;
	BMessage* current = Window()->CurrentMessage();
	if (current != NULL)
		current->FindInt32("buttons", &buttons);
	if ((buttons & B_PRIMARY_MOUSE_BUTTON) != 0) {
		for (int32 i = 0; i < CountTabs(); i++) {
			IconTab* tab = dynamic_cast<IconTab*>(TabAt(i));
			if (tab == NULL || !tab->IsEnabled() || !tab->IsCloseable()
				|| !tab->_CloseButtonFrame(TabFrame(i), TabSide())
					.Contains(where))
				continue;

			status_t status = SetMouseEventMask(B_POINTER_EVENTS,
				B_LOCK_WINDOW_FOCUS);
			if (status != B_OK) {
				fprintf(stderr, "Unable to track tab close button: %s\n",
					strerror(status));
				return;
			}
			fTrackingTab = tab;
			_SetClosePressed(true);
			return;
		}
	}
	BTabView::MouseDown(where);
}


void
BIconTabView::MouseMoved(BPoint where, uint32 transit,
	const BMessage* dragMessage)
{
	if (fTrackingTab != NULL) {
		int32 index = IndexOf(fTrackingTab);
		_SetClosePressed(index >= 0 && fTrackingTab->IsEnabled()
			&& fTrackingTab->IsCloseable()
			&& fTrackingTab->_CloseButtonFrame(TabFrame(index), TabSide())
				.Contains(where));
		return;
	}
	BTabView::MouseMoved(where, transit, dragMessage);
}


void
BIconTabView::MouseUp(BPoint where)
{
	if (fTrackingTab == NULL) {
		BTabView::MouseUp(where);
		return;
	}

	IconTab* tab = fTrackingTab;
	int32 index = IndexOf(tab);
	bool close = index >= 0 && tab->IsEnabled() && tab->IsCloseable()
		&& tab->_CloseButtonFrame(TabFrame(index), TabSide()).Contains(where);
	_SetClosePressed(false);
	fTrackingTab = NULL;
	if (close && Window() != NULL) {
		BMessage message(B_REQUEST_CLOSE_TAB);
		status_t status = message.AddPointer("tab", tab);
		if (status == B_OK)
			status = message.AddPointer("tab_view", this);
		if (status == B_OK)
			status = message.AddInt32("index", index);
		if (status == B_OK)
			status = Window()->PostMessage(&message);
		if (status != B_OK)
			fprintf(stderr, "Unable to request tab close: %s\n", strerror(status));
	}
}


void
BIconTabView::_SetClosePressed(bool pressed)
{
	if (fTrackingTab->fClosePressed == pressed)
		return;

	fTrackingTab->fClosePressed = pressed;
	int32 index = IndexOf(fTrackingTab);
	if (index >= 0)
		Invalidate(TabFrame(index));
}


float
BIconTabView::_TabContentWidth(int32 index, float padding) const
{
	BTab* tab = TabAt(index);
	if (tab == NULL)
		return padding;

	const char* label = tab->Label();
	float width = StringWidth(label != NULL ? label : "") + padding;

	IconTab* iconTab = dynamic_cast<IconTab*>(tab);
	if (iconTab != NULL && iconTab->Icon() != NULL) {
		// Match BeControlLook::DrawLabel(icon) horizontal contribution.
		width += IconTab::kDrawnIconBoundsWidth
			+ be_control_look->DefaultLabelSpacing() + 1.0f;
	}
	if (iconTab != NULL && iconTab->IsCloseable())
		width += IconTab::kCloseButtonWidth;

	return width;
}
