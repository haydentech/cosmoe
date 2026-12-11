#include "mergefile.h"
#include "mergefolder.h"
#include "mergewindow.h"

#include <Application.h>
#include <Button.h>
#include <Clipboard.h>
#include <Message.h>
#include <MessageFilter.h>
#include <OS.h>
#include <ScrollBar.h>
#include <SplitView.h>
#include <TabView.h>
#include <TextView.h>
#include <Window.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

namespace {

const uint32 kBarrier = 'test';

class Barrier : public BHandler {
public:
	Barrier() : BHandler("test barrier"), fSem(create_sem(0, "test barrier")) {}
	~Barrier() { delete_sem(fSem); }

	void MessageReceived(BMessage* message) override
	{
		if (message->what == kBarrier)
			release_sem(fSem);
		else
			BHandler::MessageReceived(message);
	}

	bool Wait(BWindow* window)
	{
		return fSem >= 0 && window->PostMessage(kBarrier, this) == B_OK
			&& acquire_sem_etc(fSem, 1, B_RELATIVE_TIMEOUT, 5000000) == B_OK;
	}

private:
	sem_id fSem;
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
		if (!fWindow->Lock())
			return false;
		fCompare->LoadFiles(path, "");
		fWindow->Unlock();
		return fBarrier.Wait(fWindow) && fBarrier.Wait(fWindow);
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
		bool compact = std::fabs(geometry.leftMargin) <= 1.0f
			&& std::fabs(geometry.rightMargin) <= 1.0f
			&& std::fabs(geometry.leftGap) <= 1.0f
			&& std::fabs(geometry.rightGap) <= 1.0f
			&& std::fabs(geometry.bottomMargins[0]) <= 1.0f
			&& std::fabs(geometry.bottomMargins[1]) <= 1.0f
			&& std::fabs(geometry.bottomMargins[2]) <= 1.0f;
		if (!compact) {
			std::fprintf(stderr, "Comparison margins %.1f/%.1f, gaps %.1f/%.1f, "
				"bottom margins %.1f/%.1f/%.1f\n",
				geometry.leftMargin, geometry.rightMargin, geometry.leftGap,
				geometry.rightGap, geometry.bottomMargins[0],
				geometry.bottomMargins[1], geometry.bottomMargins[2]);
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
	CHECK(ClipboardSnapshot(clipboardBefore));
	Test test;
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
	CHECK(ClipboardSnapshot(clipboardAfter));
	CHECK(clipboardBefore == clipboardAfter);
	return 0;
}

int
main()
{
	if (std::getenv("MERGIFY_GUI_TEST") == NULL)
		return 77;
	BApplication app("application/x-vnd.Cosmoe-MergifyTest");
	CHECK(app.InitCheck() == B_OK);
	int result = RunTests();
	CHECK(app.PostMessage(B_QUIT_REQUESTED) == B_OK);
	app.Run();
	return result;
}
