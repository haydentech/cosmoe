#include <Application.h>
#include <new>
#include "mergewindow.h"
#include "IconTab.h"
#include "IconTabView.h"
#include "mergefile.h"
#include "mergefolder.h"
#include "FilenameFiltersWindow.h"
#include "TextFiltersWindow.h"
#include "VectorImageButton.h"

#include <AppFileInfo.h>
#include <Alert.h>
#include <Bitmap.h>
#include <Box.h>
#include <Button.h>
#include <Catalog.h>
#include <CheckBox.h>
#include <File.h>
#include <FindDirectory.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <ControlLook.h>
#include <Entry.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <algorithm>
#include <Menu.h>
#include <MenuItem.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <Resources.h>
#include <ScrollView.h>
#include <StringItem.h>
#include <StringView.h>
#include <TabView.h>
#include <TextView.h>
#include <InterfaceDefs.h>
#include <stdio.h>


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "MergeWindow"


const int SHOW_FILE_PANEL = 'SHFP';
const int SHOW_SAVE_PANEL = 'SHSP';

const uint32 TOGGLE_IGNORE_WHITESPACE = 'IgWs';
const uint32 TOGGLE_SHOW_WHITESPACE = 'SwWs';
const uint32 TOGGLE_SHOW_LINE_NUMBERS = 'SwLn';
const uint32 TOGGLE_SHOW_OVERVIEW_MAPS = 'SwOv';
const uint32 OPEN_RECENT_FILE = 'OpRF';
const uint32 OPEN_RECENT_FOLDER = 'OpRG';

#ifdef __HAIKU__

status_t
GetAppIcon(const char* iconName, icon_size which, BBitmap* icon)
{
	// Check the icon bitmap
	if (icon == NULL || icon->InitCheck() < B_OK) {
		return B_BAD_DATA;
	}

	// Load the raw icon data
	size_t size = 0;
	const uint8* rawIcon;

	// Try to load vector icon
	rawIcon = (const uint8*)be_app->AppResources()->LoadResource(B_VECTOR_ICON_TYPE, iconName, &size);
	if (rawIcon != NULL && BIconUtils::GetVectorIcon(rawIcon, size, icon) == B_OK) {
		return B_OK;
	}

	// Fall back to bitmap icon, then mini bitmap icon
	rawIcon = (const uint8*)be_app->AppResources()->LoadResource(B_LARGE_ICON_TYPE, iconName, &size);

	if (rawIcon == NULL) {
		rawIcon = (const uint8*)be_app->AppResources()->LoadResource(B_MINI_ICON_TYPE, iconName, &size);
	}

	if (rawIcon == NULL) {
		delete icon;
		return B_ENTRY_NOT_FOUND;
	}

	// Handle color space conversion
	if (icon->ColorSpace() != B_CMAP8) {
		BIconUtils::ConvertFromCMAP8(rawIcon, which, which, which, icon);
	}

	return B_OK;
}
#endif

namespace {

const uint32 CLOSE_SAVE_SELECTED = 'ClSv';
const uint32 CLOSE_DISCARD = 'ClDs';
const uint32 CLOSE_CONFIRMED = 'ClCf';

status_t
GetRecentSettingsPath(BPath& path)
{
	status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path, true);
	if (status != B_OK)
		return status;

	return path.Append("Mergify_settings");
}

status_t
LoadAppIcon(const char* iconName, BBitmap* icon)
{
#if !defined(__HAIKU__)
	return BIconUtils::GetAppIcon(iconName, B_LARGE_ICON, icon);
#else
	return GetAppIcon(iconName, B_LARGE_ICON, icon);
#endif
}


IconTab*
CreateIconTab(const char* label, const char* iconName, bool closeable)
{
	IconTab* tab = new IconTab(NULL, closeable);
	tab->SetLabel(label);
	if (iconName != NULL && iconName[0] != '\0') {
		BBitmap icon(BRect(0, 0, 31, 31), 0, B_RGBA32);
		status_t status = LoadAppIcon(iconName, &icon);
		if (status == B_OK)
			tab->SetIcon(&icon);
		else
			fprintf(stderr, "Unable to load tab icon '%s': %d\n", iconName,
				status);
	}
	return tab;
}

class MergeTabView : public BIconTabView {
public:
	MergeTabView()
		:
		BIconTabView("tab_view", B_WIDTH_FROM_LABEL)
	{
	}

	void Select(int32 index) override
	{
		BIconTabView::Select(index);
		MergeWindow* window = dynamic_cast<MergeWindow*>(Window());
		if (window != NULL)
			window->UpdateSaveState();
		if (window != NULL)
			window->UpdateNavigationState();
	}
};

void
ShowSaveError(const char* path, status_t status)
{
	char text[256];
	if (path[0] == '\0') {
		snprintf(text, sizeof(text), "This pane has no loaded file path. "
			"Its buffer remains modified.");
	} else {
		snprintf(text, sizeof(text), "Unable to save the file (error %d). "
			"The file may be incomplete; the buffer remains modified.", status);
	}
	(new BAlert("Save failed", text, "OK", NULL, NULL,
		B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
}


class CloseConfirmation : public BWindow {
public:
	CloseConfirmation(MergeWindow* owner, BTab* tab, MergeFileView* fileView)
		:
		BWindow(BRect(0, 0, 480, 200), "Save changes?",
			B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
			B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_CLOSE_ON_ESCAPE
				| B_AUTO_UPDATE_SIZE_LIMITS),
		fOwner(owner),
		fTab(tab)
	{
		BGroupView* choices = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
		for (int32 side = 0; side < 2; side++) {
			fChoices[side] = NULL;
			if (!fileView->PaneModified(side))
				continue;
			const char* path = fileView->FilePath(side);
			const char* label = path[0] != '\0' ? path
				: (side == 0 ? "Left pane (no loaded file)"
					: "Right pane (no loaded file)");
			fChoices[side] = new BCheckBox(side == 0 ? "save_left" : "save_right",
				label, NULL);
			fChoices[side]->SetValue(B_CONTROL_ON);
			choices->GroupLayout()->AddView(fChoices[side]);
		}

		BButton* discard = new BButton("close_discard", "Close without Saving",
			new BMessage(CLOSE_DISCARD));
		BButton* cancel = new BButton("close_cancel", "Cancel",
			new BMessage(B_QUIT_REQUESTED));
		BButton* save = new BButton("close_save", "Save",
			new BMessage(CLOSE_SAVE_SELECTED));
		BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
			.SetInsets(B_USE_WINDOW_SPACING, B_USE_WINDOW_SPACING,
				B_USE_WINDOW_SPACING, B_USE_WINDOW_SPACING)
			.Add(new BStringView(NULL, "Save changes to documents before closing?"))
			.Add(new BStringView(NULL,
				"If you don't save, changes will be permanently lost."))
			.Add(choices)
			.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
				.Add(discard)
				.AddGlue()
				.Add(cancel)
				.Add(save)
			.End();
		SetDefaultButton(save);
		ResizeToPreferred();
		CenterIn(owner->Frame());
		MoveOnScreen();
	}

	void MessageReceived(BMessage* message) override
	{
		if (message->what != CLOSE_SAVE_SELECTED
			&& message->what != CLOSE_DISCARD) {
			BWindow::MessageReceived(message);
			return;
		}

		BMessage result(CLOSE_CONFIRMED);
		status_t status = result.AddPointer("tab", fTab);
		for (int32 side = 0; side < 2 && status == B_OK; side++) {
			bool save = message->what == CLOSE_SAVE_SELECTED
				&& fChoices[side] != NULL
				&& fChoices[side]->Value() == B_CONTROL_ON;
			status = result.AddBool(side == 0 ? "save_left" : "save_right", save);
			if (status == B_OK) {
				status = result.AddBool(side == 0 ? "offered_left" : "offered_right",
					fChoices[side] != NULL);
			}
		}
		if (status == B_OK)
			status = fOwner.SendMessage(&result);
		if (status != B_OK) {
			fprintf(stderr, "Unable to confirm tab close: %d\n", status);
			(new BAlert("Close failed", "Unable to close the tab. "
				"Your changes remain open.", "OK", NULL, NULL,
				B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
			return;
		}
		PostMessage(B_QUIT_REQUESTED);
	}

private:
	BMessenger fOwner;
	BTab* fTab;
	BCheckBox* fChoices[2];
};

} // namespace


MergeWindow::MergeWindow(BRect rect)
	: BWindow(rect, B_TRANSLATE_SYSTEM_NAME("Mergify"), B_TITLED_WINDOW, 0)
{
}


MergeWindow::~MergeWindow()
{
	delete fOpenPanel;
	delete fSavePanel;
}


BFilePanel*
MergeWindow::OpenPanel()
{
	if (fOpenPanel == NULL) {
		fOpenPanel = new(std::nothrow) BFilePanel(B_OPEN_PANEL, NULL, NULL,
			B_FILE_NODE, false);
	}
	return fOpenPanel;
}


BFilePanel*
MergeWindow::SavePanel()
{
	if (fSavePanel == NULL)
		fSavePanel = new(std::nothrow) BFilePanel(B_SAVE_PANEL);
	return fSavePanel;
}


bool MergeWindow::QuitRequested()
{
	_SavePreferences();
	be_app->PostMessage(B_QUIT_REQUESTED);
	return (true);
}


void MergeWindow::Populate()
{
	_LoadPreferences();
	SetupMenus();
	SetupToolBar();

	BIconTabView* tabView = new MergeTabView();

	tabView->SetBorder(B_PLAIN_BORDER);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0.0f)
		.Add(mMenuBar)
		.Add(mToolBar)
		.Add(tabView);

	BView* homeTabView = new BView("Home",
		B_WILL_DRAW | B_SUPPORTS_LAYOUT);
	homeTabView->SetResizingMode(B_FOLLOW_ALL);
	homeTabView->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	homeTabView->SetLayout(new BGroupLayout(B_VERTICAL, B_USE_DEFAULT_SPACING));

	auto createRecentList = [this](const char* boxName, const char* title,
		const char* listName, const char* scrollName, uint32 invokeMessage,
		BListView** listOut) -> BView* {
		BBox* box = new BBox(boxName);
		box->SetLabel(title);
		box->SetExplicitMinSize(BSize(640, 128));
		box->SetExplicitPreferredSize(BSize(720, 260));

		BListView* list = new BListView(listName);
		list->SetInvocationMessage(new BMessage(invokeMessage));
		list->SetTarget(this);
		BScrollView* scrollView = new BScrollView(scrollName, list,
			0, false, true, B_NO_BORDER);
		BLayoutBuilder::Group<>(box, B_VERTICAL, B_USE_SMALL_SPACING)
			.SetInsets(B_USE_SMALL_SPACING,
				box->TopBorderOffset()
					+ BPrivate::BControlLook::ComposeSpacing(
						B_USE_SMALL_SPACING),
				B_USE_SMALL_SPACING, B_USE_SMALL_SPACING)
			.Add(scrollView);

		*listOut = list;
		return box;
	};

	BView* recentFilesBox = createRecentList("recent_files_box",
		"Recent File Comparisons", "recent_files_list", "recent_files_scroll",
		OPEN_RECENT_FILE, &fRecentFileList);
	BView* recentFoldersBox = createRecentList("recent_folders_box",
		"Recent Folder Comparisons", "recent_folders_list", "recent_folders_scroll",
		OPEN_RECENT_FOLDER, &fRecentFolderList);

	BLayoutBuilder::Group<>(homeTabView, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.AddGlue()
		.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.AddGlue()
			.AddGroup(B_VERTICAL, B_USE_DEFAULT_SPACING)
				.Add(recentFilesBox, 1.0f)
				.Add(recentFoldersBox, 1.0f)
			.End()
			.AddGlue()
		.End()
		.AddGlue();

	tabView->AddTab(homeTabView, CreateIconTab(B_TRANSLATE("Home"),
		"home_icon", false));

	_UpdateRecentLists();
	tabView->Select(0);
}


void MergeWindow::SetupMenus()
{
	mMenuBar = new BMenuBar("Menubar");

	BMenu* fileMenu = new BMenu(B_TRANSLATE("File"));
	fileMenu->AddItem(new BMenuItem(B_TRANSLATE("New File Comparison" B_UTF8_ELLIPSIS), new BMessage(NEW_FILE_COMPARISON), 'N'));
	fileMenu->AddItem(new BMenuItem(B_TRANSLATE("New Folder Comparison" B_UTF8_ELLIPSIS), new BMessage(NEW_FOLDER_COMPARISON), 'N', B_SHIFT_KEY));
	fileMenu->AddSeparatorItem();
	fileMenu->AddItem(new BMenuItem(B_TRANSLATE("Open" B_UTF8_ELLIPSIS), new BMessage(SHOW_FILE_PANEL), 'O'));
	fSaveItem = new BMenuItem(B_TRANSLATE("Save"), new BMessage(SAVE_FILE), 'S');
	fSaveItem->SetEnabled(false);
	fileMenu->AddItem(fSaveItem);
	fileMenu->AddItem(new BMenuItem(B_TRANSLATE("Save As" B_UTF8_ELLIPSIS),
		new BMessage(SHOW_SAVE_PANEL), 'S', B_SHIFT_KEY));
	fileMenu->AddSeparatorItem();
	fileMenu->AddItem(new BMenuItem(B_TRANSLATE("Quit"), new BMessage(B_QUIT_REQUESTED), 'Q'));
	mMenuBar->AddItem( fileMenu );

	BMenu* editMenu = new BMenu(B_TRANSLATE("Edit"));
	editMenu->AddItem(new BMenuItem(B_TRANSLATE("Undo"), new BMessage( B_UNDO ), 'Z'));
	editMenu->AddSeparatorItem();
	editMenu->AddItem(new BMenuItem(B_TRANSLATE("Cut"), new BMessage( B_CUT ), 'X'));
	editMenu->AddItem(new BMenuItem(B_TRANSLATE("Copy"), new BMessage( B_COPY ), 'C'));
	editMenu->AddItem(new BMenuItem(B_TRANSLATE("Paste"), new BMessage( B_PASTE ), 'V'));
	editMenu->AddSeparatorItem();
	editMenu->AddItem(new BMenuItem(B_TRANSLATE("Find" B_UTF8_ELLIPSIS),
		new BMessage(FIND_TEXT), 'F'));
	mMenuBar->AddItem( editMenu );

	BMenu* optionsMenu = new BMenu(B_TRANSLATE("Options"));
	fIgnoreWhitespaceItem = new BMenuItem(B_TRANSLATE("Ignore Whitespace"),
		new BMessage(TOGGLE_IGNORE_WHITESPACE));
	fIgnoreWhitespaceItem->SetMarked(fIgnoreWhitespace);
	optionsMenu->AddItem(fIgnoreWhitespaceItem);
	fShowWhitespaceItem = new BMenuItem(B_TRANSLATE("Show Whitespace"),
		new BMessage(TOGGLE_SHOW_WHITESPACE));
	fShowWhitespaceItem->SetMarked(fShowWhitespace);
	optionsMenu->AddItem(fShowWhitespaceItem);
	fShowLineNumbersItem = new BMenuItem(B_TRANSLATE("Show Line Numbers"),
		new BMessage(TOGGLE_SHOW_LINE_NUMBERS));
	fShowLineNumbersItem->SetMarked(fShowLineNumbers);
	optionsMenu->AddItem(fShowLineNumbersItem);
	fShowOverviewMapsItem = new BMenuItem(B_TRANSLATE("Show Overview Maps"),
		new BMessage(TOGGLE_SHOW_OVERVIEW_MAPS));
	fShowOverviewMapsItem->SetMarked(fShowOverviewMaps);
	optionsMenu->AddItem(fShowOverviewMapsItem);
	optionsMenu->AddSeparatorItem();
	optionsMenu->AddItem(new BMenuItem(B_TRANSLATE("Filename Filters" B_UTF8_ELLIPSIS),
		new BMessage(SHOW_FILENAME_FILTERS)));
	optionsMenu->AddItem(new BMenuItem(B_TRANSLATE("Text Filters" B_UTF8_ELLIPSIS),
		new BMessage(SHOW_TEXT_FILTERS)));
	mMenuBar->AddItem(optionsMenu);

	mMenuBar->SetTargetForItems(this);
}


void MergeWindow::SetupToolBar()
{
	mToolBar = new BToolBar(B_HORIZONTAL);
	mToolBar->SetName("mergify_toolbar");
	mToolBar->SetExplicitMinSize(BSize(0.0F, 60.0F));
	auto addAction = [this](const char* iconName, const char* label,
		uint32 command) {
		BBitmap icon(BRect(0, 0, 31, 31), 0, B_RGBA32);
		status_t status = LoadAppIcon(iconName, &icon);
		if (status != B_OK) {
			fprintf(stderr, "Unable to load toolbar icon '%s': %d\n",
				iconName, status);
		}
		mToolBar->AddAction(command, this, status == B_OK ? &icon : NULL,
			label, status == B_OK ? NULL : label);
	};

	addAction("new_file_icon", B_TRANSLATE("New File Comparison…"), NEW_FILE_COMPARISON);
	addAction("new_folder_icon", B_TRANSLATE("New Folder Comparison…"), NEW_FOLDER_COMPARISON);
	mToolBar->AddSeparator();
	addAction("save_icon", B_TRANSLATE("Save"), SAVE_FILE);
	mToolBar->SetActionEnabled(SAVE_FILE, false);
	mToolBar->AddSeparator();
	addAction("find_icon", B_TRANSLATE("Find"), FIND_TEXT);
	mToolBar->SetActionEnabled(FIND_TEXT, false);
	addAction("up_icon", B_TRANSLATE("Previous difference"), PREV_CHANGE);
	mToolBar->SetActionEnabled(PREV_CHANGE, false);
	addAction("down_icon", B_TRANSLATE("Next difference"), NEXT_CHANGE);
	mToolBar->SetActionEnabled(NEXT_CHANGE, false);
	mToolBar->AddSeparator();
	addAction("left_icon", B_TRANSLATE("Copy to Left"), MOVE_LEFT);
	mToolBar->SetActionEnabled(MOVE_LEFT, false);
	addAction("right_icon", B_TRANSLATE("Copy to Right"), MOVE_RIGHT);
	mToolBar->SetActionEnabled(MOVE_RIGHT, false);
	mToolBar->AddSeparator();
	addAction("flip_icon", B_TRANSLATE("Swap Panes"), SWAP_PANES);
	mToolBar->SetActionEnabled(SWAP_PANES, false);
	mToolBar->AddGlue();
}

MergeFileView*
MergeWindow::_ActiveFileView() const
{
	BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
	return tabs != NULL
		? dynamic_cast<MergeFileView*>(tabs->ViewForTab(tabs->Selection()))
		: NULL;
}


void
MergeWindow::UpdateSaveState()
{
	MergeFileView* fileView = _ActiveFileView();
	bool enabled = fileView != NULL && fileView->ActivePaneModified();
	if (fSaveItem != NULL)
		fSaveItem->SetEnabled(enabled);
	if (mToolBar != NULL)
		mToolBar->SetActionEnabled(SAVE_FILE, enabled);
}


void
MergeWindow::UpdateNavigationState()
{
	BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
	BView* view = tabs != NULL ? tabs->ViewForTab(tabs->Selection()) : NULL;
	MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
	MergeFolderView* folderView = dynamic_cast<MergeFolderView*>(view);
	bool comparison = fileView != NULL || folderView != NULL;
	bool differences = fileView != NULL ? fileView->HasDifferences()
		: folderView != NULL && folderView->HasDifferences();
	bool copyLeft = false;
	bool copyRight = false;
	if (fileView != NULL) {
		copyLeft = fileView->CanCopyFromSide(1);
		copyRight = fileView->CanCopyFromSide(0);
	} else if (folderView != NULL) {
		copyLeft = folderView->CanCopyFromSide(1);
		copyRight = folderView->CanCopyFromSide(0);
	}
	if (mToolBar != NULL) {
		mToolBar->SetActionEnabled(FIND_TEXT, comparison);
		mToolBar->SetActionEnabled(NEXT_CHANGE, differences);
		mToolBar->SetActionEnabled(PREV_CHANGE, differences);
		mToolBar->SetActionEnabled(SWAP_PANES, comparison);
		mToolBar->SetActionEnabled(MOVE_LEFT, copyLeft);
		mToolBar->SetActionEnabled(MOVE_RIGHT, copyRight);
	}
}


void MergeWindow::MessageReceived(BMessage* message)
{
	switch(message->what)
	{
		case B_UNDO:
		case B_CUT:
		case B_COPY:
		case B_PASTE:
		case B_SELECT_ALL:
		{
			BTextView* textView = dynamic_cast<BTextView*>(CurrentFocus());
			if (textView != NULL)
				textView->MessageReceived(message);
			else
				BWindow::MessageReceived(message);
			break;
		}

		case SAVE_FILE:
		{
			MergeFileView* fileView = _ActiveFileView();
			if (fileView == NULL || !fileView->ActivePaneModified()) {
				fprintf(stderr, "Cannot save without a modified active pane\n");
				break;
			}
			status_t status = fileView->SaveActiveFile();
			if (status != B_OK)
				ShowSaveError(fileView->ActiveFilePath(), status);
			break;
		}

		case FIND_TEXT:
		{
			BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
			BView* view = tabs != NULL
				? tabs->ViewForTab(tabs->Selection()) : NULL;
			MergeFolderView* folderView = dynamic_cast<MergeFolderView*>(view);
			MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
			if (folderView != NULL)
				folderView->ShowFind();
			else if (fileView != NULL)
				fileView->ShowFind();
			else
				fprintf(stderr, "Find needs a comparison tab\n");
			break;
		}

		case MOVE_LEFT:
		case MOVE_RIGHT:
		{
			BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
			BView* view = tabs != NULL
				? tabs->ViewForTab(tabs->Selection()) : NULL;
			MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
			MergeFolderView* folderView = dynamic_cast<MergeFolderView*>(view);
			int32 sourceSide = message->what == MOVE_RIGHT ? 0 : 1;
			if (fileView != NULL) {
				fileView->CopyFromSide(sourceSide);
			} else if (folderView != NULL) {
				folderView->CopyFromSide(sourceSide);
			} else {
				fprintf(stderr, "Cannot copy without a comparison tab\n");
			}
			UpdateNavigationState();
			break;
		}

		case SWAP_PANES:
		{
			BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
			BView* view = tabs != NULL
				? tabs->ViewForTab(tabs->Selection()) : NULL;
			MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
			MergeFolderView* folderView = dynamic_cast<MergeFolderView*>(view);
			if (fileView != NULL)
				fileView->SwapPanes();
			else if (folderView != NULL)
				folderView->SwapPanes();
			else
				fprintf(stderr, "Cannot swap panes without a comparison tab\n");
			break;
		}

		case NEXT_CHANGE:
		case PREV_CHANGE:
		{
			BTabView* tabs = dynamic_cast<BTabView*>(FindView("tab_view"));
			BView* view = tabs != NULL
				? tabs->ViewForTab(tabs->Selection()) : NULL;
			MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
			MergeFolderView* folderView = dynamic_cast<MergeFolderView*>(view);
			bool forward = message->what == NEXT_CHANGE;
			if (fileView != NULL && fileView->HasDifferences())
				fileView->NavigateDifference(forward);
			else if (folderView != NULL && folderView->HasDifferences())
				folderView->NavigateDifference(forward);
			else
				fprintf(stderr, "No differences available to navigate\n");
			break;
		}

		case NEW_FILE_COMPARISON:
		{
			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for file comparison\n");
				break;
			}

			MergeFileView* fileView = new MergeFileView("File Comparison");
			tabView->AddTab(fileView,
				CreateIconTab(B_TRANSLATE("File Comparison"), "file_icon", true));
			fileView->SetIgnoreWhitespace(fIgnoreWhitespace);
			fileView->SetTextFilters(fTextFilters);
			fileView->SetShowWhitespace(fShowWhitespace);
			fileView->SetShowLineNumbers(fShowLineNumbers);
			fileView->SetShowOverviewMaps(fShowOverviewMaps);
			tabView->Select(tabView->CountTabs() - 1);
			const char* leftPath = "";
			const char* rightPath = "";
			status_t leftStatus = message->FindString("left_path", &leftPath);
			status_t rightStatus = message->FindString("right_path",
				&rightPath);
			if (leftStatus == B_OK || rightStatus == B_OK)
				fileView->LoadFiles(leftPath, rightPath);
			break;
		}

		case NEW_FOLDER_COMPARISON:
		{
			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for folder comparison\n");
				break;
			}

			MergeFolderView* folderView = new MergeFolderView("Folder Comparison");
			tabView->AddTab(folderView, CreateIconTab(B_TRANSLATE("Folder Comparison"), "folder_icon", true));
			folderView->SetShowOverviewMaps(fShowOverviewMaps);
			folderView->SetFilenameFilters(fFilenameFilters);
			tabView->Select(tabView->CountTabs() - 1);
			const char* leftPath = "";
			const char* rightPath = "";
			status_t leftStatus = message->FindString("left_path", &leftPath);
			status_t rightStatus = message->FindString("right_path", &rightPath);
			if (leftStatus == B_OK || rightStatus == B_OK)
				folderView->LoadFolders(leftPath, rightPath);
			break;
		}

		case M_RECORD_RECENT_FILE_DIFF:
		case M_RECORD_RECENT_FOLDER_DIFF:
		{
			const char* leftPath;
			const char* rightPath;
			if (message->FindString("left_path", &leftPath) != B_OK
				|| message->FindString("right_path", &rightPath) != B_OK) {
				fprintf(stderr, "Recent comparison message has invalid paths\n");
				break;
			}

			if (message->what == M_RECORD_RECENT_FILE_DIFF)
				_RecordRecentFileDiff(leftPath, rightPath);
			else
				_RecordRecentFolderDiff(leftPath, rightPath);
			break;
		}

		case OPEN_RECENT_FILE:
		{
			int32 index = -1;
			if (message->FindInt32("index", &index) != B_OK
				&& fRecentFileList != NULL) {
				index = fRecentFileList->CurrentSelection();
			}
			_OpenRecentFile(index);
			break;
		}

		case OPEN_RECENT_FOLDER:
		{
			int32 index = -1;
			if (message->FindInt32("index", &index) != B_OK
				&& fRecentFolderList != NULL) {
				index = fRecentFolderList->CurrentSelection();
			}
			_OpenRecentFolder(index);
			break;
		}

		case SHOW_FILENAME_FILTERS:
		{
			FilenameFiltersWindow* dialog = new FilenameFiltersWindow(this,
				fFilenameFilters);
			status_t status = dialog->AddToSubset(this);
			if (status != B_OK) {
				fprintf(stderr, "Unable to open filename filters: %d\n", status);
				delete dialog;
				break;
			}
			dialog->Show();
			break;
		}

		case SHOW_TEXT_FILTERS:
		{
			TextFiltersWindow* dialog = new TextFiltersWindow(this,
				fTextFilters);
			status_t status = dialog->AddToSubset(this);
			if (status != B_OK) {
				fprintf(stderr, "Unable to open text filters: %d\n", status);
				delete dialog;
				break;
			}
			dialog->Show();
			break;
		}

		case TEXT_FILTERS_CHANGED:
		{
			TextFilterList filters;
			if (ReadTextFiltersFromMessage(message, filters) != B_OK) {
				fprintf(stderr, "Ignoring invalid text filter update\n");
				break;
			}
			fTextFilters = filters;

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView != NULL) {
				for (int32 i = 0; i < tabView->CountTabs(); i++) {
					MergeFileView* fileView
						= dynamic_cast<MergeFileView*>(tabView->ViewForTab(i));
					if (fileView != NULL)
						fileView->SetTextFilters(fTextFilters);
				}
			}
			_SavePreferences();
			break;
		}

		case FILENAME_FILTERS_CHANGED:
		{
			FilenameFilterList filters;
			if (ReadFilenameFiltersFromMessage(message, filters) != B_OK) {
				fprintf(stderr, "Ignoring invalid filename filter update\n");
				break;
			}
			fFilenameFilters = filters;

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView != NULL) {
				for (int32 i = 0; i < tabView->CountTabs(); i++) {
					MergeFolderView* folderView
						= dynamic_cast<MergeFolderView*>(tabView->ViewForTab(i));
					if (folderView != NULL)
						folderView->SetFilenameFilters(fFilenameFilters);
				}
			}
			_SavePreferences();
			break;
		}

		case TOGGLE_IGNORE_WHITESPACE:
		{
			fIgnoreWhitespace = !fIgnoreWhitespace;
			fIgnoreWhitespaceItem->SetMarked(fIgnoreWhitespace);
			_SavePreferences();

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for diff options\n");
				break;
			}

			for (int32 i = 0; i < tabView->CountTabs(); i++) {
				MergeFileView* fileView
					= dynamic_cast<MergeFileView*>(tabView->ViewForTab(i));
				if (fileView != NULL)
					fileView->SetIgnoreWhitespace(fIgnoreWhitespace);
			}
			break;
		}

		case TOGGLE_SHOW_WHITESPACE:
		{
			fShowWhitespace = !fShowWhitespace;
			fShowWhitespaceItem->SetMarked(fShowWhitespace);
			_SavePreferences();

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for display options\n");
				break;
			}

			for (int32 i = 0; i < tabView->CountTabs(); i++) {
				MergeFileView* fileView
					= dynamic_cast<MergeFileView*>(tabView->ViewForTab(i));
				if (fileView != NULL)
					fileView->SetShowWhitespace(fShowWhitespace);
			}
			break;
		}

		case TOGGLE_SHOW_OVERVIEW_MAPS:
		{
			fShowOverviewMaps = !fShowOverviewMaps;
			fShowOverviewMapsItem->SetMarked(fShowOverviewMaps);
			_SavePreferences();

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for display options\n");
				break;
			}

			for (int32 i = 0; i < tabView->CountTabs(); i++) {
				BView* view = tabView->ViewForTab(i);
				MergeFileView* fileView = dynamic_cast<MergeFileView*>(view);
				MergeFolderView* folderView
					= dynamic_cast<MergeFolderView*>(view);
				if (fileView != NULL)
					fileView->SetShowOverviewMaps(fShowOverviewMaps);
				else if (folderView != NULL)
					folderView->SetShowOverviewMaps(fShowOverviewMaps);
			}
			break;
		}

		case TOGGLE_SHOW_LINE_NUMBERS:
		{
			fShowLineNumbers = !fShowLineNumbers;
			fShowLineNumbersItem->SetMarked(fShowLineNumbers);
			_SavePreferences();

			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for display options\n");
				break;
			}

			for (int32 i = 0; i < tabView->CountTabs(); i++) {
				MergeFileView* fileView
					= dynamic_cast<MergeFileView*>(tabView->ViewForTab(i));
				if (fileView != NULL)
					fileView->SetShowLineNumbers(fShowLineNumbers);
			}
			break;
		}

		case B_REQUEST_CLOSE_TAB:
		case CLOSE_CONFIRMED:
		{
			void* requestedTab;
			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL
				|| message->FindPointer("tab", &requestedTab) != B_OK) {
				fprintf(stderr, "Ignoring invalid tab close request\n");
				break;
			}
			int32 index = -1;
			if (message->what == B_REQUEST_CLOSE_TAB) {
				void* requestedTabView;
				if (message->FindPointer("tab_view", &requestedTabView) != B_OK
					|| requestedTabView != tabView
					|| message->FindInt32("index", &index) != B_OK
					|| index < 0 || index >= tabView->CountTabs()
					|| tabView->TabAt(index) != requestedTab) {
					fprintf(stderr, "Ignoring invalid tab close request\n");
					break;
				}
			} else {
				for (int32 i = 0; i < tabView->CountTabs(); i++) {
					if (tabView->TabAt(i) == requestedTab) {
						index = i;
						break;
					}
				}
				if (index < 0) {
					fprintf(stderr, "Ignoring confirmation for a closed tab\n");
					break;
				}
			}

			IconTab* tab = dynamic_cast<IconTab*>(tabView->TabAt(index));
			if (tab == NULL || !tab->IsCloseable()) {
				fprintf(stderr, "Ignoring request to close a non-closeable tab\n");
				break;
			}

			MergeFileView* fileView
				= dynamic_cast<MergeFileView*>(tabView->ViewForTab(index));
			if (fileView != NULL && message->what == CLOSE_CONFIRMED) {
				bool save[2];
				bool offered[2];
				if (message->FindBool("save_left", &save[0]) != B_OK
					|| message->FindBool("save_right", &save[1]) != B_OK
					|| message->FindBool("offered_left", &offered[0]) != B_OK
					|| message->FindBool("offered_right", &offered[1]) != B_OK) {
					fprintf(stderr, "Ignoring invalid tab close confirmation\n");
					break;
				}
				bool needsConfirmation = false;
				for (int32 side = 0; side < 2; side++) {
					if (fileView->PaneModified(side) && !offered[side])
						needsConfirmation = true;
				}
				if (needsConfirmation) {
					BMessage retry(B_REQUEST_CLOSE_TAB);
					status_t status = retry.AddPointer("tab_view", tabView);
					if (status == B_OK)
						status = retry.AddPointer("tab", tab);
					if (status == B_OK)
						status = retry.AddInt32("index", index);
					if (status == B_OK)
						status = PostMessage(&retry);
					if (status != B_OK)
						fprintf(stderr, "Unable to confirm tab close: %d\n", status);
					break;
				}
				if (save[0] && save[1] && fileView->PaneModified(0)
					&& fileView->PaneModified(1)
					&& fileView->FilePath(0)[0] != '\0'
					&& fileView->FilePath(1)[0] != '\0') {
					BEntry left(fileView->FilePath(0), true);
					BEntry right(fileView->FilePath(1), true);
					node_ref leftNode;
					node_ref rightNode;
					if (left.GetNodeRef(&leftNode) == B_OK
						&& right.GetNodeRef(&rightNode) == B_OK
						&& leftNode == rightNode) {
						(new BAlert("Save failed", "Both panes refer to the same "
							"file. Choose one pane to save.", "OK", NULL, NULL,
							B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
						break;
					}
				}
				bool failed = false;
				for (int32 side = 0; side < 2; side++) {
					if (!save[side] || !fileView->PaneModified(side))
						continue;
					status_t status = fileView->SaveFile(side);
					if (status != B_OK) {
						ShowSaveError(fileView->FilePath(side), status);
						failed = true;
						break;
					}
				}
				if (failed)
					break;
			} else if (fileView != NULL
				&& (fileView->PaneModified(0) || fileView->PaneModified(1))) {
				CloseConfirmation* dialog = new CloseConfirmation(this, tab,
					fileView);
				status_t status = dialog->AddToSubset(this);
				if (status != B_OK) {
					fprintf(stderr, "Unable to open close confirmation: %d\n", status);
					delete dialog;
					(new BAlert("Close failed", "Unable to open the close "
						"confirmation. Your changes remain open.", "OK", NULL,
						NULL, B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go();
					break;
				}
				dialog->Show();
				break;
			}

			BTab* removedTab = tabView->RemoveTab(index);
			if (removedTab == NULL) {
				fprintf(stderr, "Unable to remove tab at index %d\n", index);
				break;
			}
			delete removedTab;
			UpdateSaveState();
			UpdateNavigationState();
			break;
		}

		case SHOW_FILE_PANEL:
			{
				BFilePanel* panel = OpenPanel();
				if (panel != NULL) {
					BMessage refs(B_REFS_RECEIVED);
					panel->SetTarget(BMessenger(be_app));
					panel->SetMessage(&refs);
					panel->SetNodeFlavors(B_FILE_NODE);
					panel->Refresh();
					panel->Show();
				} else {
					printf("Warning: File panel not initialized\n");
				}
			}
			break;

		case SHOW_SAVE_PANEL:
			{
				BFilePanel* panel = SavePanel();
				if (panel != NULL) {
					panel->Show();
				} else {
					printf("Warning: Save panel not initialized\n");
				}
			}
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


void MergeWindow::_LoadPreferences()
{
	fFilenameFilters = DefaultFilenameFilters();
	fTextFilters = DefaultTextFilters();

	BPath path;
	status_t status = GetRecentSettingsPath(path);
	if (status != B_OK) {
		fprintf(stderr, "Unable to locate Mergify preferences: %d\n", status);
		return;
	}

	BFile file(path.Path(), B_READ_ONLY);
	status = file.InitCheck();
	if (status == B_ENTRY_NOT_FOUND)
		return;
	if (status != B_OK) {
		fprintf(stderr, "Unable to open Mergify preferences: %d\n", status);
		return;
	}

	BMessage settings;
	status = settings.Unflatten(&file);
	if (status != B_OK) {
		fprintf(stderr, "Unable to read Mergify preferences: %d\n", status);
		return;
	}

	settings.FindBool("ignore_whitespace", &fIgnoreWhitespace);
	settings.FindBool("show_whitespace", &fShowWhitespace);
	settings.FindBool("show_line_numbers", &fShowLineNumbers);
	settings.FindBool("show_overview_maps", &fShowOverviewMaps);

	FilenameFilterList filters;
	if (ReadFilenameFiltersFromMessage(&settings, filters) == B_OK)
		fFilenameFilters = filters;

	TextFilterList textFilters;
	if (ReadTextFiltersFromMessage(&settings, textFilters) == B_OK)
		fTextFilters = textFilters;

	for (int32 i = 0; i < kRecentDiffLimit; i++) {
		BMessage entry;
		if (settings.FindMessage("recent_file", i, &entry) != B_OK)
			break;
		const char* leftPath;
		const char* rightPath;
		if (entry.FindString("left_path", &leftPath) != B_OK
			|| entry.FindString("right_path", &rightPath) != B_OK) {
			fprintf(stderr, "Ignoring invalid recent file preference\n");
			continue;
		}
		fRecentFileLeft[fRecentFileCount].SetTo(leftPath);
		fRecentFileRight[fRecentFileCount].SetTo(rightPath);
		fRecentFileCount++;
	}

	for (int32 i = 0; i < kRecentDiffLimit; i++) {
		BMessage entry;
		if (settings.FindMessage("recent_folder", i, &entry) != B_OK)
			break;
		const char* leftPath;
		const char* rightPath;
		if (entry.FindString("left_path", &leftPath) != B_OK
			|| entry.FindString("right_path", &rightPath) != B_OK) {
			fprintf(stderr, "Ignoring invalid recent folder preference\n");
			continue;
		}
		fRecentFolderLeft[fRecentFolderCount].SetTo(leftPath);
		fRecentFolderRight[fRecentFolderCount].SetTo(rightPath);
		fRecentFolderCount++;
	}
}


void MergeWindow::_SavePreferences()
{
	BPath path;
	status_t status = GetRecentSettingsPath(path);
	if (status != B_OK) {
		fprintf(stderr, "Unable to locate Mergify preferences: %d\n", status);
		return;
	}

	BMessage settings('MRct');
	status = settings.AddBool("ignore_whitespace", fIgnoreWhitespace);
	if (status == B_OK)
		status = settings.AddBool("show_whitespace", fShowWhitespace);
	if (status == B_OK)
		status = settings.AddBool("show_line_numbers", fShowLineNumbers);
	if (status == B_OK)
		status = settings.AddBool("show_overview_maps", fShowOverviewMaps);
	if (status == B_OK)
		status = AddFilenameFiltersToMessage(&settings, fFilenameFilters);
	if (status == B_OK)
		status = AddTextFiltersToMessage(&settings, fTextFilters);

	for (int32 i = 0; status == B_OK && i < fRecentFileCount; i++) {
		BMessage entry;
		status = entry.AddString("left_path", fRecentFileLeft[i].String());
		if (status == B_OK)
			status = entry.AddString("right_path",
				fRecentFileRight[i].String());
		if (status == B_OK)
			status = settings.AddMessage("recent_file", &entry);
	}

	for (int32 i = 0; status == B_OK && i < fRecentFolderCount; i++) {
		BMessage entry;
		status = entry.AddString("left_path", fRecentFolderLeft[i].String());
		if (status == B_OK)
			status = entry.AddString("right_path",
				fRecentFolderRight[i].String());
		if (status == B_OK)
			status = settings.AddMessage("recent_folder", &entry);
	}

	if (status != B_OK) {
		fprintf(stderr, "Unable to prepare Mergify preferences: %d\n", status);
		return;
	}

	BFile file(path.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status = file.InitCheck();
	if (status == B_OK)
		status = settings.Flatten(&file);
	if (status != B_OK) {
		fprintf(stderr, "Unable to save Mergify preferences: %d\n", status);
	}
}


void MergeWindow::_UpdateRecentLists()
{
	if (fRecentFileList != NULL) {
		fRecentFileList->MakeEmpty();
		for (int32 i = 0; i < fRecentFileCount; i++) {
			BString label(fRecentFileLeft[i]);
			if (label.Length() > 0 && fRecentFileRight[i].Length() > 0)
				label << " : ";
			label << fRecentFileRight[i];
			fRecentFileList->AddItem(new BStringItem(label.String()));
		}
	}

	if (fRecentFolderList != NULL) {
		fRecentFolderList->MakeEmpty();
		for (int32 i = 0; i < fRecentFolderCount; i++) {
			BString label(fRecentFolderLeft[i]);
			if (label.Length() > 0 && fRecentFolderRight[i].Length() > 0)
				label << " : ";
			label << fRecentFolderRight[i];
			fRecentFolderList->AddItem(new BStringItem(label.String()));
		}
	}
}


void MergeWindow::_RecordRecentFileDiff(const char* leftPath, const char* rightPath)
{
	for (int32 i = 0; i < fRecentFileCount; i++) {
		if (fRecentFileLeft[i] != leftPath
			|| fRecentFileRight[i] != rightPath) {
			continue;
		}
		for (int32 j = i; j + 1 < fRecentFileCount; j++) {
			fRecentFileLeft[j] = fRecentFileLeft[j + 1];
			fRecentFileRight[j] = fRecentFileRight[j + 1];
		}
		fRecentFileCount--;
		break;
	}

	for (int32 i = std::min(fRecentFileCount, kRecentDiffLimit - 1); i > 0; i--) {
		fRecentFileLeft[i] = fRecentFileLeft[i - 1];
		fRecentFileRight[i] = fRecentFileRight[i - 1];
	}
	fRecentFileLeft[0] = leftPath;
	fRecentFileRight[0] = rightPath;
	if (fRecentFileCount < kRecentDiffLimit)
		fRecentFileCount++;
	_UpdateRecentLists();
}


void MergeWindow::_RecordRecentFolderDiff(const char* leftPath, const char* rightPath)
{
	for (int32 i = 0; i < fRecentFolderCount; i++) {
		if (fRecentFolderLeft[i] != leftPath
			|| fRecentFolderRight[i] != rightPath) {
			continue;
		}
		for (int32 j = i; j + 1 < fRecentFolderCount; j++) {
			fRecentFolderLeft[j] = fRecentFolderLeft[j + 1];
			fRecentFolderRight[j] = fRecentFolderRight[j + 1];
		}
		fRecentFolderCount--;
		break;
	}

	for (int32 i = std::min(fRecentFolderCount, kRecentDiffLimit - 1);
			i > 0; i--) {
		fRecentFolderLeft[i] = fRecentFolderLeft[i - 1];
		fRecentFolderRight[i] = fRecentFolderRight[i - 1];
	}
	fRecentFolderLeft[0] = leftPath;
	fRecentFolderRight[0] = rightPath;
	if (fRecentFolderCount < kRecentDiffLimit)
		fRecentFolderCount++;
	_UpdateRecentLists();
}


void MergeWindow::_OpenRecentFile(int32 index)
{
	if (index < 0 || index >= fRecentFileCount) {
		fprintf(stderr, "Invalid recent file comparison selection\n");
		return;
	}

	BMessage message(NEW_FILE_COMPARISON);
	status_t status = message.AddString("left_path",
		fRecentFileLeft[index].String());
	if (status == B_OK)
		status = message.AddString("right_path",
			fRecentFileRight[index].String());
	if (status == B_OK)
		status = PostMessage(&message, this);
	if (status != B_OK) {
		fprintf(stderr, "Unable to open recent file comparison: %d\n", status);
	}
}


void MergeWindow::_OpenRecentFolder(int32 index)
{
	if (index < 0 || index >= fRecentFolderCount) {
		fprintf(stderr, "Invalid recent folder comparison selection\n");
		return;
	}

	BMessage message(NEW_FOLDER_COMPARISON);
	status_t status = message.AddString("left_path",
		fRecentFolderLeft[index].String());
	if (status == B_OK)
		status = message.AddString("right_path",
			fRecentFolderRight[index].String());
	if (status == B_OK)
		status = PostMessage(&message, this);
	if (status != B_OK) {
		fprintf(stderr, "Unable to open recent folder comparison: %d\n", status);
	}
}

