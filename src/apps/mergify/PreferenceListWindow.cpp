#include "PreferenceListWindow.h"

#include <stdio.h>

#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <ColumnListView.h>
#include <ColumnTypes.h>
#include <ControlLook.h>
#include <Font.h>
#include <GroupLayout.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <MessageFilter.h>
#include <Resources.h>
#include <TextControl.h>
#include <TextView.h>
#include <ToolBar.h>
#include <View.h>

#include <new>


class PreferenceListListView;

namespace {

const int32 kActiveField = 0;
const int32 kNameField = 1;
const int32 kValueField = 2;

const float kRowHeight = 24.0f;
const float kCheckBoxSize = 16.0f;
const float kCellInset = 8.0f;

const uint32 kAddItem = 'PlAd';
const uint32 kRemoveItem = 'PlRm';
const uint32 kMoveItemUp = 'PlUp';
const uint32 kMoveItemDown = 'PlDn';
const uint32 kEditChanged = 'PlEd';
const uint32 kEditDone = 'PlDo';
const uint32 kFinishEdit = 'PlFe';
const uint32 kCancelEdit = 'PlCe';
const uint32 kListChanged = 'PlLc';
const uint32 kSelectionChanged = 'PlSl';


status_t
GetAppIcon(const char* iconName, icon_size which, BBitmap* icon)
{
#if !defined(__HAIKU__)
	return BIconUtils::GetAppIcon(iconName, which, icon);
#else
	if (icon == NULL || icon->InitCheck() < B_OK)
		return B_BAD_DATA;

	size_t size = 0;
	const uint8* rawIcon = (const uint8*)be_app->AppResources()->LoadResource(
		B_VECTOR_ICON_TYPE, iconName, &size);
	if (rawIcon != NULL
		&& BIconUtils::GetVectorIcon(rawIcon, size, icon) == B_OK) {
		return B_OK;
	}

	rawIcon = (const uint8*)be_app->AppResources()->LoadResource(
		B_LARGE_ICON_TYPE, iconName, &size);
	if (rawIcon == NULL) {
		rawIcon = (const uint8*)be_app->AppResources()->LoadResource(
			B_MINI_ICON_TYPE, iconName, &size);
	}
	if (rawIcon == NULL)
		return B_ENTRY_NOT_FOUND;

	if (icon->ColorSpace() != B_CMAP8)
		BIconUtils::ConvertFromCMAP8(rawIcon, which, which, which, icon);

	return B_OK;
#endif
}


status_t
LoadAppIcon(const char* iconName, BBitmap* icon)
{
	return GetAppIcon(iconName, B_LARGE_ICON, icon);
}


BTextView*
CreateWrappingText(const char* name, const BString& text)
{
	rgb_color textColor = ui_color(B_PANEL_TEXT_COLOR);
	BTextView* view = new BTextView(name, B_WILL_DRAW | B_SUPPORTS_LAYOUT);
	view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	view->SetFontAndColor(be_plain_font, B_FONT_ALL, &textColor);
	view->SetText(text.String());
	view->MakeEditable(false);
	view->MakeSelectable(false);
	view->SetWordWrap(true);
	view->SetDoesUndo(false);
	view->SetInsets(0.0f, 0.0f, 0.0f, 0.0f);
	view->SetExplicitAlignment(BAlignment(B_ALIGN_LEFT, B_ALIGN_TOP));
	view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
	return view;
}


class ToggleActiveField : public BField {
public:
	explicit ToggleActiveField(bool active)
		:
		fActive(active)
	{
	}

	bool Active() const { return fActive; }
	void SetActive(bool active) { fActive = active; }

private:
	bool fActive;
};


class PreferenceListRow : public BRow {
public:
	PreferenceListRow(bool active, const char* name, const char* value)
		:
		BRow(kRowHeight)
	{
		SetField(new ToggleActiveField(active), kActiveField);
		SetField(new BStringField(name != NULL ? name : ""), kNameField);
		SetField(new BStringField(value != NULL ? value : ""), kValueField);
	}

	ToggleActiveField* ActiveField()
	{
		return dynamic_cast<ToggleActiveField*>(GetField(kActiveField));
	}

	BStringField* NameField()
	{
		return dynamic_cast<BStringField*>(GetField(kNameField));
	}

	BStringField* ValueField()
	{
		return dynamic_cast<BStringField*>(GetField(kValueField));
	}
};


class ActiveColumn : public BTitledColumn {
public:
	ActiveColumn(PreferenceListListView* list);

	virtual void DrawField(BField* field, BRect rect, BView* parent);
	virtual int CompareFields(BField* field1, BField* field2);
	virtual bool AcceptsField(const BField* field) const;
	virtual void MouseDown(BColumnListView* parent, BRow* row, BField* field,
		BRect fieldRect, BPoint point, uint32 buttons);

private:
	PreferenceListListView* fListView;
};


class EditableStringColumn : public BStringColumn {
public:
	EditableStringColumn(const char* title, float width, float minWidth,
		float maxWidth, PreferenceListListView* list, int32 fieldIndex)
		:
		BStringColumn(title, width, minWidth, maxWidth, B_TRUNCATE_END),
		fListView(list),
		fFieldIndex(fieldIndex)
	{
		SetWantsEvents(true);
	}

	virtual void MouseDown(BColumnListView* parent, BRow* row, BField* field,
		BRect fieldRect, BPoint point, uint32 buttons);

private:
	PreferenceListListView* fListView;
	int32 fFieldIndex;
};


class EscapeKeyFilter : public BMessageFilter {
public:
	explicit EscapeKeyFilter(BHandler* target)
		:
		BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_KEY_DOWN),
		fTarget(target)
	{
	}

	virtual filter_result Filter(BMessage* message, BHandler** target)
	{
		(void)target;
		const char* bytes;
		if (message->FindString("bytes", &bytes) != B_OK
			|| bytes[0] != B_ESCAPE) {
			return B_DISPATCH_MESSAGE;
		}
		BLooper* looper = Looper();
		if (looper != NULL && fTarget != NULL)
			looper->PostMessage(kCancelEdit, fTarget);
		return B_SKIP_MESSAGE;
	}

private:
	BHandler* fTarget;
};

} // namespace


class PreferenceListListView : public BColumnListView {
public:
	PreferenceListListView(const char* name,
		const PreferenceListWindowConfig& config);
	virtual ~PreferenceListListView();

	void AddInitialItems(const PreferenceListItemList& items);
	void AddRow();
	void RemoveSelected();
	void MoveSelected(bool up);
	void GetItems(PreferenceListItemList& items);

	void ToggleActive(BRow* row);
	void BeginEditing(BRow* row, int32 fieldIndex);
	void FinishEditing(bool commit);

	virtual void MessageReceived(BMessage* message);
	virtual void SelectionChanged();

private:
	void _ApplyEditorText();
	void _SelectRow(int32 index, bool scroll);
	void _NotifyWindow();

	BTextControl* fEditor;
	BRow* fEditRow;
	int32 fEditField;
	BString fEditOriginal;
	BString fNewItemName;
	BColumn* fActiveColumn;
	BColumn* fNameColumn;
	BColumn* fValueColumn;
};


ActiveColumn::ActiveColumn(PreferenceListListView* list)
	:
	BTitledColumn("Active", 76.0f, 64.0f, 160.0f),
	fListView(list)
{
	SetWantsEvents(true);
}


void
ActiveColumn::DrawField(BField* field, BRect rect, BView* parent)
{
	ToggleActiveField* activeField = dynamic_cast<ToggleActiveField*>(field);
	if (activeField == NULL || parent == NULL)
		return;

	BRect checkBox(rect.left + kCellInset,
		rect.top + (rect.Height() - kCheckBoxSize) / 2.0f,
		rect.left + kCellInset + kCheckBoxSize,
		rect.top + (rect.Height() + kCheckBoxSize) / 2.0f);

	uint32 flags = BControlLook::B_IS_CONTROL;
	if (activeField->Active())
		flags |= BControlLook::B_ACTIVATED;

	parent->PushState();
	parent->SetDrawingMode(B_OP_OVER);
	be_control_look->DrawCheckBox(parent, checkBox, rect,
		parent->LowColor(), flags);
	parent->PopState();
}


int
ActiveColumn::CompareFields(BField* field1, BField* field2)
{
	ToggleActiveField* left = dynamic_cast<ToggleActiveField*>(field1);
	ToggleActiveField* right = dynamic_cast<ToggleActiveField*>(field2);
	if (left == NULL || right == NULL)
		return 0;

	return static_cast<int>(left->Active()) - static_cast<int>(right->Active());
}


bool
ActiveColumn::AcceptsField(const BField* field) const
{
	return dynamic_cast<const ToggleActiveField*>(field) != NULL;
}


void
ActiveColumn::MouseDown(BColumnListView* parent, BRow* row,
	BField* field, BRect fieldRect, BPoint point, uint32 buttons)
{
	(void)parent;
	(void)field;
	(void)fieldRect;
	(void)point;
	if ((buttons & B_PRIMARY_MOUSE_BUTTON) == 0 || fListView == NULL)
		return;

	fListView->ToggleActive(row);
}


void
EditableStringColumn::MouseDown(BColumnListView* parent, BRow* row,
	BField* field, BRect fieldRect, BPoint point, uint32 buttons)
{
	(void)parent;
	(void)field;
	(void)fieldRect;
	(void)point;
	if ((buttons & B_PRIMARY_MOUSE_BUTTON) == 0 || fListView == NULL)
		return;

	fListView->BeginEditing(row, fFieldIndex);
}


PreferenceListListView::PreferenceListListView(const char* name,
	const PreferenceListWindowConfig& config)
	:
	BColumnListView(name, B_WILL_DRAW | B_NAVIGABLE, B_FANCY_BORDER, true),
	fEditor(NULL),
	fEditRow(NULL),
	fEditField(-1),
	fNewItemName(config.newItemName)
{
	SetSelectionMode(B_SINGLE_SELECTION_LIST);
	SetSortingEnabled(false);
	SetColumnFlags((column_flags)B_ALLOW_COLUMN_RESIZE);

	fActiveColumn = new ActiveColumn(this);
	fNameColumn = new EditableStringColumn(config.nameColumnTitle.String(),
		170.0f, 80.0f, 420.0f, this, kNameField);
	fValueColumn = new EditableStringColumn(config.valueColumnTitle.String(),
		330.0f, 100.0f, 900.0f, this, kValueField);

	AddColumn(fActiveColumn, kActiveField);
	AddColumn(fNameColumn, kNameField);
	AddColumn(fValueColumn, kValueField);
}


PreferenceListListView::~PreferenceListListView()
{
	if (fEditor != NULL) {
		BView* parent = fEditor->Parent();
		if (parent != NULL)
			parent->RemoveChild(fEditor);
		delete fEditor;
		fEditor = NULL;
	}
}


void
PreferenceListListView::AddInitialItems(const PreferenceListItemList& items)
{
	for (const PreferenceListItem& item : items) {
		BColumnListView::AddRow(new PreferenceListRow(item.active,
			item.name.String(), item.value.String()));
	}
}


void
PreferenceListListView::AddRow()
{
	FinishEditing(true);
	PreferenceListRow* row = new(std::nothrow) PreferenceListRow(true,
		fNewItemName.String(), "");
	if (row == NULL)
		return;

	int32 index = CountRows();
	BColumnListView::AddRow(row);
	_SelectRow(index, true);
	_NotifyWindow();
}


void
PreferenceListListView::RemoveSelected()
{
	FinishEditing(true);
	BRow* row = CurrentSelection();
	if (row == NULL)
		return;
	int32 index = IndexOf(row);
	if (index < 0)
		return;

	BColumnListView::RemoveRow(row);
	delete row;
	if (CountRows() > 0) {
		if (index >= CountRows())
			index = CountRows() - 1;
		_SelectRow(index, false);
	}
	_NotifyWindow();
}


void
PreferenceListListView::MoveSelected(bool up)
{
	FinishEditing(true);
	BRow* row = CurrentSelection();
	if (row == NULL)
		return;
	int32 index = IndexOf(row);
	if (index < 0)
		return;
	int32 target = up ? index - 1 : index + 1;
	if (target < 0 || target >= CountRows())
		return;

	BColumnListView::RemoveRow(row);
	BColumnListView::AddRow(row, target);
	_SelectRow(target, true);
	_NotifyWindow();
}


void
PreferenceListListView::GetItems(PreferenceListItemList& items)
{
	items.clear();
	int32 count = CountRows();
	for (int32 i = 0; i < count; i++) {
		PreferenceListRow* row = dynamic_cast<PreferenceListRow*>(RowAt(i));
		if (row == NULL)
			continue;
		ToggleActiveField* active = row->ActiveField();
		BStringField* name = row->NameField();
		BStringField* value = row->ValueField();
		if (active == NULL || name == NULL || value == NULL)
			continue;
		items.push_back(PreferenceListItem(active->Active(), name->String(),
			value->String()));
	}
}


void
PreferenceListListView::ToggleActive(BRow* row)
{
	if (row == NULL)
		return;

	FinishEditing(true);
	ToggleActiveField* field = dynamic_cast<ToggleActiveField*>(
		row->GetField(kActiveField));
	if (field == NULL)
		return;

	field->SetActive(!field->Active());
	InvalidateRow(row);
	_NotifyWindow();
}


void
PreferenceListListView::BeginEditing(BRow* row, int32 fieldIndex)
{
	FinishEditing(true);
	if (row == NULL || IndexOf(row) < 0)
		return;

	BStringField* field = dynamic_cast<BStringField*>(
		row->GetField(fieldIndex));
	if (field == NULL)
		return;

	BColumn* column = NULL;
	if (fieldIndex == kNameField)
		column = fNameColumn;
	else if (fieldIndex == kValueField)
		column = fValueColumn;
	if (column == NULL)
		return;

	BView* parent = ScrollView();
	if (parent == NULL)
		return;

	BRect cell = GetFieldRect(row, column);
	if (!cell.IsValid())
		return;
	cell.InsetBy(1.0f, 1.0f);

	fEditRow = row;
	fEditField = fieldIndex;
	fEditOriginal.SetTo(field->String());

	BTextControl* editor = new(std::nothrow) BTextControl(cell,
		"preference_list_editor", NULL, fEditOriginal.String(),
		new BMessage(kEditDone), B_FOLLOW_NONE,
		B_WILL_DRAW | B_NAVIGABLE);
	if (editor == NULL) {
		fEditRow = NULL;
		fEditField = -1;
		return;
	}

	fEditor = editor;
	editor->SetTarget(this);
	editor->SetModificationMessage(new BMessage(kEditChanged));
	if (editor->TextView() != NULL)
		editor->TextView()->AddFilter(new EscapeKeyFilter(this));

	DeselectAll();
	AddToSelection(row);
	SetFocusRow(row, false);
	SetEditMode(true);
	parent->AddChild(editor);
	editor->TextView()->MakeFocus(true);
}


void
PreferenceListListView::FinishEditing(bool commit)
{
	if (fEditor == NULL)
		return;

	BTextControl* editor = fEditor;
	fEditor = NULL;
	BRow* row = fEditRow;
	fEditRow = NULL;
	int32 fieldIndex = fEditField;
	fEditField = -1;

	if (row != NULL) {
		BStringField* field = dynamic_cast<BStringField*>(
			row->GetField(fieldIndex));
		if (field != NULL) {
			BString text(commit ? editor->Text() : fEditOriginal.String());
			if (BString(field->String()) != text) {
				field->SetString(text.String());
				InvalidateRow(row);
				_NotifyWindow();
			}
		}
	}

	SetEditMode(false);
	BView* parent = editor->Parent();
	if (parent != NULL)
		parent->RemoveChild(editor);
	delete editor;

	if (Window() != NULL)
		MakeFocus(true);
}


void
PreferenceListListView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kEditChanged:
			_ApplyEditorText();
			break;

		case kEditDone:
		{
			BLooper* looper = Looper();
			if (looper != NULL)
				looper->PostMessage(kFinishEdit, this);
			break;
		}

		case kFinishEdit:
			FinishEditing(true);
			break;

		case kCancelEdit:
			FinishEditing(false);
			break;

		default:
			BColumnListView::MessageReceived(message);
			break;
	}
}


void
PreferenceListListView::_ApplyEditorText()
{
	if (fEditor == NULL || fEditRow == NULL)
		return;

	BStringField* field = dynamic_cast<BStringField*>(
		fEditRow->GetField(fEditField));
	if (field == NULL)
		return;

	BString text(fEditor->Text());
	if (BString(field->String()) == text)
		return;

	field->SetString(text.String());
	InvalidateRow(fEditRow);
	_NotifyWindow();
}


void
PreferenceListListView::SelectionChanged()
{
	BColumnListView::SelectionChanged();
	BWindow* window = Window();
	if (window != NULL)
		window->PostMessage(kSelectionChanged);
}


void
PreferenceListListView::_SelectRow(int32 index, bool scroll)
{
	int32 count = CountRows();
	if (count <= 0)
		return;
	if (index < 0)
		index = 0;
	else if (index >= count)
		index = count - 1;

	BRow* row = RowAt(index);
	if (row == NULL)
		return;

	DeselectAll();
	AddToSelection(row);
	SetFocusRow(row, false);
	if (scroll)
		ScrollTo(row);
}


void
PreferenceListListView::_NotifyWindow()
{
	BWindow* window = Window();
	if (window != NULL)
		window->PostMessage(kListChanged);
}


PreferenceListWindow::PreferenceListWindow(BWindow* owner,
	const PreferenceListWindowConfig& config,
	const PreferenceListItemList& items)
	:
	BWindow(BRect(0, 0, 660, 460), config.title.String(),
		B_TITLED_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
		B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_CLOSE_ON_ESCAPE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS),
	fOwner(owner),
	fConfig(config),
	fList(NULL)
{
	BTextView* description = CreateWrappingText(
		"preference_list_description", fConfig.description);
	if (fConfig.description.IsEmpty())
		description->Hide();
	BTextView* hint = CreateWrappingText("preference_list_hint",
		fConfig.hint);
	if (fConfig.hint.IsEmpty())
		hint->Hide();

	PreferenceListListView* list
		= new PreferenceListListView("preference_list", fConfig);
	list->AddInitialItems(items);
	list->SetExplicitMinSize(BSize(560.0f, 220.0f));
	fList = list;

	BToolBar* toolbar = new BToolBar(B_HORIZONTAL);
	toolbar->SetName("preference_list_toolbar");
	toolbar->SetExplicitMinSize(BSize(0.0f, 64.0f));
	auto addAction = [this, toolbar](const char* iconName, const char* label,
		uint32 command) {
		BBitmap icon(BRect(0, 0, 31, 31), 0, B_RGBA32);
		status_t status = LoadAppIcon(iconName, &icon);
		if (status != B_OK) {
			fprintf(stderr, "Unable to load toolbar icon '%s': %d\n",
				iconName, status);
		}
		toolbar->AddAction(command, this, status == B_OK ? &icon : NULL,
			label, status == B_OK ? NULL : label);
	};
	addAction("add_icon", fConfig.addLabel.String(), kAddItem);
	addAction("remove_icon", fConfig.removeLabel.String(), kRemoveItem);
	toolbar->AddSeparator();
	addAction("up_icon", fConfig.moveUpLabel.String(), kMoveItemUp);
	addAction("down_icon", fConfig.moveDownLabel.String(), kMoveItemDown);
	toolbar->AddGlue();

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0.0f)
		.Add(toolbar)
		.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
			.SetInsets(B_USE_WINDOW_SPACING)
			.Add(description)
			.Add(hint)
			.Add(list, 1.0f)
			.End();

	_UpdateToolbarState();
	ResizeToPreferred();
	if (owner != NULL)
		CenterIn(owner->Frame());
	MoveOnScreen();
}


PreferenceListWindow::~PreferenceListWindow()
{
}


void
PreferenceListWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kAddItem:
			if (fList != NULL)
				fList->AddRow();
			break;

		case kRemoveItem:
			if (fList != NULL)
				fList->RemoveSelected();
			break;

		case kMoveItemUp:
			if (fList != NULL)
				fList->MoveSelected(true);
			break;

		case kMoveItemDown:
			if (fList != NULL)
				fList->MoveSelected(false);
			break;

		case kListChanged:
			_SyncFromList();
			_UpdateToolbarState();
			break;

		case kSelectionChanged:
			_UpdateToolbarState();
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


void
PreferenceListWindow::_UpdateToolbarState()
{
	BToolBar* toolbar = dynamic_cast<BToolBar*>(
		FindView("preference_list_toolbar"));
	if (toolbar == NULL)
		return;

	bool hasSelection = fList != NULL && fList->CurrentSelection() != NULL;
	toolbar->SetActionEnabled(kRemoveItem, hasSelection);
	toolbar->SetActionEnabled(kMoveItemUp, hasSelection);
	toolbar->SetActionEnabled(kMoveItemDown, hasSelection);
}


void
PreferenceListWindow::_SyncFromList()
{
	if (fList == NULL)
		return;

	PreferenceListItemList items;
	fList->GetItems(items);

	BMessage message(fConfig.changeMessage);
	if (AddPreferenceListToMessage(&message, fConfig.keys, items) != B_OK) {
		fprintf(stderr, "Unable to prepare %s update\n",
			fConfig.title.String());
		return;
	}

	status_t status = fOwner.SendMessage(&message);
	if (status != B_OK) {
		fprintf(stderr, "Unable to send %s update: %d\n",
			fConfig.title.String(), status);
	}
}
