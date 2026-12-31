#include "mergefile.h"
#include "mergefolder.h"
#include "mergewindow.h"
#include "IconTab.h"

#include <Alert.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <CheckBox.h>
#include <Clipboard.h>
#include <File.h>
#include <IconUtils.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <Message.h>
#include <MessageFilter.h>
#include <OS.h>
#include <OutlineListView.h>
#include <ScrollBar.h>
#include <SplitView.h>
#include <StringItem.h>
#include <TabView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#ifdef __HAIKU__
extern status_t GetAppIcon(const char* iconName, icon_size which, BBitmap* icon);
#endif

namespace {

const uint32 kBarrier = 'test';

class Barrier : public BHandler {
public:
	Barrier()
		: BHandler("test barrier"), fSem(create_sem(0, "test barrier")),
		fMouseDowns(0) {}
	~Barrier() { delete_sem(fSem); }

	void MessageReceived(BMessage* message) override
	{
		if (message->what == kBarrier)
			release_sem(fSem);
		else if (message->what == B_MOUSE_DOWN)
			fMouseDowns++;
		else
			BHandler::MessageReceived(message);
	}

	int32 MouseDowns() const { return fMouseDowns; }

	bool Wait(BWindow* window)
	{
		return fSem >= 0 && window->PostMessage(kBarrier, this) == B_OK
			&& acquire_sem_etc(fSem, 1, B_RELATIVE_TIMEOUT, 5000000) == B_OK;
	}

private:
	sem_id fSem;
	int32 fMouseDowns;
};

class ScrollMonitor : public BMessageFilter {
public:
	ScrollMonitor()
		: BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE),
		fWatching(false), fJumped(false)
	{
		fViews[0] = fViews[1] = NULL;
	}

	void Start(BTextView* left, BTextView* right)
	{
		fViews[0] = left;
		fViews[1] = right;
		fExpected[0] = left->Bounds().LeftTop();
		fExpected[1] = right->Bounds().LeftTop();
		fJumped = false;
		fWatching = true;
	}

	bool Stop()
	{
		_Check();
		fWatching = false;
		return !fJumped;
	}

	filter_result Filter(BMessage*, BHandler**) override
	{
		_Check();
		return B_DISPATCH_MESSAGE;
	}

private:
	void _Check()
	{
		if (!fWatching || fJumped)
			return;
		for (int side = 0; side < 2; side++) {
			BPoint actual = fViews[side]->Bounds().LeftTop();
			BScrollBar* horizontal = fViews[side]->ScrollBar(B_HORIZONTAL);
			BScrollBar* vertical = fViews[side]->ScrollBar(B_VERTICAL);
			if (horizontal == NULL || vertical == NULL
				|| std::fabs(actual.x - fExpected[side].x) > 1.0f
				|| std::fabs(actual.y - fExpected[side].y) > 1.0f
				|| std::fabs(horizontal->Value() - fExpected[side].x) > 1.0f
				|| std::fabs(vertical->Value() - fExpected[side].y) > 1.0f) {
				std::fprintf(stderr,
					"Scroll jumped in pane %d: expected %.1f/%.1f, got %.1f/%.1f\n",
					side, fExpected[side].x, fExpected[side].y, actual.x, actual.y);
				fJumped = true;
				return;
			}
		}
	}

	BTextView* fViews[2];
	BPoint fExpected[2];
	bool fWatching;
	bool fJumped;
};

class Test {
public:
	struct Geometry {
		float split;
		float links;
		float leftOuter;
		float rightOuter;
		float leftInner;
		float rightInner;
		float leftScroll;
		float rightScroll;
		float leftMargin;
		float rightMargin;
		float leftGap;
		float rightGap;
		float bottomMargins[3];
	};

	Test()
		: fWindow(new MergeWindow(BRect(40, 40, 940, 640))),
		fCompare(NULL)
	{
		fWindow->Populate();
		fWindow->AddHandler(&fBarrier);
		fWindow->AddCommonFilter(&fScrollMonitor);
		fWindow->Show();
		if (fWindow->PostMessage(NEW_FILE_COMPARISON) == B_OK
			&& fBarrier.Wait(fWindow) && fWindow->Lock()) {
			fCompare = dynamic_cast<MergeFileView*>(
				fWindow->FindView("File Comparison"));
			fWindow->Unlock();
		}
	}

	~Test()
	{
		if (fWindow->Lock()) {
			fWindow->RemoveCommonFilter(&fScrollMonitor);
			fWindow->RemoveHandler(&fBarrier);
			fWindow->Quit();
		}
	}

	bool ToolbarAction(uint32 command, bool folder)
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		BButton* button = toolbar != NULL ? toolbar->FindButton(command) : NULL;
		int32 previousCount = tabs != NULL ? tabs->CountTabs() : 0;
		bool invoked = button != NULL
			&& button->IconBitmap(B_INACTIVE_ICON_BITMAP) != NULL
			&& button->Invoke() == B_OK;
		fWindow->Unlock();
		if (!invoked || !fBarrier.Wait(fWindow) || !fWindow->Lock())
			return false;
		int32 selected = tabs->Selection();
		BTab* tab = tabs->TabAt(selected);
		BView* view = tab != NULL ? tab->View() : NULL;
		bool matches = tabs->CountTabs() == previousCount + 1
			&& selected == previousCount
			&& (folder ? dynamic_cast<MergeFolderView*>(view) != NULL
				: dynamic_cast<MergeFileView*>(view) != NULL);
		tabs->Select(1);
		fWindow->Unlock();
		return matches && fBarrier.Wait(fWindow);
	}

	bool SetTexts(const char* left, const char* right)
	{
		if (fCompare == NULL || !fWindow->Lock())
			return false;
		BTextView* a = Text(0);
		BTextView* b = Text(1);
		if (a != NULL && b != NULL) {
			a->SetText(left);
			b->SetText(right);
		}
		fWindow->Unlock();
		return a != NULL && b != NULL && fBarrier.Wait(fWindow);
	}

	bool Focus(int side)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		if (text != NULL)
			text->MakeFocus();
		bool focused = text != NULL && fWindow->CurrentFocus() == text;
		fWindow->Unlock();
		return focused;
	}

	bool Focused(int side)
	{
		if (!fWindow->Lock())
			return false;
		bool focused = Text(side) != NULL && fWindow->CurrentFocus() == Text(side);
		fWindow->Unlock();
		return focused;
	}

	bool MergeUndoState(int side, bool expectedRedo)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		bool isRedo = false;
		bool matches = text != NULL && text->UndoState(&isRedo) == B_UNDO_CLEAR
			&& isRedo == expectedRedo;
		fWindow->Unlock();
		return matches;
	}

	bool Undo()
	{
		return fWindow->PostMessage(B_UNDO) == B_OK && fBarrier.Wait(fWindow)
			&& fBarrier.Wait(fWindow);
	}

	bool Type(int side, const char* text)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		if (view == NULL) {
			fWindow->Unlock();
			return false;
		}
		view->MakeFocus();
		view->Select(view->TextLength(), view->TextLength());
		BMessage message(B_KEY_DOWN);
		status_t status = message.AddData("bytes", B_STRING_TYPE, text,
			std::strlen(text) + 1);
		if (status == B_OK)
			status = fWindow->PostMessage(&message, view);
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool Reload(const char* path)
	{
		return LoadPair(path, "");
	}

	bool LoadPair(const char* left, const char* right)
	{
		if (!fWindow->Lock())
			return false;
		fCompare->LoadFiles(left, right);
		fWindow->Unlock();
		return fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool SaveState(bool enabled, bool dirty)
	{
		if (!fWindow->Lock())
			return false;
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		BMenuBar* menu = dynamic_cast<BMenuBar*>(fWindow->FindView("Menubar"));
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BMenuItem* item = menu != NULL ? menu->FindItem(SAVE_FILE) : NULL;
		BButton* button = toolbar != NULL ? toolbar->FindButton(SAVE_FILE) : NULL;
		BTab* comparison = NULL;
		if (tabs != NULL) {
			for (int32 i = 0; i < tabs->CountTabs(); i++) {
				if (tabs->ViewForTab(i) == fCompare)
					comparison = tabs->TabAt(i);
			}
		}
		const char* label = comparison != NULL ? comparison->Label() : NULL;
		size_t length = label != NULL ? std::strlen(label) : 0;
		bool matches = item != NULL && button != NULL && length > 0
			&& item->IsEnabled() == enabled && button->IsEnabled() == enabled
			&& button->IconBitmap(B_INACTIVE_ICON_BITMAP) != NULL
			&& (label[length - 1] == '*') == dirty;
		if (!matches) {
			std::fprintf(stderr, "Save state: expected %d/%d, menu %d, "
				"toolbar %d, label '%s'\n", enabled, dirty,
				item != NULL && item->IsEnabled(),
				button != NULL && button->IsEnabled(), label != NULL ? label : "");
		}
		fWindow->Unlock();
		return matches;
	}

	bool SelectTab(int32 index)
	{
		if (!fWindow->Lock())
			return false;
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		if (tabs != NULL)
			tabs->Select(index);
		bool selected = tabs != NULL && tabs->Selection() == index;
		fWindow->Unlock();
		return selected && fBarrier.Wait(fWindow);
	}

	bool NavigationState(bool find, bool differences)
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BButton* findButton = toolbar != NULL ? toolbar->FindButton(FIND_TEXT) : NULL;
		BButton* next = toolbar != NULL ? toolbar->FindButton(NEXT_CHANGE) : NULL;
		BButton* previous = toolbar != NULL ? toolbar->FindButton(PREV_CHANGE) : NULL;
		bool matches = findButton != NULL && next != NULL && previous != NULL
			&& findButton->IsEnabled() == find
			&& next->IsEnabled() == differences
			&& previous->IsEnabled() == differences;
		if (!matches) {
			std::fprintf(stderr, "Navigation state: expected %d/%d, got %d/%d/%d\n",
				find, differences, findButton != NULL && findButton->IsEnabled(),
				next != NULL && next->IsEnabled(),
				previous != NULL && previous->IsEnabled());
		}
		fWindow->Unlock();
		return matches;
	}

	bool Navigate(uint32 command)
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BButton* button = toolbar != NULL ? toolbar->FindButton(command) : NULL;
		status_t status = button != NULL && button->IsEnabled()
			? button->Invoke() : B_BAD_VALUE;
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow);
	}

	bool InputWithTooltip()
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BButton* button = toolbar != NULL ? toolbar->FindButton(NEXT_CHANGE) : NULL;
		BToolTip* tip = button != NULL ? button->ToolTip() : NULL;
		bool found = tip != NULL;
		if (found)
			button->ShowToolTip(tip);
		bool shown = false;
		for (int32 i = 0; BWindow* window = be_app->WindowAt(i); i++) {
			if (window->Title() != NULL
				&& std::strcmp(window->Title(), "tool tip") == 0
				&& !window->IsHidden()) {
				shown = true;
				break;
			}
		}
		int32 before = fBarrier.MouseDowns();
		fWindow->Unlock();
		status_t status = fWindow->PostMessage(B_MOUSE_DOWN, &fBarrier);
		bool delivered = status == B_OK && fBarrier.Wait(fWindow);
		if (!fWindow->Lock())
			return false;
		delivered = delivered && fBarrier.MouseDowns() == before + 1;
		if (button != NULL)
			button->HideToolTip();
		fWindow->Unlock();
		return found && shown && delivered;
	}

	bool DirectNavigation(uint32 command)
	{
		return fWindow->PostMessage(command) == B_OK && fBarrier.Wait(fWindow);
	}

	bool ToggleWhitespace()
	{
		return fWindow->PostMessage('IgWs') == B_OK
			&& fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool SetCaret(int side, int32 offset)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		if (view != NULL) {
			view->MakeFocus();
			view->Select(offset, offset);
		}
		fWindow->Unlock();
		return view != NULL;
	}

	bool CaretAt(int side, int32 expected)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		int32 start = -1;
		int32 end = -1;
		if (view != NULL)
			view->GetSelection(&start, &end);
		bool matches = view != NULL && fWindow->CurrentFocus() == view
			&& start == expected && end == expected
			&& view->PointAt(expected).y >= view->Bounds().top
			&& view->PointAt(expected).y <= view->Bounds().bottom;
		if (!matches)
			std::fprintf(stderr, "Caret expected %d, got %d/%d on side %d\n",
				expected, start, end, side);
		fWindow->Unlock();
		return matches;
	}

	bool CaretCentered(int side, int32 offset)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		float lineHeight = 0;
		float lineTop = view != NULL ? view->PointAt(offset, &lineHeight).y : 0;
		float center = view != NULL
			? (view->Bounds().top + view->Bounds().bottom) / 2 : 0;
		bool matches = view != NULL
			&& std::fabs(lineTop + lineHeight / 2 - center) <= 2.0f;
		if (!matches)
			std::fprintf(stderr, "Expected centered caret: %.1f vs %.1f\n",
				lineTop + lineHeight / 2, center);
		fWindow->Unlock();
		return matches;
	}

	MergeFolderView* NewFolder()
	{
		if (fWindow->PostMessage(NEW_FOLDER_COMPARISON) != B_OK
			|| !fBarrier.Wait(fWindow) || !fWindow->Lock()) {
			return NULL;
		}
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		MergeFolderView* folder = tabs != NULL
			? dynamic_cast<MergeFolderView*>(tabs->ViewForTab(tabs->Selection()))
			: NULL;
		fWindow->Unlock();
		return folder;
	}

	bool LoadFolders(MergeFolderView* folder, const char* left, const char* right)
	{
		if (folder == NULL || !fWindow->Lock())
			return false;
		folder->LoadFolders(left, right);
		fWindow->Unlock();
		return fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool FolderSelection(MergeFolderView* folder, const char* expected)
	{
		if (!fWindow->Lock())
			return false;
		bool matches = true;
		for (int side = 0; side < 2; side++) {
			BOutlineListView* list = dynamic_cast<BOutlineListView*>(
				folder->FindView(side == 0 ? "left_content" : "right_content"));
			BStringItem* item = list != NULL
				? dynamic_cast<BStringItem*>(list->ItemAt(list->CurrentSelection()))
				: NULL;
			matches &= item != NULL && std::strcmp(item->Text(), expected) == 0;
		}
		fWindow->Unlock();
		return matches;
	}

	bool SelectFolderItem(MergeFolderView* folder, int side, const char* name,
		bool collapse = false)
	{
		if (!fWindow->Lock())
			return false;
		BOutlineListView* list = dynamic_cast<BOutlineListView*>(
			folder->FindView(side == 0 ? "left_content" : "right_content"));
		BStringItem* item = NULL;
		if (list != NULL) {
			for (int32 i = 0; i < list->FullListCountItems(); i++) {
				BStringItem* candidate
					= dynamic_cast<BStringItem*>(list->FullListItemAt(i));
				if (candidate != NULL && std::strcmp(candidate->Text(), name) == 0) {
					item = candidate;
					break;
				}
			}
		}
		int32 index = item != NULL ? list->IndexOf(item) : -1;
		if (index >= 0) {
			if (collapse)
				list->Collapse(item);
			else
				list->Select(index);
		}
		fWindow->Unlock();
		return index >= 0 && fBarrier.Wait(fWindow);
	}

	bool Save(bool toolbarAction)
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BMenuBar* menu = dynamic_cast<BMenuBar*>(fWindow->FindView("Menubar"));
		BButton* button = toolbar != NULL ? toolbar->FindButton(SAVE_FILE) : NULL;
		BMenuItem* item = menu != NULL ? menu->FindItem(SAVE_FILE) : NULL;
		status_t status = B_ERROR;
		if (toolbarAction && button != NULL && button->IsEnabled()) {
			button->MakeFocus();
			status = button->Invoke();
		} else if (!toolbarAction && item != NULL && item->IsEnabled())
			status = static_cast<BInvoker*>(item)->Invoke();
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool ChangePathField(int side, const char* path)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(fCompare->FindView(
			side == 0 ? "left_file_field" : "right_file_field"));
		if (field != NULL)
			field->SetText(path);
		fWindow->Unlock();
		return field != NULL;
	}

	bool ReplaceText(int side, const char* contents)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		if (view != NULL) {
			view->MakeFocus();
			view->SetText(contents);
		}
		fWindow->Unlock();
		return view != NULL && fBarrier.Wait(fWindow);
	}

	bool SaveFails()
	{
		if (!fWindow->Lock())
			return false;
		bool failed = fCompare->SaveActiveFile() != B_OK;
		fWindow->Unlock();
		return failed;
	}

	bool RequestClose(bool click = false)
	{
		if (!fWindow->Lock())
			return false;
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		int32 index = -1;
		if (tabs != NULL) {
			for (int32 i = 0; i < tabs->CountTabs(); i++) {
				if (tabs->ViewForTab(i) == fCompare)
					index = i;
			}
		}
		status_t status = B_BAD_VALUE;
		if (index >= 0 && click) {
			BRect frame = tabs->TabFrame(index);
			BPoint position(frame.right - 10.0f,
				(frame.top + frame.bottom) / 2.0f + 2.0f);
			BMessage down(B_MOUSE_DOWN);
			down.AddPoint("be:view_where", position);
			down.AddInt32("buttons", B_PRIMARY_MOUSE_BUTTON);
			BMessage up(B_MOUSE_UP);
			up.AddPoint("be:view_where", position);
			status = fWindow->PostMessage(&down, tabs);
			if (status == B_OK)
				status = fWindow->PostMessage(&up, tabs);
		} else if (index >= 0) {
			BMessage message(B_REQUEST_CLOSE_TAB);
			status = message.AddPointer("tab", tabs->TabAt(index));
			if (status == B_OK)
				status = message.AddPointer("tab_view", tabs);
			if (status == B_OK)
				status = message.AddInt32("index", index);
			if (status == B_OK)
				status = fWindow->PostMessage(&message);
		}
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
	}

	bool NewComparison()
	{
		if (fWindow->PostMessage(NEW_FILE_COMPARISON) != B_OK
			|| !fBarrier.Wait(fWindow) || !fWindow->Lock()) {
			return false;
		}
		BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
		fCompare = tabs != NULL
			? dynamic_cast<MergeFileView*>(tabs->ViewForTab(tabs->Selection()))
			: NULL;
		fWindow->Unlock();
		return fCompare != NULL;
	}

	bool ComparisonOpen(bool expected)
	{
		for (int attempt = 0; attempt < 100; attempt++) {
			if (!fBarrier.Wait(fWindow) || !fWindow->Lock())
				return false;
			BTabView* tabs = dynamic_cast<BTabView*>(fWindow->FindView("tab_view"));
			bool found = false;
			if (tabs != NULL) {
				for (int32 i = 0; i < tabs->CountTabs(); i++)
					found |= tabs->ViewForTab(i) == fCompare;
			}
			fWindow->Unlock();
			if (found == expected)
				return true;
			snooze(10000);
		}
		return false;
	}

	bool RespondToClose(const char* action, bool leftOffered, bool rightOffered,
		bool saveLeft = true, bool saveRight = true,
		const char* leftLabel = NULL, const char* rightLabel = NULL)
	{
		BWindow* dialog = WaitForWindow("Save changes?");
		if (dialog == NULL || !dialog->Lock())
			return false;
		BCheckBox* left = dynamic_cast<BCheckBox*>(dialog->FindView("save_left"));
		BCheckBox* right = dynamic_cast<BCheckBox*>(dialog->FindView("save_right"));
		BButton* button = dynamic_cast<BButton*>(dialog->FindView(action));
		bool matches = dialog->Feel() == B_MODAL_SUBSET_WINDOW_FEEL
			&& (left != NULL) == leftOffered && (right != NULL) == rightOffered
			&& (left == NULL || left->Value() == B_CONTROL_ON)
			&& (right == NULL || right->Value() == B_CONTROL_ON)
			&& (leftLabel == NULL || (left != NULL
				&& std::strcmp(left->Label(), leftLabel) == 0))
			&& (rightLabel == NULL || (right != NULL
				&& std::strcmp(right->Label(), rightLabel) == 0));
		if (left != NULL)
			left->SetValue(saveLeft ? B_CONTROL_ON : B_CONTROL_OFF);
		if (right != NULL)
			right->SetValue(saveRight ? B_CONTROL_ON : B_CONTROL_OFF);
		status_t status = button != NULL ? button->Invoke() : B_BAD_VALUE;
		dialog->Unlock();
		return matches && status == B_OK;
	}

	bool DismissSaveError()
	{
		BWindow* window = WaitForWindow("Save failed");
		if (window == NULL || !window->Lock())
			return false;
		BAlert* alert = dynamic_cast<BAlert*>(window);
		BButton* button = alert != NULL ? alert->ButtonAt(0) : NULL;
		status_t status = button != NULL ? button->Invoke() : B_BAD_VALUE;
		window->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow);
	}

	bool DialogClosed()
	{
		for (int attempt = 0; attempt < 100; attempt++) {
			bool found = false;
			for (int32 i = 0; i < be_app->CountWindows(); i++) {
				BWindow* window = be_app->WindowAt(i);
				if (window != NULL && std::strcmp(window->Title(),
						"Save changes?") == 0) {
					found = true;
				}
			}
			if (!found)
				return true;
			snooze(10000);
		}
		return false;
	}

	bool GetGeometry(Geometry& geometry)
	{
		if (!fWindow->Lock())
			return false;
		BView* leftRow = fCompare->FindView("left_file_row");
		BView* rightRow = fCompare->FindView("right_file_row");
		BView* left = fCompare->FindView("left_file_row_content_scroll");
		BView* right = fCompare->FindView("right_file_row_content_scroll");
		BView* links = fCompare->FindView("difference_links");
		bool found = leftRow != NULL && rightRow != NULL && left != NULL
			&& right != NULL && links != NULL;
		if (found) {
			BRect leftFrame = left->ConvertToScreen(left->Bounds());
			BRect rightFrame = right->ConvertToScreen(right->Bounds());
			BRect linkFrame = links->ConvertToScreen(links->Bounds());
			BRect containerFrame = fCompare->ConvertToScreen(fCompare->Bounds());
			float leftEdge = leftRow->ConvertToScreen(
				BPoint(leftRow->Bounds().right, 0)).x;
			float rightEdge = rightRow->ConvertToScreen(B_ORIGIN).x;
			geometry.split = (leftEdge + rightEdge) / 2.0f;
			geometry.links = (linkFrame.left + linkFrame.right) / 2.0f;
			geometry.leftOuter = leftFrame.left;
			geometry.rightOuter = rightFrame.right;
			geometry.leftInner = leftFrame.right;
			geometry.rightInner = rightFrame.left;
			geometry.leftScroll = Text(0)->Bounds().top;
			geometry.rightScroll = Text(1)->Bounds().top;
			geometry.leftMargin = leftFrame.left - containerFrame.left;
			geometry.rightMargin = containerFrame.right - rightFrame.right;
			geometry.leftGap = linkFrame.left - leftFrame.right - 1.0f;
			geometry.rightGap = rightFrame.left - linkFrame.right - 1.0f;
			geometry.bottomMargins[0] = containerFrame.bottom - leftFrame.bottom;
			geometry.bottomMargins[1] = containerFrame.bottom - linkFrame.bottom;
			geometry.bottomMargins[2] = containerFrame.bottom - rightFrame.bottom;
		}
		fWindow->Unlock();
		return found;
	}

	bool CompactLayout()
	{
		Geometry geometry;
		if (!GetGeometry(geometry))
			return false;

		// The overview maps sit outside the file panes, so their visible width
		// is part of the margin between a pane and the comparison view.
		float leftMapWidth = 0.0f;
		float rightMapWidth = 0.0f;
		if (fWindow->Lock()) {
			BView* leftMap = fCompare->FindView("left_overview_map");
			BView* rightMap = fCompare->FindView("right_overview_map");
			if (leftMap != NULL && !leftMap->IsHidden())
				leftMapWidth = leftMap->Bounds().Width() + 1.0f;
			if (rightMap != NULL && !rightMap->IsHidden())
				rightMapWidth = rightMap->Bounds().Width() + 1.0f;
			fWindow->Unlock();
		}

		bool compact = std::fabs(geometry.leftMargin - leftMapWidth) <= 1.0f
			&& std::fabs(geometry.rightMargin - rightMapWidth) <= 1.0f
			&& std::fabs(geometry.leftGap) <= 1.0f
			&& std::fabs(geometry.rightGap) <= 1.0f
			&& std::fabs(geometry.bottomMargins[0]) <= 1.0f
			&& std::fabs(geometry.bottomMargins[1]) <= 1.0f
			&& std::fabs(geometry.bottomMargins[2]) <= 1.0f;
		if (!compact) {
			std::fprintf(stderr, "Comparison margins %.1f/%.1f (maps %.1f/%.1f), "
				"gaps %.1f/%.1f, bottom margins %.1f/%.1f/%.1f\n",
				geometry.leftMargin, geometry.rightMargin, leftMapWidth,
				rightMapWidth, geometry.leftGap, geometry.rightGap,
				geometry.bottomMargins[0], geometry.bottomMargins[1],
				geometry.bottomMargins[2]);
		}
		return compact;
	}

	bool DragSplitter(float distance, bool expectClamped = false, int steps = 1)
	{
		Geometry before, after;
		if (!GetGeometry(before) || !fWindow->Lock())
			return false;
		BSplitView* split = dynamic_cast<BSplitView*>(
			fCompare->FindView("file_path_split"));
		if (split == NULL) {
			fWindow->Unlock();
			return false;
		}
		BPoint position(before.split, split->ConvertToScreen(B_ORIGIN).y
			+ split->Bounds().Height() / 2.0f);
		split->ConvertFromScreen(&position);
		BMessage down(B_MOUSE_DOWN);
		down.AddPoint("be:view_where", position);
		down.AddInt32("buttons", B_PRIMARY_MOUSE_BUTTON);
		status_t status = fWindow->PostMessage(&down, split);
		fWindow->Unlock();
		bool intermediateMatches = true;
		for (int step = 1; step <= steps && status == B_OK; step++) {
			float offset = distance * step / steps;
			BMessage moved(B_MOUSE_MOVED);
			moved.AddPoint("be:view_where", BPoint(position.x + offset, position.y));
			moved.AddInt32("be:transit", B_INSIDE_VIEW);
			moved.AddInt32("buttons", B_PRIMARY_MOUSE_BUTTON);
			status = fWindow->PostMessage(&moved, split);
			if (steps > 1 && status == B_OK) {
				snooze(20000);
				if (!fBarrier.Wait(fWindow) || !GetGeometry(after)
					|| std::fabs(after.split - before.split - offset) > 2.0f
					|| std::fabs(after.links - after.split) > 2.0f) {
					std::fprintf(stderr,
						"Splitter did not follow drag at step %d\n", step);
					intermediateMatches = false;
				}
			}
		}
		BMessage up(B_MOUSE_UP);
		up.AddPoint("be:view_where", BPoint(position.x + distance, position.y));
		if (fWindow->PostMessage(&up, split) != B_OK)
			status = B_ERROR;
		if (!intermediateMatches)
			return false;
		if (status != B_OK || !fBarrier.Wait(fWindow))
			return false;

		int stable = 0;
		for (int i = 0; i < 100; i++) {
			snooze(10000);
			if (!fBarrier.Wait(fWindow) || !GetGeometry(after))
				return false;
			float movement = after.split - before.split;
			bool moved = expectClamped
				? movement * distance > 0 && std::fabs(movement) >= 50.0f
					&& std::fabs(movement) < std::fabs(distance)
				: std::fabs(movement - distance) <= 2.0f;
			bool matches = moved && std::fabs(after.links - after.split) <= 2.0f
				&& std::fabs(after.leftOuter - before.leftOuter) <= 1.0f
				&& std::fabs(after.rightOuter - before.rightOuter) <= 1.0f
				&& std::fabs(after.leftInner - before.leftInner - movement) <= 3.0f
				&& std::fabs(after.rightInner - before.rightInner - movement) <= 3.0f
				&& std::fabs(after.leftScroll - before.leftScroll) <= 1.0f
				&& std::fabs(after.rightScroll - before.rightScroll) <= 1.0f;
			stable = matches ? stable + 1 : 0;
			if (stable == 2)
				return true;
		}
		std::fprintf(stderr, "Split drag %.1f: split %.1f -> %.1f, "
			"links %.1f -> %.1f, edges %.1f/%.1f -> %.1f/%.1f, "
			"scroll %.1f/%.1f -> %.1f/%.1f\n",
			distance, before.split, after.split, before.links, after.links,
			before.leftInner, before.rightInner, after.leftInner, after.rightInner,
			before.leftScroll, before.rightScroll, after.leftScroll,
			after.rightScroll);
		return false;
	}

	bool ResizeWindow(float distance)
	{
		Geometry before, after;
		if (!GetGeometry(before) || !fWindow->Lock())
			return false;
		fWindow->ResizeBy(distance, 0);
		fWindow->Unlock();
		int stable = 0;
		for (int i = 0; i < 100; i++) {
			snooze(10000);
			if (!fBarrier.Wait(fWindow) || !GetGeometry(after))
				return false;
			bool matches = std::fabs(after.links - after.split) <= 2.0f
				&& std::fabs(after.leftOuter - before.leftOuter) <= 1.0f
				&& std::fabs(after.rightOuter - before.rightOuter - distance) <= 2.0f
				&& std::fabs(after.leftScroll - before.leftScroll) <= 1.0f
				&& std::fabs(after.rightScroll - before.rightScroll) <= 1.0f;
			stable = matches ? stable + 1 : 0;
			if (stable == 2)
				return true;
		}
		std::fprintf(stderr, "Window resize %.1f: split %.1f, links %.1f, "
			"outer edges %.1f/%.1f -> %.1f/%.1f, scroll %.1f/%.1f -> %.1f/%.1f\n",
			distance, after.split, after.links, before.leftOuter,
			before.rightOuter, after.leftOuter, after.rightOuter,
			before.leftScroll, before.rightScroll, after.leftScroll,
			after.rightScroll);
		return false;
	}

	bool Click(int side, int32 byteOffset,
		int32 button = B_PRIMARY_MOUSE_BUTTON, bool releaseOutside = false)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		BView* links = fCompare->FindView("difference_links");
		if (text == NULL || links == NULL) {
			fWindow->Unlock();
			return false;
		}
		BPoint position = text->PointAt(byteOffset);
		text->ConvertToScreen(&position);
		links->ConvertFromScreen(&position);
		position.x = side == 0 ? links->Bounds().left + 7
			: links->Bounds().right - 7;
		position.y += 6;
		BMessage down(B_MOUSE_DOWN);
		down.AddPoint("be:view_where", position);
		down.AddInt32("buttons", button);
		BMessage up(B_MOUSE_UP);
		up.AddPoint("be:view_where", releaseOutside ? BPoint(-1, -1) : position);
		status_t first = fWindow->PostMessage(&down, links);
		status_t second = fWindow->PostMessage(&up, links);
		fWindow->Unlock();
		return first == B_OK && second == B_OK && fBarrier.Wait(fWindow)
			&& fBarrier.Wait(fWindow);
	}

	bool ScrollTo(int side, int32 byteOffset)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		if (text == NULL) {
			fWindow->Unlock();
			return false;
		}
		text->ScrollToOffset(byteOffset);
		BTextView* peer = Text(1 - side);
		bool scrolled = text->Bounds().top > 0 && peer != NULL
			&& peer->Bounds().top > 0;
		fWindow->Unlock();
		return scrolled && fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow)
			&& fBarrier.Wait(fWindow);
	}

	bool ScrollHorizontally(int side, float offset)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		BTextView* peer = Text(1 - side);
		if (text == NULL || peer == NULL) {
			fWindow->Unlock();
			return false;
		}
		text->ScrollTo(BPoint(offset, text->Bounds().top));
		bool scrolled = std::fabs(text->Bounds().left - offset) <= 1.0f
			&& std::fabs(peer->Bounds().left - offset) <= 1.0f;
		fWindow->Unlock();
		return scrolled && fBarrier.Wait(fWindow);
	}

	bool ScrollVerticalBar(int side, float distance)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* text = Text(side);
		BTextView* peer = Text(1 - side);
		BScrollBar* bar = text != NULL ? text->ScrollBar(B_VERTICAL) : NULL;
		bool scrolled = false;
		if (bar != NULL && peer != NULL) {
			float oldValue = bar->Value();
			float oldPeer = peer->Bounds().top;
			bar->SetValue(oldValue + distance);
			scrolled = std::fabs(bar->Value() - oldValue - distance) <= 1.0f
				&& std::fabs(peer->Bounds().top - oldPeer) > 1.0f;
		}
		fWindow->Unlock();
		return scrolled && fBarrier.Wait(fWindow);
	}

	bool CheckHorizontalClamp()
	{
		if (!fWindow->Lock())
			return false;
		BTextView* views[2] = { Text(0), Text(1) };
		BScrollBar* bars[2] = {
			views[0] != NULL ? views[0]->ScrollBar(B_HORIZONTAL) : NULL,
			views[1] != NULL ? views[1]->ScrollBar(B_HORIZONTAL) : NULL
		};
		if (bars[0] == NULL || bars[1] == NULL) {
			fWindow->Unlock();
			return false;
		}
		float minimum, maximum[2];
		bars[0]->GetRange(&minimum, &maximum[0]);
		bars[1]->GetRange(&minimum, &maximum[1]);
		int side = maximum[0] <= maximum[1] ? 0 : 1;
		float oldOffset = maximum[side] - 5;
		bars[side]->SetValue(oldOffset);
		bool scrolled = oldOffset > 100
			&& std::fabs(views[side]->Bounds().left - oldOffset) <= 1.0f
			&& std::fabs(views[1 - side]->Bounds().left - oldOffset) <= 1.0f;
		fWindow->Unlock();
		if (!scrolled || !fBarrier.Wait(fWindow)
			|| !DragSplitter(side == 0 ? 80 : -80))
			return false;
		if (!fWindow->Lock())
			return false;
		float newMaximum;
		bars[side]->GetRange(&minimum, &newMaximum);
		bool clamped = newMaximum < oldOffset - 50
			&& std::fabs(views[side]->Bounds().left - newMaximum) <= 1.0f
			&& std::fabs(views[1 - side]->Bounds().left - newMaximum) <= 1.0f;
		fWindow->Unlock();
		return clamped;
	}

	bool MonitorScroll(bool start)
	{
		if (!fWindow->Lock())
			return false;
		bool success = true;
		if (start) {
			BTextView* left = Text(0);
			BTextView* right = Text(1);
			if (left == NULL || right == NULL)
				success = false;
			else
				fScrollMonitor.Start(left, right);
		} else
			success = fScrollMonitor.Stop();
		fWindow->Unlock();
		return success;
	}

	bool FindRowsHidden(bool hidden)
	{
		if (!fWindow->Lock())
			return false;
		BView* left = fCompare->FindView("left_find_row");
		BView* right = fCompare->FindView("right_find_row");
		bool matches = left != NULL && right != NULL
			&& left->IsHidden() == hidden && right->IsHidden() == hidden;
		fWindow->Unlock();
		return matches;
	}

	bool InvokeFind()
	{
		if (!fWindow->Lock())
			return false;
		BToolBar* toolbar = dynamic_cast<BToolBar*>(
			fWindow->FindView("mergify_toolbar"));
		BButton* button = toolbar != NULL ? toolbar->FindButton(FIND_TEXT) : NULL;
		status_t status = button != NULL && button->IsEnabled()
			? button->Invoke() : B_BAD_VALUE;
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow);
	}

	bool FindFocus(int side, bool shown)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(fCompare->FindView(
			side == 0 ? "left_find_field" : "right_find_field"));
		BView* row = fCompare->FindView(
			side == 0 ? "left_find_row" : "right_find_row");
		BView* focus = fWindow->CurrentFocus();
		bool matches = field != NULL && row != NULL
			&& focus == field->TextView() && row->IsHidden() == !shown;
		fWindow->Unlock();
		return matches;
	}

	bool SetFindText(int side, const char* text)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(fCompare->FindView(
			side == 0 ? "left_find_field" : "right_find_field"));
		if (field != NULL)
			field->SetText(text);
		fWindow->Unlock();
		return field != NULL && fBarrier.Wait(fWindow);
	}

	bool WheelFind(int side, float deltaY)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(fCompare->FindView(
			side == 0 ? "left_find_field" : "right_find_field"));
		BTextView* view = field != NULL ? field->TextView() : NULL;
		bool posted = false;
		if (view != NULL) {
			BMessage message(B_MOUSE_WHEEL_CHANGED);
			message.AddFloat("be:wheel_delta_x", 0.0f);
			message.AddFloat("be:wheel_delta_y", deltaY);
			posted = fWindow->PostMessage(&message, view) == B_OK;
		}
		fWindow->Unlock();
		return posted && fBarrier.Wait(fWindow);
	}

	bool InvokeFindButton(int side, bool forward)
	{
		if (!fWindow->Lock())
			return false;
		BView* row = fCompare->FindView(
			side == 0 ? "left_find_row" : "right_find_row");
		BButton* button = row != NULL ? dynamic_cast<BButton*>(row->FindView(
			forward ? "find_next_button" : "find_prev_button")) : NULL;
		status_t status = button != NULL ? button->Invoke() : B_BAD_VALUE;
		fWindow->Unlock();
		return status == B_OK && fBarrier.Wait(fWindow);
	}

	bool FindSelection(int side, int32 expectedStart, int32 expectedEnd)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* view = Text(side);
		int32 start = -1;
		int32 end = -1;
		if (view != NULL)
			view->GetSelection(&start, &end);
		bool matches = view != NULL && start == expectedStart
			&& end == expectedEnd;
		if (!matches) {
			std::fprintf(stderr,
				"Find selection on side %d: expected %d/%d, got %d/%d\n",
				side, expectedStart, expectedEnd, start, end);
		}
		fWindow->Unlock();
		return matches;
	}

	bool FolderFindRowsHidden(MergeFolderView* folder, bool hidden)
	{
		if (!fWindow->Lock())
			return false;
		BView* left = folder->FindView("left_find_row");
		BView* right = folder->FindView("right_find_row");
		bool matches = left != NULL && right != NULL
			&& left->IsHidden() == hidden && right->IsHidden() == hidden;
		fWindow->Unlock();
		return matches;
	}

	bool FolderFindFocus(MergeFolderView* folder, int side, bool shown)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(folder->FindView(
			side == 0 ? "left_find_field" : "right_find_field"));
		BView* row = folder->FindView(
			side == 0 ? "left_find_row" : "right_find_row");
		BView* focus = fWindow->CurrentFocus();
		bool matches = field != NULL && row != NULL
			&& focus == field->TextView() && row->IsHidden() == !shown;
		fWindow->Unlock();
		return matches;
	}

	bool FolderSetFindText(MergeFolderView* folder, int side, const char* text)
	{
		if (!fWindow->Lock())
			return false;
		BTextControl* field = dynamic_cast<BTextControl*>(folder->FindView(
			side == 0 ? "left_find_field" : "right_find_field"));
		if (field != NULL)
			field->SetText(text);
		fWindow->Unlock();
		return field != NULL && fBarrier.Wait(fWindow);
	}

	bool FolderFindSelection(MergeFolderView* folder, int side,
		const char* expected)
	{
		if (!fWindow->Lock())
			return false;
		BOutlineListView* list = dynamic_cast<BOutlineListView*>(
			folder->FindView(side == 0 ? "left_content" : "right_content"));
		int32 index = list != NULL ? list->FullListCurrentSelection() : -1;
		BStringItem* item = list != NULL && index >= 0
			? dynamic_cast<BStringItem*>(list->FullListItemAt(index)) : NULL;
		bool matches = item != NULL && std::strcmp(item->Text(), expected) == 0;
		fWindow->Unlock();
		return matches;
	}

	bool FocusFolderList(MergeFolderView* folder, int side)
	{
		if (!fWindow->Lock())
			return false;
		BOutlineListView* list = dynamic_cast<BOutlineListView*>(
			folder->FindView(side == 0 ? "left_content" : "right_content"));
		if (list != NULL)
			list->MakeFocus();
		bool focused = list != NULL && fWindow->CurrentFocus() == list;
		fWindow->Unlock();
		return focused;
	}

	bool Expect(const char* left, const char* right)
	{
		if (!fWindow->Lock())
			return false;
		BTextView* a = Text(0);
		BTextView* b = Text(1);
		bool matches = a != NULL && b != NULL && strcmp(a->Text(), left) == 0
			&& strcmp(b->Text(), right) == 0;
		if (!matches && a != NULL && b != NULL)
			std::fprintf(stderr, "Unexpected result: left='%s', right='%s'\n",
				a->Text(), b->Text());
		fWindow->Unlock();
		return matches;
	}

private:
	BWindow* WaitForWindow(const char* title)
	{
		for (int attempt = 0; attempt < 100; attempt++) {
			for (int32 i = 0; i < be_app->CountWindows(); i++) {
				BWindow* window = be_app->WindowAt(i);
				if (window != NULL && window != fWindow && !window->IsHidden()
					&& std::strcmp(window->Title(), title) == 0) {
					return window;
				}
			}
			snooze(10000);
		}
		std::fprintf(stderr, "Window not found: %s\n", title);
		return NULL;
	}

	BTextView* Text(int side)
	{
		return dynamic_cast<BTextView*>(fCompare->FindView(side == 0
			? "left_file_content" : "right_file_content"));
	}

	MergeWindow* fWindow;
	MergeFileView* fCompare;
	Barrier fBarrier;
	ScrollMonitor fScrollMonitor;
};

bool
ClipboardSnapshot(std::string& snapshot)
{
	if (be_clipboard == NULL || !be_clipboard->Lock())
		return false;
	BMessage* data = be_clipboard->Data();
	bool success = data != NULL;
	if (success) {
		ssize_t size = data->FlattenedSize();
		snapshot.resize(size);
		success = data->Flatten(&snapshot[0], size) == B_OK;
	}
	be_clipboard->Unlock();
	return success;
}

class TemporaryFile {
public:
	TemporaryFile(const char* contents)
	{
		std::strcpy(fPath, "/tmp/mergify-save-test-XXXXXX");
		int fd = mkstemp(fPath);
		size_t length = std::strlen(contents);
		fCreated = fd >= 0;
		fReady = fd >= 0 && write(fd, contents, length) == (ssize_t)length;
		if (fd >= 0)
			close(fd);
	}

	~TemporaryFile()
	{
		if (fCreated)
			unlink(fPath);
	}

	const char* Path() const { return fPath; }
	bool Ready() const { return fReady; }

	bool Equals(const char* expected) const
	{
		BFile file(fPath, B_READ_ONLY);
		if (file.InitCheck() != B_OK)
			return false;
		char buffer[256];
		ssize_t bytes = file.Read(buffer, sizeof(buffer));
		return bytes >= 0 && (size_t)bytes == std::strlen(expected)
			&& std::memcmp(buffer, expected, bytes) == 0;
	}

private:
	char fPath[64];
	bool fCreated;
	bool fReady;
};

#ifdef _WIN32
// MinGW has no mkdtemp() and its mkdir() takes no mode. Make the folder with
// mkstemp() first, which gives a unique name, then replace the file with a
// directory.
static bool
MakeTemporaryDirectory(char* path)
{
	int fd = mkstemp(path);
	if (fd < 0)
		return false;
	close(fd);
	unlink(path);
	return _mkdir(path) == 0;
}

static bool
MakeDirectory(const char* path)
{
	return _mkdir(path) == 0;
}
#else
static bool
MakeTemporaryDirectory(char* path)
{
	return mkdtemp(path) != NULL;
}

static bool
MakeDirectory(const char* path)
{
	return mkdir(path, 0700) == 0;
}
#endif

class TemporaryFolder {
public:
	TemporaryFolder()
	{
		std::strcpy(fPath, "/tmp/mergify-navigation-XXXXXX");
		fReady = MakeTemporaryDirectory(fPath);
	}

	~TemporaryFolder()
	{
		for (auto it = fFiles.rbegin(); it != fFiles.rend(); ++it)
			unlink(it->c_str());
		for (auto it = fDirectories.rbegin(); it != fDirectories.rend(); ++it)
			rmdir(it->c_str());
		if (fReady)
			rmdir(fPath);
	}

	bool Ready() const { return fReady; }
	const char* Path() const { return fPath; }

	bool AddDirectory(const char* name)
	{
		std::string path = std::string(fPath) + "/" + name;
		if (!fReady || !MakeDirectory(path.c_str()))
			return false;
		fDirectories.push_back(path);
		return true;
	}

	bool AddFile(const char* name, const char* text)
	{
		if (!fReady)
			return false;
		std::string path = std::string(fPath) + "/" + name;
		int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
		if (fd < 0)
			return false;
		fFiles.push_back(path);
		size_t length = std::strlen(text);
		bool success = write(fd, text, length) == (ssize_t)length;
		return close(fd) == 0 && success;
	}

private:
	char fPath[64];
	bool fReady;
	std::vector<std::string> fFiles;
	std::vector<std::string> fDirectories;
};

} // namespace

#define CHECK(expression) \
	do { \
		if (!(expression)) { \
			std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expression); \
			return 1; \
		} \
	} while (false)

static int
RunTests()
{
	std::string clipboardBefore, clipboardAfter;
	Test test;
	// Snapshot after the first window exists: on X11, reading the system
	// clipboard needs a window to receive the selection reply.
	CHECK(ClipboardSnapshot(clipboardBefore));
	CHECK(test.ToolbarAction(NEW_FILE_COMPARISON, false));
	CHECK(test.ToolbarAction(NEW_FOLDER_COMPARISON, true));
	CHECK(test.SetTexts("same\nold\nend\n", "same\nnew\nend\n"));
	Test::Geometry initialGeometry;
	CHECK(test.GetGeometry(initialGeometry));
	CHECK(std::fabs(initialGeometry.split - initialGeometry.links) <= 2.0f);
	CHECK(test.CompactLayout());
	CHECK(test.DragSplitter(-120));
	CHECK(test.DragSplitter(240));
	CHECK(test.DragSplitter(-90, false, 3));
	CHECK(test.DragSplitter(-3000, true));
	CHECK(test.DragSplitter(3000, true));
	CHECK(test.DragSplitter(-150));
	CHECK(test.ResizeWindow(120));
	CHECK(test.CompactLayout());
	CHECK(test.Click(0, 5, B_SECONDARY_MOUSE_BUTTON));
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.Click(0, 5, B_PRIMARY_MOUSE_BUTTON, true));
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.Click(0, 5));
	CHECK(test.Expect("same\nold\nend\n", "same\nold\nend\n"));
	CHECK(test.Focused(1));
	CHECK(test.MergeUndoState(1, false));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.MergeUndoState(1, true));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nold\nend\n", "same\nold\nend\n"));
	CHECK(test.MergeUndoState(1, false));
	CHECK(test.Undo());
	CHECK(test.Type(1, "typed"));
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\ntyped"));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\ntyped"));
	CHECK(test.SetTexts("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.Focus(1));
	CHECK(test.Click(1, 5));
	CHECK(test.Expect("same\nnew\nend\n", "same\nnew\nend\n"));
	CHECK(test.Focused(0));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nold\nend\n", "same\nnew\nend\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("same\nnew\nend\n", "same\nnew\nend\n"));
	CHECK(test.SetTexts("a\nextra\nb\n", "a\nb\n"));
	CHECK(test.Click(0, 2));
	CHECK(test.Expect("a\nextra\nb\n", "a\nextra\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nextra\nb\n", "a\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nextra\nb\n", "a\nextra\nb\n"));
	CHECK(test.SetTexts("a\nextra\nb\n", "a\nb\n"));
	CHECK(test.Click(1, 2));
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nextra\nb\n", "a\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.SetTexts("a\nb\n", "a\nextra\nb\n"));
	CHECK(test.Click(1, 2));
	CHECK(test.Expect("a\nextra\nb\n", "a\nextra\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nb\n", "a\nextra\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nextra\nb\n", "a\nextra\nb\n"));
	CHECK(test.SetTexts("a\nb\n", "a\nextra\nb\n"));
	CHECK(test.Click(0, 2));
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nb\n", "a\nextra\nb\n"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.Type(1, "typed"));
	CHECK(test.Expect("a\nb\n", "a\nb\ntyped"));
	CHECK(test.Undo());
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.SetTexts("", "first\n"));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("first\n", "first\n"));
	CHECK(test.SetTexts("first\n", ""));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("", ""));
	CHECK(test.SetTexts("a", "a\n"));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("a\n", "a\n"));
	CHECK(test.SetTexts("a\n", "a"));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("a", "a"));
	CHECK(test.SetTexts("a", "a\nb\n"));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("a\nb\n", "a\nb\n"));
	CHECK(test.SetTexts("a\n", "a\nb\n"));
	CHECK(test.Click(0, 2));
	CHECK(test.Expect("a\n", "a\n"));
	CHECK(test.SetTexts("", "\n"));
	CHECK(test.Click(1, 0));
	CHECK(test.Expect("\n", "\n"));
	CHECK(test.SetTexts("a\r\nold\r\nz\r\n", "a\nnew\nz\n"));
	CHECK(test.Click(0, 3));
	CHECK(test.Expect("a\r\nold\r\nz\r\n", "a\nold\r\nz\n"));
	CHECK(test.SetTexts("a\none\nmiddle\ntwo\nz\n",
		"a\nONE\nmiddle\nTWO\nz\n"));
	CHECK(test.Click(0, 13));
	CHECK(test.Expect("a\none\nmiddle\ntwo\nz\n",
		"a\nONE\nmiddle\ntwo\nz\n"));
	std::string wideLine(400, 'w');
	std::string left = wideLine + "\n", right = wideLine + "\n";
	int32 leftOffset = 0, rightOffset = 0;
	for (int i = 0; i < 160; i++) {
		if (i == 100) {
			leftOffset = left.size();
			rightOffset = right.size();
			left += "old\n";
			right += "new\nextra\n";
		} else {
			left += std::to_string(i) + "\n";
			right += std::to_string(i) + "\n";
		}
	}
	CHECK(test.SetTexts(left.c_str(), right.c_str()));
	CHECK(test.ScrollTo(0, leftOffset));
	CHECK(test.ScrollVerticalBar(0, 20));
	CHECK(test.ScrollHorizontally(0, 200));
	CHECK(test.MonitorScroll(true));
	CHECK(test.DragSplitter(-100, false, 4));
	CHECK(test.MonitorScroll(false));
	CHECK(test.CheckHorizontalClamp());
	CHECK(test.Click(0, leftOffset));
	CHECK(test.Expect(left.c_str(), left.c_str()));
	CHECK(test.SetTexts(left.c_str(), right.c_str()));
	CHECK(test.ScrollTo(1, rightOffset));
	CHECK(test.ScrollVerticalBar(1, 20));
	CHECK(test.ScrollHorizontally(1, 200));
	CHECK(test.MonitorScroll(true));
	CHECK(test.DragSplitter(100, false, 4));
	CHECK(test.MonitorScroll(false));
	CHECK(test.Click(1, rightOffset));
	CHECK(test.Expect(right.c_str(), right.c_str()));

	std::string unevenLeft = wideLine + "\n", unevenRight = wideLine + "\n";
	int32 unevenOffset = 0;
	for (int i = 0; i < 180; i++) {
		if (i == 50) {
			for (int extra = 0; extra < 20; extra++)
				unevenRight += "extra line\n";
		}
		if (i == 140)
			unevenOffset = unevenLeft.size();
		std::string line = std::to_string(i) + "\n";
		unevenLeft += line;
		unevenRight += line;
	}
	CHECK(test.SetTexts(unevenLeft.c_str(), unevenRight.c_str()));
	CHECK(test.ScrollTo(0, unevenOffset));
	Test::Geometry unevenGeometry;
	CHECK(test.GetGeometry(unevenGeometry));
	CHECK(std::fabs(unevenGeometry.leftScroll - unevenGeometry.rightScroll) > 200);
	CHECK(test.MonitorScroll(true));
	CHECK(test.DragSplitter(-80, false, 4));
	CHECK(test.MonitorScroll(false));
	CHECK(test.ScrollVerticalBar(1, -60));

	Test::Geometry beforeLongLine, afterLongLine;
	CHECK(test.GetGeometry(beforeLongLine));
	std::string longLine(400, 'x');
	std::string longLeft = longLine + "\nold\n";
	std::string longRight = longLine + "\nnew\n";
	CHECK(test.SetTexts(longLeft.c_str(), longRight.c_str()));
	CHECK(test.GetGeometry(afterLongLine));
	CHECK(std::fabs(afterLongLine.leftOuter - beforeLongLine.leftOuter) <= 1.0f);
	CHECK(std::fabs(afterLongLine.rightOuter - beforeLongLine.rightOuter) <= 1.0f);
	CHECK(test.DragSplitter(80));
	CHECK(test.Click(0, longLine.size() + 1));
	CHECK(test.Expect(longLeft.c_str(), longLeft.c_str()));

	char path[] = "/tmp/mergify-undo-test-XXXXXX";
	int fd = mkstemp(path);
	CHECK(fd >= 0);
	const char loaded[] = "loaded\n";
	bool written = write(fd, loaded, sizeof(loaded) - 1) == sizeof(loaded) - 1;
	close(fd);
	bool reloaded = written && test.Reload(path);
	unlink(path);
	CHECK(reloaded);
	CHECK(test.Expect("loaded\n", ""));
	CHECK(test.Focus(0));
	CHECK(test.Undo());
	CHECK(test.Expect("loaded\n", ""));

	TemporaryFile leftFile("left original\n");
	TemporaryFile rightFile("right original\n");
	CHECK(leftFile.Ready() && rightFile.Ready());
	CHECK(test.LoadPair(leftFile.Path(), rightFile.Path()));
	CHECK(test.Focus(0));
	CHECK(test.SaveState(false, false));
	CHECK(test.Click(0, 0));
	CHECK(test.SaveState(true, true));
	CHECK(test.Undo());
	CHECK(test.SaveState(false, false));
	CHECK(test.Focus(0));
	CHECK(test.Type(0, "x"));
	CHECK(test.SaveState(true, true));
	CHECK(test.Undo());
	CHECK(test.SaveState(false, false));
	CHECK(test.Undo());
	CHECK(test.SaveState(true, true));
	CHECK(test.Type(1, "y"));
	CHECK(test.SaveState(true, true));
	CHECK(test.SelectTab(0));
	CHECK(test.SaveState(false, true));
	CHECK(test.SelectTab(3));
	CHECK(test.SaveState(false, true));
	CHECK(test.SelectTab(2));
	CHECK(test.SaveState(false, true));
	CHECK(test.SelectTab(1));
	CHECK(test.Focus(0));
	CHECK(test.SaveState(true, true));
	CHECK(test.ChangePathField(0, rightFile.Path()));
	CHECK(test.Save(true));
	CHECK(leftFile.Equals("left original\nx"));
	CHECK(rightFile.Equals("right original\n"));
	CHECK(test.SaveState(false, true));
	CHECK(test.Focus(1));
	CHECK(test.SaveState(true, true));
	CHECK(test.Save(false));
	CHECK(rightFile.Equals("right original\ny"));
	CHECK(test.SaveState(false, false));
	CHECK(test.ReplaceText(1, ""));
	CHECK(test.SaveState(true, true));
	CHECK(test.Save(true));
	CHECK(rightFile.Equals(""));
	CHECK(test.SaveState(false, false));
	CHECK(test.Focus(0));
	CHECK(test.Undo());
	CHECK(test.SaveState(true, true));
	CHECK(test.Save(false));
	CHECK(leftFile.Equals("left original\n"));
	CHECK(test.SaveState(false, false));
	CHECK(test.LoadPair(leftFile.Path(), ""));
	CHECK(test.Type(1, "no path"));
	CHECK(test.SaveState(true, true));
	CHECK(test.SaveFails());
	CHECK(test.SaveState(true, true));
	CHECK(test.Focus(0));
	CHECK(test.Type(0, "missing"));
	CHECK(unlink(leftFile.Path()) == 0);
	CHECK(test.SaveFails());
	CHECK(test.SaveState(true, true));
	CHECK(ClipboardSnapshot(clipboardAfter));
	CHECK(clipboardBefore == clipboardAfter);
	return 0;
}

static int
RunNavigationTests()
{
	Test test;
	CHECK(test.SelectTab(0));
	CHECK(test.NavigationState(false, false));
	CHECK(test.SelectTab(1));
	CHECK(test.NavigationState(true, false));

	std::string left = "same\nleft1\n";
	std::string right = "same\nright1\n";
	for (int i = 0; i < 100; i++) {
		std::string line = "shared " + std::to_string(i) + "\n";
		left += line;
		right += line;
	}
	int32 second = left.size();
	left += "left2\nend\n";
	right += "right2\nend\n";
	CHECK(test.SetTexts(left.c_str(), right.c_str()));
	CHECK(test.NavigationState(true, true));
	CHECK(test.InputWithTooltip());
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, 5));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, second));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, 5));
	CHECK(test.Navigate(PREV_CHANGE));
	CHECK(test.CaretAt(0, second));

	left.clear();
	right.clear();
	for (int i = 0; i < 80; i++) {
		std::string line = "before " + std::to_string(i) + "\n";
		left += line;
		right += line;
	}
	int32 middle = left.size();
	left += "left difference\n";
	right += "right difference\n";
	for (int i = 0; i < 80; i++) {
		std::string line = "after " + std::to_string(i) + "\n";
		left += line;
		right += line;
	}
	CHECK(test.SetTexts(left.c_str(), right.c_str()));
	CHECK(test.SetCaret(0, 0));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, middle));
	CHECK(test.CaretCentered(0, middle));
	CHECK(test.SetCaret(1, 0));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(1, middle));
	CHECK(test.CaretCentered(1, middle));

	CHECK(test.SetTexts("a\nb\nc\n", "a\nextra\nb\nextra2\nc\n"));
	CHECK(test.SetCaret(0, 0));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, 2));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(0, 4));
	CHECK(test.Navigate(PREV_CHANGE));
	CHECK(test.CaretAt(0, 2));
	CHECK(test.SetCaret(1, 0));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(1, 2));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.CaretAt(1, 10));

	CHECK(test.SetTexts("identical\n", "identical\n"));
	CHECK(test.NavigationState(true, false));
	CHECK(test.DirectNavigation(NEXT_CHANGE));
	CHECK(test.DirectNavigation(PREV_CHANGE));
	CHECK(test.SetTexts("a b\n", "a  b\n"));
	CHECK(test.NavigationState(true, true));
	CHECK(test.SelectTab(0));
	CHECK(test.ToggleWhitespace());
	CHECK(test.SelectTab(1));
	CHECK(test.NavigationState(true, false));
	CHECK(test.ToggleWhitespace());
	CHECK(test.NavigationState(true, true));

	TemporaryFolder leftFolder;
	TemporaryFolder rightFolder;
	CHECK(leftFolder.Ready() && rightFolder.Ready());
	CHECK(leftFolder.AddDirectory("dir") && rightFolder.AddDirectory("dir"));
	CHECK(leftFolder.AddDirectory("empty"));
	CHECK(leftFolder.AddFile("alpha", "left") && rightFolder.AddFile("alpha", "right"));
	CHECK(leftFolder.AddFile("dir/beta", "old")
		&& rightFolder.AddFile("dir/beta", "new"));
	CHECK(leftFolder.AddFile("equal", "same")
		&& rightFolder.AddFile("equal", "same"));
	CHECK(rightFolder.AddFile("zeta", "added"));
	MergeFolderView* folder = test.NewFolder();
	CHECK(folder != NULL);
	CHECK(test.NavigationState(true, false));
	CHECK(test.LoadFolders(folder, leftFolder.Path(), rightFolder.Path()));
	CHECK(test.NavigationState(true, true));
	CHECK(test.SelectFolderItem(folder, 1, "dir", true));
	CHECK(test.Navigate(PREV_CHANGE));
	CHECK(test.FolderSelection(folder, "alpha"));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.FolderSelection(folder, "beta"));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.FolderSelection(folder, "zeta"));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.FolderSelection(folder, "alpha"));
	CHECK(test.Navigate(PREV_CHANGE));
	CHECK(test.FolderSelection(folder, "zeta"));
	CHECK(test.SelectFolderItem(folder, 1, "equal"));
	CHECK(test.FolderSelection(folder, "equal"));
	CHECK(test.Navigate(NEXT_CHANGE));
	CHECK(test.FolderSelection(folder, "zeta"));
	CHECK(test.LoadFolders(folder, leftFolder.Path(), leftFolder.Path()));
	CHECK(test.NavigationState(true, false));
	CHECK(test.DirectNavigation(NEXT_CHANGE));
	CHECK(test.DirectNavigation(PREV_CHANGE));
	CHECK(test.SelectTab(0));
	CHECK(test.NavigationState(false, false));
	return 0;
}

static int
RunFindTests()
{
	Test test;
	CHECK(test.SelectTab(1));
	CHECK(test.SetTexts("Alpha beta\nbeta gamma\nALPHA\n",
		"beta one\nBeta two\n"));
	CHECK(test.FindRowsHidden(true));

	CHECK(test.SetCaret(0, 0));
	CHECK(test.InvokeFind());
	CHECK(test.FindFocus(0, true));
	CHECK(test.FindRowsHidden(false));
	CHECK(test.SetFindText(0, "beta"));
	CHECK(test.FindSelection(0, 6, 10));
	CHECK(test.InvokeFindButton(0, true));
	CHECK(test.FindSelection(0, 11, 15));
	CHECK(test.InvokeFindButton(0, true));
	CHECK(test.FindSelection(0, 6, 10));
	CHECK(test.InvokeFindButton(0, false));
	CHECK(test.FindSelection(0, 11, 15));
	CHECK(test.WheelFind(0, 1.0f));
	CHECK(test.FindSelection(0, 6, 10));
	CHECK(test.WheelFind(0, -1.0f));
	CHECK(test.FindSelection(0, 11, 15));
	CHECK(test.FindFocus(0, true));
	CHECK(test.SetCaret(0, 0));
	CHECK(test.FindRowsHidden(true));

	CHECK(test.SetCaret(1, 0));
	CHECK(test.InvokeFind());
	CHECK(test.FindFocus(1, true));
	CHECK(test.FindRowsHidden(false));
	CHECK(test.SetFindText(1, "BETA"));
	CHECK(test.FindSelection(1, 0, 4));
	CHECK(test.InvokeFindButton(1, true));
	CHECK(test.FindSelection(1, 9, 13));
	CHECK(test.InvokeFindButton(1, false));
	CHECK(test.FindSelection(1, 0, 4));
	CHECK(test.FindFocus(1, true));
	CHECK(test.SetCaret(1, 0));
	CHECK(test.FindRowsHidden(true));

	TemporaryFolder leftFolder;
	TemporaryFolder rightFolder;
	CHECK(leftFolder.Ready() && rightFolder.Ready());
	CHECK(leftFolder.AddFile("alpha", "left")
		&& rightFolder.AddFile("alpha", "right"));
	MergeFolderView* folder = test.NewFolder();
	CHECK(folder != NULL);
	CHECK(test.LoadFolders(folder, leftFolder.Path(), rightFolder.Path()));
	CHECK(test.FolderFindRowsHidden(folder, true));
	CHECK(test.FocusFolderList(folder, 1));
	CHECK(test.InvokeFind());
	CHECK(test.FolderFindFocus(folder, 1, true));
	CHECK(test.FolderFindRowsHidden(folder, false));
	CHECK(test.FolderSetFindText(folder, 1, "alpha"));
	CHECK(test.FolderFindSelection(folder, 1, "alpha"));
	CHECK(test.FocusFolderList(folder, 0));
	CHECK(test.FolderFindRowsHidden(folder, true));
	return 0;
}

static int
RunCloseTests()
{
	Test test;
	{
		CHECK(test.RequestClose(true));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
	}

	{
		TemporaryFile left("left\n");
		TemporaryFile right("right\n");
		CHECK(left.Ready() && right.Ready());
		CHECK(test.NewComparison());
		CHECK(test.LoadPair(left.Path(), right.Path()));
		CHECK(test.Type(0, "L"));
		CHECK(test.Type(1, "R"));
		CHECK(test.RequestClose(true));
		CHECK(test.Type(0, "blocked"));
		CHECK(test.Expect("left\nL", "right\nR"));
		CHECK(test.RespondToClose("close_cancel", true, true, true, true,
			left.Path(), right.Path()));
		CHECK(test.DialogClosed());
		CHECK(test.ComparisonOpen(true));
		CHECK(test.Expect("left\nL", "right\nR"));
		CHECK(left.Equals("left\n") && right.Equals("right\n"));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_save", true, true, true, false));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
		CHECK(left.Equals("left\nL") && right.Equals("right\n"));
	}

	{
		TemporaryFile left("left\n");
		TemporaryFile right("right\n");
		CHECK(left.Ready() && right.Ready());
		CHECK(test.NewComparison());
		CHECK(test.LoadPair(left.Path(), right.Path()));
		CHECK(test.Type(0, "L"));
		CHECK(test.Type(1, "R"));
		CHECK(test.SelectTab(0));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_save", true, true));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
		CHECK(left.Equals("left\nL") && right.Equals("right\nR"));
	}

	{
		TemporaryFile left("left\n");
		TemporaryFile right("right\n");
		CHECK(left.Ready() && right.Ready());
		CHECK(test.NewComparison());
		CHECK(test.LoadPair(left.Path(), right.Path()));
		CHECK(test.Type(0, "L"));
		CHECK(test.Type(1, "R"));
		CHECK(unlink(right.Path()) == 0);
		CHECK(test.SelectTab(0));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_save", true, true));
		CHECK(test.DismissSaveError());
		CHECK(test.DialogClosed());
		CHECK(test.ComparisonOpen(true));
		CHECK(left.Equals("left\nL"));
		CHECK(test.SelectTab(1));
		CHECK(test.SaveState(true, true));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_discard", false, true));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
	}

	{
		TemporaryFile file("same\n");
		CHECK(file.Ready());
		CHECK(test.NewComparison());
		CHECK(test.LoadPair(file.Path(), file.Path()));
		CHECK(test.Type(0, "L"));
		CHECK(test.Type(1, "R"));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_save", true, true));
		CHECK(test.DismissSaveError());
		CHECK(test.DialogClosed());
		CHECK(test.ComparisonOpen(true));
		CHECK(file.Equals("same\n"));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_discard", true, true));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
		CHECK(file.Equals("same\n"));
	}

	{
		TemporaryFile file("left\n");
		CHECK(file.Ready());
		CHECK(test.NewComparison());
		CHECK(test.LoadPair(file.Path(), ""));
		CHECK(test.Type(1, "no path"));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_save", false, true));
		CHECK(test.DismissSaveError());
		CHECK(test.DialogClosed());
		CHECK(test.ComparisonOpen(true));
		CHECK(test.SaveState(true, true));
		CHECK(test.RequestClose());
		CHECK(test.RespondToClose("close_discard", false, true));
		CHECK(test.ComparisonOpen(false));
		CHECK(test.DialogClosed());
		CHECK(file.Equals("left\n"));
	}

	return 0;
}

int
main()
{
	if (std::getenv("MERGIFY_GUI_TEST") == NULL)
		return 77;
	BApplication app("application/x-vnd.Cosmoe-MergifyTest");
	CHECK(app.InitCheck() == B_OK);
#ifdef __HAIKU__
	BBitmap icon(BRect(0, 0, 15, 15), 0, B_RGBA32);
	CHECK(icon.InitCheck() == B_OK);
	CHECK(GetAppIcon("file_icon", B_MINI_ICON, &icon) == B_OK);
	CHECK(GetAppIcon("missing-test-icon", B_MINI_ICON, &icon) == B_ENTRY_NOT_FOUND);
#endif
	int result = RunTests();
	if (result == 0)
		result = RunNavigationTests();
	if (result == 0)
		result = RunFindTests();
	if (result == 0)
		result = RunCloseTests();
	CHECK(app.PostMessage(B_QUIT_REQUESTED) == B_OK);
	app.Run();
	return result;
}
