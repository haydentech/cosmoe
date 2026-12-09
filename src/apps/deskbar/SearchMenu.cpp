/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */


#include "SearchMenu.h"

#include <math.h>
#include <strings.h>

#include <algorithm>
#include <new>

#include <Application.h>
#include <Bitmap.h>
#include <Catalog.h>
#include <ControlLook.h>
#include <Directory.h>
#include <Locale.h>
#include <Menu.h>
#include <MenuPrivate.h>
#include <Node.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Window.h>

#include "BitmapMenuItem.h"
#include "DeskbarUtils.h"
#if defined(__linux__)
#	include "LinuxAppsMenu.h"
#endif


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "SearchMenu"


namespace {

// How deep the Deskbar menu's subfolders are searched for applications.
const int32 kMaximumDepth = 4;

// The Deskbar folders that make up the applications the search may find.
const char* const kMenuFolders[] = { "Applications", "Demos", "Preferences" };


entry_ref
resolve_link(const entry_ref& ref)
{
	BEntry entry(&ref);
	if (entry.InitCheck() != B_OK || !entry.IsSymLink())
		return ref;

	// An application in the Deskbar menu is usually a link to its folder:
	// the icon lives on the target, not on the link.
	BEntry target(&ref, true);
	entry_ref resolved;
	if (target.InitCheck() == B_OK && target.GetRef(&resolved) == B_OK)
		return resolved;

	return ref;
}


// The size of the icons the menu shows: the 16 x 16 mini icon, which is what
// the Deskbar's own Applications, Demos and Preferences menus use.
int32
menu_icon_size()
{
	// BNodeInfo::GetIcon() only fills a bitmap of exactly the mini icon's
	// size, so this is the icon's pixel size, not the item's frame width.
	return (int32)B_MINI_ICON;
}


BBitmap*
load_icon(const entry_ref& ref)
{
	int32 pixels = menu_icon_size();

	BBitmap* icon = new(std::nothrow) BBitmap(
		BRect(0, 0, pixels - 1, pixels - 1), B_RGBA32);
	if (icon == NULL || icon->InitCheck() != B_OK) {
		delete icon;
		return NULL;
	}

	entry_ref target = resolve_link(ref);
	BNode node(&target);
	BNodeInfo info(&node);
	if (info.InitCheck() != B_OK
		|| info.GetIcon(icon, B_MINI_ICON) != B_OK) {
		delete icon;
		return NULL;
	}

	return icon;
}


void
collect_directory(const char* path, std::vector<TSearchApp>& apps, int depth = 0)
{
	BDirectory directory(path);
	if (directory.InitCheck() != B_OK)
		return;

	directory.Rewind();
	BEntry entry;
	while (directory.GetNextEntry(&entry, false) == B_OK) {
		char name[B_FILE_NAME_LENGTH];
		if (entry.GetName(name) != B_OK || name[0] == '.')
			continue;

		// A folder in the menu is a submenu, but a link to a folder is an
		// application: the Deskbar menu links to the applications' folders.
		if (!entry.IsSymLink() && entry.IsDirectory()) {
			if (depth < kMaximumDepth) {
				BPath subPath(path);
				if (subPath.Append(name) == B_OK)
					collect_directory(subPath.Path(), apps, depth + 1);
			}
			continue;
		}

		entry_ref ref;
		if (entry.GetRef(&ref) != B_OK)
			continue;

		TSearchApp app;
		app.name = name;
		app.ref = ref;
		app.icon = load_icon(ref);
		apps.push_back(app);
	}
}


void
collect_folder(const BPath& menuDirectory, const char* folder,
	std::vector<TSearchApp>& apps)
{
	BPath path(menuDirectory);
	if (path.Append(folder) != B_OK)
		return;

	collect_directory(path.Path(), apps);
}


class SearchAppItem : public TBitmapMenuItem {
public:
								SearchAppItem(TSearchMenu* menu,
									const char* label, BMessage* message,
									BBitmap* icon)
									:
									TBitmapMenuItem(label, message, icon),
									fMenu(menu)
								{
								}

protected:
	virtual	void				Highlight(bool highlighted)
								{
									TBitmapMenuItem::Highlight(highlighted);
									fMenu->ItemHighlighted(this, highlighted);
								}

private:
			TSearchMenu*		fMenu;
};


BMenuItem*
first_enabled_item(BMenu* menu)
{
	for (int32 i = 0; i < menu->CountItems(); i++) {
		BMenuItem* item = menu->ItemAt(i);
		if (item != NULL && item->IsEnabled())
			return item;
	}

	return NULL;
}

}	// namespace


float
DefaultSearchItemWidth()
{
	return std::max(22.0f, ceilf(be_bold_font->Size() * 1.5f));
}


BBitmap*
CreateSearchIcon(float size)
{
	if (size < 8.0f)
		return NULL;

	BRect bounds(0, 0, size - 1, size - 1);
	// An offscreen bitmap only accepts a drawing view when it is created
	// with B_BITMAP_ACCEPTS_VIEWS.
	BBitmap* bitmap = new(std::nothrow) BBitmap(bounds,
		B_BITMAP_ACCEPTS_VIEWS, B_RGBA32);
	if (bitmap == NULL || bitmap->InitCheck() != B_OK) {
		delete bitmap;
		return NULL;
	}

	if (!bitmap->Lock()) {
		delete bitmap;
		return NULL;
	}

	BView* view = new BView(bounds, "search icon", B_FOLLOW_NONE, 0);
	bitmap->AddChild(view);

	view->SetDrawingMode(B_OP_ALPHA);
	view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
	view->SetHighColor(0, 0, 0, 0);
	view->FillRect(bounds);

	view->SetHighColor(ui_color(B_MENU_ITEM_TEXT_COLOR));
	view->SetPenSize(std::max(1.5f, size / 9.0f));

	// lens
	BRect lens(size * 0.10f, size * 0.10f, size * 0.64f, size * 0.64f);
	view->StrokeEllipse(lens);

	// handle
	view->StrokeLine(BPoint(size * 0.58f, size * 0.58f),
		BPoint(size - 1.5f, size - 1.5f));

	view->Sync();
	bitmap->Unlock();

	return bitmap;
}


bool
SearchMenuKeyChangesQuery(const char* bytes, int32 numBytes)
{
	if (bytes == NULL || numBytes <= 0)
		return false;

	uint8 key = (uint8)bytes[0];
	return key == B_BACKSPACE || (key >= 0x20 && key != 0x7f);
}


//	#pragma mark - TSearchFieldItem


TSearchFieldItem::TSearchFieldItem()
	:
	BMenuItem("", NULL),
	fQuery()
{
	// The field is not a menu entry: the menu's keyboard navigation must skip
	// it, and it draws itself even though it is disabled.
	SetEnabled(false);
}


void
TSearchFieldItem::SetQuery(const BString& query)
{
	if (fQuery == query)
		return;

	fQuery = query;
	if (Menu() != NULL)
		Menu()->Invalidate(Frame());
}


const BString&
TSearchFieldItem::Query() const
{
	return fQuery;
}


void
TSearchFieldItem::GetContentSize(float* _width, float* _height)
{
	BFont font;
	if (Menu() != NULL)
		Menu()->GetFont(&font);
	else
		font = *be_plain_font;

	font_height fontHeight;
	font.GetHeight(&fontHeight);

	if (_width != NULL)
		*_width = 260.0f;
	if (_height != NULL) {
		*_height = ceilf(fontHeight.ascent + fontHeight.descent
			+ fontHeight.leading) + 12.0f;
	}
}


void
TSearchFieldItem::Draw()
{
	BMenu* menu = Menu();
	if (menu == NULL)
		return;

	BRect frame(Frame());
	rgb_color base = ui_color(B_MENU_BACKGROUND_COLOR);

	menu->PushState();

	be_control_look->DrawMenuItemBackground(menu, frame, frame, base);

	// the box the text is typed into
	BRect field(frame);
	field.InsetBy(5.0f, 3.0f);

	menu->SetLowColor(base);
	menu->SetHighColor(base);
	menu->FillRect(field);
	// The field has the menu's keyboard input as soon as the menu opens.
	be_control_look->DrawTextControlBorder(menu, field, field, base,
		BControlLook::B_FOCUSED);

	BFont font;
	menu->GetFont(&font);
	font_height fontHeight;
	font.GetHeight(&fontHeight);

	BString text(fQuery);
	bool isPlaceholder = text.IsEmpty();
	if (isPlaceholder)
		text = B_TRANSLATE("Type to search" B_UTF8_ELLIPSIS);

	float textLeft = field.left + 5.0f;
	float maxWidth = field.Width() - 10.0f;
	while (text.Length() > 0 && font.StringWidth(text.String()) > maxWidth)
		text.Truncate(text.Length() - 1);

	menu->MovePenTo(BPoint(textLeft, field.top + 2.0f + fontHeight.ascent));
	if (isPlaceholder)
		menu->SetHighUIColor(B_MENU_ITEM_TEXT_COLOR, 0.6f);
	else
		menu->SetHighUIColor(B_MENU_ITEM_TEXT_COLOR);
	menu->DrawString(text.String());

	if (!isPlaceholder) {
		float caretX = textLeft + font.StringWidth(text.String()) + 1.0f;
		if (caretX < field.right - 2.0f) {
			menu->SetHighUIColor(B_MENU_ITEM_TEXT_COLOR);
			menu->StrokeLine(BPoint(caretX, field.top + 3.0f),
				BPoint(caretX, field.bottom - 3.0f));
		}
	}

	menu->PopState();
}


//	#pragma mark - TSearchMenuItem


TSearchMenuItem::TSearchMenuItem(const BBitmap* icon, BMenu* searchMenu)
	:
	BMenuItem(searchMenu, NULL),
	fWidth(DefaultSearchItemWidth()),
	fHeight(icon != NULL ? icon->Bounds().Height() + 2.0f : 0.0f),
	fIcon(icon)
{
}


TSearchMenuItem::~TSearchMenuItem()
{
	delete fIcon;
}


void
TSearchMenuItem::SetContentSize(float width, float height)
{
	fWidth = width;
	fHeight = height;
}


void
TSearchMenuItem::GetContentSize(float* width, float* height)
{
	*width = fWidth;
	*height = fHeight;
}


void
TSearchMenuItem::Draw()
{
	BMenu* menu = Menu();
	if (menu == NULL || fIcon == NULL)
		return;

	BRect frame(Frame());
	rgb_color base = ui_color(B_MENU_BACKGROUND_COLOR);

	menu->PushState();

	BRect windowBounds = menu->Window()->Bounds();
	if (frame.right > windowBounds.right)
		frame.right = windowBounds.right;

	if (IsSelected()) {
		be_control_look->DrawMenuItemBackground(menu, frame, frame, base,
			BControlLook::B_ACTIVATED);
	} else
		be_control_look->DrawButtonBackground(menu, frame, frame, base);

	menu->SetDrawingMode(B_OP_ALPHA);
	menu->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);

	BRect iconRect(fIcon->Bounds().OffsetToCopy(frame.LeftTop()));
	iconRect.OffsetBy(rintf((frame.Width() - iconRect.Width()) / 2) - 1.0f,
		rintf((frame.Height() - iconRect.Height()) / 2));

	menu->DrawBitmap(fIcon, iconRect);

	menu->PopState();
}


//	#pragma mark - TSearchMenu


TSearchMenu* TSearchMenu::sCurrent = NULL;


TSearchMenu::TSearchMenu()
	:
	BMenu(B_TRANSLATE("Search applications")),
	fFieldItem(NULL),
	fSelectedItem(NULL),
	fQuery()
{
	// Typing belongs to the search field, not to the items' trigger letters.
	SetTriggersEnabled(false);
}


TSearchMenu::~TSearchMenu()
{
	for (size_t i = 0; i < fApps.size(); i++)
		delete fApps[i].icon;
}


TSearchMenu*
TSearchMenu::Current()
{
	return sCurrent;
}


BWindow*
TSearchMenu::BarWindow() const
{
	// The search menu is the submenu of the magnifying glass item, which the
	// Deskbar's window holds.
	BMenu* super = Supermenu();
	return super != NULL ? super->Window() : NULL;
}


void
TSearchMenu::AttachedToWindow()
{
	BMenu::AttachedToWindow();

	// Every time the menu opens it starts from the full list again.
	_Reset();

	// The items were added before the menu window was shown, so lay the menu
	// out (and size its window) now.
	InvalidateLayout();
	DoLayout();

	sCurrent = this;
}


void
TSearchMenu::DetachedFromWindow()
{
	if (sCurrent == this)
		sCurrent = NULL;

	BMenu::DetachedFromWindow();
}


void
TSearchMenu::MessageReceived(BMessage* message)
{
	if (message->what == kSearchMenuKeyDown) {
		const char* bytes = NULL;
		ssize_t length = 0;
		if (message->FindData("bytes", B_STRING_TYPE, (const void**)&bytes,
				&length) == B_OK && length > 1) {
			KeyDown(bytes, length - 1);
		}
		return;
	}

	BMenu::MessageReceived(message);
}


void
TSearchMenu::ItemHighlighted(BMenuItem* item, bool highlighted)
{
	if (highlighted)
		fSelectedItem = item;
	else if (fSelectedItem == item)
		fSelectedItem = NULL;
}


void
TSearchMenu::KeyDown(const char* bytes, int32 numBytes)
{
	if (bytes == NULL || numBytes <= 0) {
		BMenu::KeyDown(bytes, numBytes);
		return;
	}

	// Typing filters the list: it rebuilds the menu's items and resizes its
	// window. In the menu window's own thread, that resize waits for a
	// configure event that only that thread could read; have the Deskbar's
	// window do the work instead. The other keys only move the selection.
	BWindow* window = BarWindow();
	if (SearchMenuKeyChangesQuery(bytes, numBytes) && window != NULL) {
		BMessage message(kSearchMenuKeyDown);
		message.AddData("bytes", B_STRING_TYPE, bytes, numBytes + 1);
		window->PostMessage(&message);
		return;
	}

	HandleKey(bytes, numBytes);
}


void
TSearchMenu::HandleKey(const char* bytes, int32 numBytes)
{
	if (bytes == NULL || numBytes <= 0) {
		BMenu::KeyDown(bytes, numBytes);
		return;
	}

	uint8 key = (uint8)bytes[0];

	switch (key) {
		case B_BACKSPACE:
			if (fQuery.Length() > 0) {
				// remove a whole character, which may be more than one byte
				int32 start = fQuery.Length() - 1;
				while (start > 0
					&& ((uint8)fQuery.ByteAt(start) & 0xc0) == 0x80) {
					start--;
				}
				fQuery.Truncate(start);
				_Filter();
			}
			return;

		case B_ENTER:
			if (fSelectedItem == NULL) {
				// Nothing is highlighted yet: start the first match.
				BMenuItem* item = first_enabled_item(this);
				if (item != NULL) {
					BPrivate::MenuPrivate menu(this);
					menu.InvokeItem(item, true);
					menu.QuitTracking(false);
				}
				return;
			}
			break;

		case B_UP_ARROW:
		case B_DOWN_ARROW:
		case B_ESCAPE:
			break;

		default:
			if (key < 0x20 || key == 0x7f)
				break;

			fQuery.Append(bytes, numBytes);
			_Filter();
			return;
	}

	BMenu::KeyDown(bytes, numBytes);
}


void
TSearchMenu::_CollectApps()
{
	for (size_t i = 0; i < fApps.size(); i++)
		delete fApps[i].icon;
	fApps.clear();

	BPath menuDirectory;
	if (GetDeskbarMenuDirectory(menuDirectory) == B_OK) {
		for (const char* folder : kMenuFolders)
			collect_folder(menuDirectory, folder, fApps);
	}

#if defined(__linux__)
	std::vector<TLinuxApp> linuxApps;
	TLinuxAppsMenu::GetApps(linuxApps);
	for (const TLinuxApp& linuxApp : linuxApps) {
		// The desktop's menus usually offer some of the Deskbar menu's
		// applications a second time; the Deskbar menu's entry wins.
		bool alreadyListed = false;
		for (size_t i = 0; i < fApps.size() && !alreadyListed; i++)
			alreadyListed = fApps[i].name.Compare(linuxApp.name) == 0;
		if (alreadyListed)
			continue;

		TSearchApp app;
		app.name = linuxApp.name;
		app.desktopFile = linuxApp.desktopFile;
		app.icon = TLinuxAppsMenu::GetIcon(linuxApp.icon.String(),
			menu_icon_size());
		fApps.push_back(app);
	}
#endif

	std::sort(fApps.begin(), fApps.end(),
		[](const TSearchApp& a, const TSearchApp& b) {
			int result = strcasecmp(a.name.String(), b.name.String());
			if (result != 0)
				return result < 0;
			return strcmp(a.name.String(), b.name.String()) < 0;
		});
}


void
TSearchMenu::_Reset()
{
	fQuery.Truncate(0);
	fSelectedItem = NULL;

	if (CountItems() > 1)
		RemoveItems(1, CountItems() - 1, true);

	if (fFieldItem == NULL) {
		fFieldItem = new TSearchFieldItem();
		AddItem(fFieldItem);
	}

	_CollectApps();
	_Filter();
}


void
TSearchMenu::_Filter()
{
	if (fFieldItem == NULL)
		return;

	fFieldItem->SetQuery(fQuery);

	if (CountItems() > 1)
		RemoveItems(1, CountItems() - 1, true);
	fSelectedItem = NULL;

	BString query(fQuery);
	query.ToLower();

	BList items(20);
	int32 matches = 0;
	for (size_t i = 0; i < fApps.size(); i++) {
		const TSearchApp& app = fApps[i];

		if (!query.IsEmpty()) {
			BString name(app.name);
			name.ToLower();
			if (name.FindFirst(query) < 0)
				continue;
		}

		items.AddItem(_NewItem(app));
		matches++;
	}

	if (matches == 0) {
		BMenuItem* item = new BMenuItem(
			B_TRANSLATE("No matching applications"), NULL);
		item->SetEnabled(false);
		items.AddItem(item);
	}

	AddList(&items, 1);
}


BMenuItem*
TSearchMenu::_NewItem(const TSearchApp& app)
{
	BMessage* message = NULL;

#if defined(__linux__)
	if (app.IsLinuxApp()) {
		message = new BMessage(kLaunchLinuxApp);
		message->AddString("path", app.desktopFile.String());
	} else {
		message = new BMessage(B_REFS_RECEIVED);
		message->AddRef("refs", &app.ref);
	}
#else
	message = new BMessage(B_REFS_RECEIVED);
	message->AddRef("refs", &app.ref);
#endif

	BBitmap* icon = app.icon != NULL ? new BBitmap(app.icon) : NULL;
	BMenuItem* item = new SearchAppItem(this, app.name.String(), message, icon);
	item->SetTarget(be_app);

	return item;
}
