#include "mergefile.h"

#include "IconTab.h"
#include "IconTabView.h"
#include "VectorImageButton.h"

#include <algorithm>
#include <errno.h>
#include <new>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <Entry.h>
#include <File.h>
#include <FilePanel.h>
#include <GroupLayout.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <Message.h>
#include <MessageFilter.h>
#include <Messenger.h>
#include <Path.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <SplitView.h>
#include <String.h>
#include <TextControl.h>
#include <TextView.h>


namespace {

const uint32 BROWSE_LEFT_FILE = 'BrLf';
const uint32 BROWSE_RIGHT_FILE = 'BrRt';
const uint32 SELECT_LEFT_FILE = 'SlLF';
const uint32 SELECT_RIGHT_FILE = 'SlRF';
const uint32 LOAD_FILE = 'LdFl';


class SynchronizedTextView : public BTextView {
public:
	SynchronizedTextView(const char* name)
		:
		BTextView(name),
		fOther(NULL),
		fSyncing(false)
	{
		MakeEditable(false);
		MakeSelectable(true);
		SetWordWrap(false);
	}

	void SetOther(SynchronizedTextView* other)
	{
		fOther = other;
	}

	void ScrollTo(BPoint where) override
	{
		BTextView::ScrollTo(where);
		if (fOther == NULL || fSyncing || fOther->fSyncing)
			return;

		BPoint position = Bounds().LeftTop();
		const orientation orientations[] = {B_HORIZONTAL, B_VERTICAL};
		for (int32 i = 0; i < 2; i++) {
			orientation direction = orientations[i];
			BScrollBar* bar = fOther->ScrollBar(direction);
			if (bar == NULL)
				continue;

			float minimum;
			float maximum;
			bar->GetRange(&minimum, &maximum);
			float value = direction == B_HORIZONTAL
				? position.x : position.y;
			fSyncing = true;
			bar->SetValue(std::max(minimum, std::min(value, maximum)));
			fSyncing = false;
		}
	}

private:
	SynchronizedTextView* fOther;
	bool fSyncing;
};


class EnterKeyMessageFilter : public BMessageFilter {
public:
	EnterKeyMessageFilter(uint32 messageWhat, BHandler* target)
		:
		BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_KEY_DOWN),
		fMessageWhat(messageWhat),
		fTarget(target)
	{
	}

	filter_result Filter(BMessage* message, BHandler** target) override
	{
		(void)target;
		int32 rawChar;
		const char* bytes;
		bool isEnter = message->FindInt32("raw_char", &rawChar) == B_OK
			&& rawChar == B_ENTER;
		if (!isEnter && message->FindString("bytes", &bytes) == B_OK)
			isEnter = bytes[0] == B_ENTER;
		if (!isEnter)
			return B_DISPATCH_MESSAGE;

		BLooper* looper = Looper();
		if (looper == NULL) {
			fprintf(stderr, "Enter key filter has no looper\n");
			return B_DISPATCH_MESSAGE;
		}
		status_t status = looper->PostMessage(fMessageWhat, fTarget);
		if (status != B_OK) {
			fprintf(stderr, "Unable to post file load request: %d\n", status);
		}
		return B_DISPATCH_MESSAGE;
	}

private:
	uint32 fMessageWhat;
	BHandler* fTarget;
};


status_t
LoadFileContents(const char* path, BString* contents)
{
	BFile file(path, B_READ_ONLY);
	status_t status = file.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to open file '%s': %d\n", path, status);
		return status;
	}

	char buffer[64 * 1024];
	while (true) {
		ssize_t bytesRead = file.Read(buffer, sizeof(buffer));
		if (bytesRead < 0) {
			fprintf(stderr, "Unable to read file '%s': %s\n", path,
				strerror(errno));
			return B_ERROR;
		}
		if (bytesRead == 0)
			break;
		if (contents->Length() > INT32_MAX - bytesRead)
			return B_BAD_VALUE;

		contents->Append(buffer, bytesRead);
	}

	return B_OK;
}

} // namespace


MergeFileView::MergeFileView(const char* name)
	:
	BView(name, B_WILL_DRAW | B_SUPPORTS_LAYOUT),
	fFileFields{NULL, NULL},
	fFileButtons{NULL, NULL},
	fFilePanels{NULL, NULL},
	fTextViews{NULL, NULL}
{
	SetResizingMode(B_FOLLOW_ALL);
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	SetLayout(new BGroupLayout(B_VERTICAL, B_USE_DEFAULT_SPACING));

	fFilePanels[0] = new(std::nothrow) BFilePanel(B_OPEN_PANEL, NULL, NULL,
		B_FILE_NODE, false);
	fFilePanels[1] = new(std::nothrow) BFilePanel(B_OPEN_PANEL, NULL, NULL,
		B_FILE_NODE, false);
	if (fFilePanels[0] == NULL || fFilePanels[1] == NULL)
		fprintf(stderr, "Unable to allocate file selection panels\n");

	if (fFilePanels[0] != NULL) {
		BMessage message(SELECT_LEFT_FILE);
		fFilePanels[0]->SetMessage(&message);
	}
	if (fFilePanels[1] != NULL) {
		BMessage message(SELECT_RIGHT_FILE);
		fFilePanels[1]->SetMessage(&message);
	}

	SynchronizedTextView* textViews[2] = {NULL, NULL};
	auto createFilePane = [this, &textViews](const char* paneName,
		const char* fieldName, const char* buttonName,
		const char* contentName, uint32 browseMessage, int32 side) -> BView* {
		BGroupView* pane = new BGroupView(paneName, B_VERTICAL,
			B_USE_DEFAULT_SPACING);
		pane->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);

		BTextControl* fileField = new BTextControl(fieldName, "File:", "",
			NULL);
		fFileFields[side] = fileField;
		fileField->TextView()->AddFilter(
			new EnterKeyMessageFilter(LOAD_FILE, this));

		BVectorImageButton* fileButton = new BVectorImageButton(
			"folder_icon", BSize(16, 16), new BMessage(browseMessage));
		fileButton->SetName(buttonName);
		fFileButtons[side] = fileButton;
		status_t status = fileButton->InitCheck();
		if (status != B_OK) {
			fprintf(stderr, "Failed to load document icon for %s: %d\n",
				buttonName, status);
		}

		BGroupView* fileRow = new BGroupView(B_HORIZONTAL,
			B_USE_DEFAULT_SPACING);
		BLayoutBuilder::Group<>(fileRow, B_HORIZONTAL, B_USE_DEFAULT_SPACING)
			.Add(fileField, 1.0f)
			.Add(fileButton, 0.0f);

		SynchronizedTextView* textView
			= new SynchronizedTextView(contentName);
		textView->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		fTextViews[side] = textView;
		textViews[side] = textView;

		BString scrollName(paneName);
		scrollName << "_content_scroll";
		BScrollView* contentArea = new BScrollView(scrollName.String(),
			textView, 0, true, true, B_NO_BORDER);
		contentArea->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
		BLayoutBuilder::Group<>(pane, B_VERTICAL, B_USE_DEFAULT_SPACING)
			.Add(fileRow, 0.0f)
			.Add(contentArea, 1.0f);
		return pane;
	};

	BView* leftPane = createFilePane("left_file_pane", "left_file_field",
		"left_file_button", "left_file_content", BROWSE_LEFT_FILE, 0);
	BView* rightPane = createFilePane("right_file_pane", "right_file_field",
		"right_file_button", "right_file_content", BROWSE_RIGHT_FILE, 1);
	textViews[0]->SetOther(textViews[1]);
	textViews[1]->SetOther(textViews[0]);

	BSplitView* horizontalSplit = new BSplitView(B_HORIZONTAL,
		B_USE_DEFAULT_SPACING);
	BLayoutBuilder::Split<>(horizontalSplit)
		.Add(leftPane)
		.Add(rightPane);

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
		.SetInsets(B_USE_WINDOW_SPACING, B_USE_WINDOW_SPACING,
			B_USE_WINDOW_SPACING, B_USE_WINDOW_SPACING)
		.Add(horizontalSplit);
}


MergeFileView::~MergeFileView()
{
	for (int32 side = 0; side < 2; side++)
		delete fFilePanels[side];
}


void
MergeFileView::AttachedToWindow()
{
	BView::AttachedToWindow();
	BMessenger target(this);
	for (int32 side = 0; side < 2; side++) {
		if (fFilePanels[side] != NULL)
			fFilePanels[side]->SetTarget(target);
		if (fFileButtons[side] != NULL) {
			status_t status = fFileButtons[side]->SetTarget(target);
			if (status != B_OK) {
				fprintf(stderr, "Unable to target file browse button: %d\n",
					status);
			}
		}
	}
}


void
MergeFileView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case BROWSE_LEFT_FILE:
			if (fFilePanels[0] != NULL)
				fFilePanels[0]->Show();
			break;

		case BROWSE_RIGHT_FILE:
			if (fFilePanels[1] != NULL)
				fFilePanels[1]->Show();
			break;

		case LOAD_FILE:
			_LoadComparison();
			break;

		case SELECT_LEFT_FILE:
			_HandleFileSelection(message, true);
			break;

		case SELECT_RIGHT_FILE:
			_HandleFileSelection(message, false);
			break;

		default:
			BView::MessageReceived(message);
			break;
	}
}


void
MergeFileView::LoadFiles(const char* leftPath, const char* rightPath)
{
	fFileFields[0]->SetText(leftPath != NULL ? leftPath : "");
	fFileFields[1]->SetText(rightPath != NULL ? rightPath : "");

	BLooper* looper = Looper();
	if (looper == NULL) {
		fprintf(stderr, "Cannot load files before file comparison is attached\n");
		return;
	}

	status_t status = looper->PostMessage(LOAD_FILE, this);
	if (status != B_OK) {
		fprintf(stderr, "Unable to post initial file load request: %d\n",
			status);
	}
}


void
MergeFileView::_LoadComparison()
{
	BString contents[2];
	bool hasPath = false;
	for (int32 side = 0; side < 2; side++) {
		const char* path = fFileFields[side]->Text();
		if (path[0] == '\0')
			continue;

		hasPath = true;
		status_t status = LoadFileContents(path, &contents[side]);
		if (status != B_OK)
			return;
	}
	if (!hasPath) {
		fprintf(stderr, "Enter at least one file path to load\n");
		return;
	}

	for (int32 side = 0; side < 2; side++) {
		fTextViews[side]->SetText(contents[side].String(),
			contents[side].Length());
		fTextViews[side]->ScrollTo(B_ORIGIN);
	}
	_UpdateTabLabel();
}


void
MergeFileView::_UpdateTabLabel()
{
	const char* paths[2] = {fFileFields[0]->Text(), fFileFields[1]->Text()};
	BPath pathObjects[2];
	const char* leaves[2] = {"", ""};
	for (int32 side = 0; side < 2; side++) {
		if (paths[side][0] == '\0')
			continue;

		status_t status = pathObjects[side].SetTo(paths[side]);
		if (status != B_OK) {
			fprintf(stderr, "Unable to resolve comparison path '%s': %d\n",
				paths[side], status);
			return;
		}
		leaves[side] = pathObjects[side].Leaf();
		if (leaves[side][0] == '\0')
			leaves[side] = pathObjects[side].Path();
	}

	BView* parent = Parent();
	BView* tabViewParent = parent != NULL ? parent->Parent() : NULL;
	BTabView* tabView = dynamic_cast<BTabView*>(tabViewParent);
	if (tabView == NULL) {
		fprintf(stderr, "Unable to find file comparison tab view\n");
		return;
	}

	for (int32 i = 0; i < tabView->CountTabs(); i++) {
		if (tabView->ViewForTab(i) != this)
			continue;

		IconTab* tab = dynamic_cast<IconTab*>(tabView->TabAt(i));
		if (tab == NULL) {
			fprintf(stderr, "File comparison tab has an unexpected type\n");
			return;
		}
		BString label(leaves[0]);
		label << " : " << leaves[1];
		tab->SetLabel(label.String());
		return;
	}

	fprintf(stderr, "Unable to find tab for file comparison view\n");
}


void
MergeFileView::_HandleFileSelection(BMessage* message, bool leftSide)
{
	if (message == NULL) {
		fprintf(stderr, "File panel selection has no message\n");
		return;
	}

	type_code refsType;
	int32 refsCount;
	status_t status = message->GetInfo("refs", &refsType, &refsCount);
	if (status != B_OK || refsType != B_REF_TYPE || refsCount != 1) {
		fprintf(stderr, "File selection must contain exactly one ref"
			" (status %d, count %d)\n", status,
			status == B_OK ? refsCount : 0);
		return;
	}

	entry_ref ref;
	status = message->FindRef("refs", 0, &ref);
	if (status != B_OK) {
		fprintf(stderr, "Unable to read selected file ref: %d\n", status);
		return;
	}

	BEntry entry(&ref, true);
	status = entry.InitCheck();
	if (status != B_OK || !entry.IsFile()) {
		fprintf(stderr, "Selected entry is not a valid file: %d\n", status);
		return;
	}

	BPath path(&entry);
	status = path.InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Unable to resolve selected file path: %d\n", status);
		return;
	}

	int32 side = leftSide ? 0 : 1;
	fFileFields[side]->SetText(path.Path());
}
