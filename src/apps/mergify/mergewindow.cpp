/*This is diswindow.cpp*/

#include <Application.h>
#include "mergewindow.h"
#include "IconTab.h"
#include "IconTabView.h"
#include "mergefile.h"
#include "mergefolder.h"
#include "VectorImageButton.h"

#include <AppFileInfo.h>
#include <Bitmap.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <Menu.h>
#include <MenuItem.h>
#include <Message.h>
#include <StringView.h>
#include <TabView.h>
#include <InterfaceDefs.h>
#include <stdio.h>


const int SHOW_FILE_PANEL = 'SHFP';
const int SHOW_SAVE_PANEL = 'SHSP';

const int NEW_FOLDER_COMPARISON = 'NFiC';
namespace {

IconTab*
CreateIconTab(const char* label, const char* iconName, bool closeable)
{
	IconTab* tab = new IconTab(NULL, closeable);
	tab->SetLabel(label);
	if (iconName != NULL && iconName[0] != '\0') {
		BBitmap icon(BRect(0, 0, 31, 31), 0, B_RGBA32);
		status_t status;
#if !defined(__HAIKU__)
		status = BIconUtils::GetAppIcon(iconName, B_LARGE_ICON, &icon);
#else
		status = GetAppIcon(iconName, B_LARGE_ICON, &icon);
#endif
		if (status == B_OK)
			tab->SetIcon(&icon);
		else
			fprintf(stderr, "Unable to load tab icon '%s': %d\n", iconName,
				status);
	}
	return tab;
}

} // namespace


MergeWindow::MergeWindow(BRect rect)
	: BWindow(rect, "Mergify", B_TITLED_WINDOW, 0),
	fFilePanel(new BFilePanel(B_OPEN_PANEL)),
	fSavePanel(new BFilePanel(B_SAVE_PANEL))
{
}


bool MergeWindow::QuitRequested()
{
	be_app->PostMessage(B_QUIT_REQUESTED);
	return (true);
}


void MergeWindow::Populate()
{
	SetupMenus();

	BIconTabView* tabView = new BIconTabView(Bounds(), "tab_view",
		B_WIDTH_FROM_LABEL);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0.0f)
		.Add(mMenuBar)
		.Add(tabView);

	BView* homeTabView = new BView("Home",
		B_WILL_DRAW | B_SUPPORTS_LAYOUT);
	homeTabView->SetResizingMode(B_FOLLOW_ALL);
	homeTabView->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	homeTabView->SetLayout(new BGroupLayout(B_VERTICAL, B_USE_DEFAULT_SPACING));

	auto createHomeAction = [this](const char* name, const char* icon,
		const char* label, uint32 messageWhat) -> BView* {
		BGroupView* action = new BGroupView(name, B_VERTICAL,
			B_USE_DEFAULT_SPACING);
		BVectorImageButton* button = new BVectorImageButton(icon,
			BSize(64, 64), new BMessage(messageWhat));
		button->SetName(name);
		button->SetTarget(this);
		button->SetExplicitMinSize(BSize(128, 96));
		button->SetExplicitPreferredSize(BSize(128, 96));
		button->SetExplicitMaxSize(BSize(128, 96));
		status_t status = button->InitCheck();
		if (status != B_OK) {
			fprintf(stderr, "Unable to load home action icon '%s': %d\n",
				icon, status);
		}

		BStringView* caption = new BStringView(NULL, label);
		caption->SetAlignment(B_ALIGN_CENTER);
		BLayoutBuilder::Group<>(action, B_VERTICAL, B_USE_DEFAULT_SPACING)
			.Add(button)
			.Add(caption);
		return action;
	};

	BView* fileAction = createHomeAction("new_file_comparison_button",
		"document_icon", "New File Comparison", M_NEW_FILE_COMPARISON);
	BView* folderAction = createHomeAction("new_folder_comparison_button",
		"folder_icon", "New Folder Comparison", NEW_FOLDER_COMPARISON);
	BLayoutBuilder::Group<>(homeTabView, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.AddGlue()
		.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.AddGlue()
			.Add(fileAction)
			.Add(folderAction)
			.AddGlue()
		.End()
		.AddGlue();

	tabView->AddTab(homeTabView, CreateIconTab("Home", "home_icon", false));

	tabView->Select(0);
}


void MergeWindow::SetupMenus()
{
	mMenuBar = new BMenuBar("Menubar");

	BMenu* fileMenu = new BMenu( "File" );
	fileMenu->AddItem(new BMenuItem("New File Comparison" B_UTF8_ELLIPSIS, new BMessage(M_NEW_FILE_COMPARISON), 'N'));
	fileMenu->AddItem(new BMenuItem("New Folder Comparison" B_UTF8_ELLIPSIS, new BMessage(NEW_FOLDER_COMPARISON), 'N', B_SHIFT_KEY));
	fileMenu->AddSeparatorItem();
	fileMenu->AddItem(new BMenuItem("Open" B_UTF8_ELLIPSIS, new BMessage(SHOW_FILE_PANEL), 'O'));
	fileMenu->AddItem(new BMenuItem("Save As" B_UTF8_ELLIPSIS, new BMessage(SHOW_SAVE_PANEL), 'S'));
	fileMenu->AddSeparatorItem();
	fileMenu->AddItem(new BMenuItem("Quit", new BMessage(B_QUIT_REQUESTED), 'Q'));
	mMenuBar->AddItem( fileMenu );

	BMenu* editMenu = new BMenu( "Edit" );
	editMenu->AddItem(new BMenuItem("Undo", new BMessage( B_UNDO ), 'Z'));
	editMenu->AddSeparatorItem();
	editMenu->AddItem(new BMenuItem("Cut", new BMessage( B_CUT ), 'X'));
	editMenu->AddItem(new BMenuItem("Copy", new BMessage( B_COPY ), 'C'));
	editMenu->AddItem(new BMenuItem("Paste", new BMessage( B_PASTE ), 'V'));
	mMenuBar->AddItem( editMenu );

	mMenuBar->SetTargetForItems(this);
}


void MergeWindow::MessageReceived(BMessage* message)
{
	switch(message->what)
	{
		case M_NEW_FILE_COMPARISON:
		{
			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL) {
				fprintf(stderr, "Unable to find tab view for file comparison\n");
				break;
			}

			MergeFileView* fileView = new MergeFileView("File Comparison");
			tabView->AddTab(fileView,
				CreateIconTab("File Comparison", "document_icon", true));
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
			tabView->AddTab(folderView, CreateIconTab("Folder Comparison", "folder_icon", true));
			tabView->Select(tabView->CountTabs() - 1);
			break;
		}

		case B_REQUEST_CLOSE_TAB:
		{
			void* requestedTabView;
			void* requestedTab;
			int32 index;
			BIconTabView* tabView
				= dynamic_cast<BIconTabView*>(FindView("tab_view"));
			if (tabView == NULL
				|| message->FindPointer("tab_view", &requestedTabView) != B_OK
				|| requestedTabView != tabView
				|| message->FindPointer("tab", &requestedTab) != B_OK
				|| message->FindInt32("index", &index) != B_OK
				|| index < 0 || index >= tabView->CountTabs()
				|| tabView->TabAt(index) != requestedTab) {
				fprintf(stderr, "Ignoring invalid tab close request\n");
				break;
			}

			IconTab* tab = dynamic_cast<IconTab*>(tabView->TabAt(index));
			if (tab == NULL || !tab->IsCloseable()) {
				fprintf(stderr, "Ignoring request to close a non-closeable tab\n");
				break;
			}

			BTab* removedTab = tabView->RemoveTab(index);
			if (removedTab == NULL) {
				fprintf(stderr, "Unable to remove tab at index %d\n", index);
				break;
			}
			delete removedTab;
			break;
		}

		case SHOW_FILE_PANEL:
			{
				if (fFilePanel) {
					fFilePanel->Show();
				} else {
					printf("Warning: File panel not initialized\n");
				}
			}
			break;

		case SHOW_SAVE_PANEL:
			{
				if (fSavePanel) {
					fSavePanel->Show();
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

