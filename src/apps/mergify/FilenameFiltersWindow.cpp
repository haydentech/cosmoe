#include "FilenameFiltersWindow.h"

#include <stdio.h>

#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <ColumnListView.h>
#include <ColumnTypes.h>
#include <ControlLook.h>
#include <GroupLayout.h>
#include <IconUtils.h>
#include <LayoutBuilder.h>
#include <MessageFilter.h>
#include <Resources.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <ToolBar.h>
#include <View.h>

#include <new>


class FilenameFilterListView;

namespace {

const int32 kActiveField = 0;
const int32 kNameField = 1;
const int32 kPatternField = 2;

const float kRowHeight = 24.0f;
const float kCheckBoxSize = 14.0f;
const float kCellInset = 8.0f;

const uint32 kAddFilter = 'FlAd';
const uint32 kRemoveFilter = 'FlRm';
const uint32 kMoveFilterUp = 'FlUp';
const uint32 kMoveFilterDown = 'FlDn';
const uint32 kFilterEditChanged = 'FlEd';
const uint32 kFilterEditDone = 'FlDo';
const uint32 kFilterFinishEdit = 'FlFe';
const uint32 kFilterCancelEdit = 'FlCe';
const uint32 kFilterListChanged = 'FlLc';
const uint32 kFilterSelectionChanged = 'FlSl';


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


class FilterActiveField : public BField {
public:
	explicit FilterActiveField(bool active)
		:
		fActive(active)
	{
	}

	bool Active() const { return fActive; }
	void SetActive(bool active) { fActive = active; }

private:
	bool fActive;
};


class FilterRow : public BRow {
public:
	FilterRow(bool active, const char* name, const char* pattern)
		:
		BRow(kRowHeight)
	{
		SetField(new FilterActiveField(active), kActiveField);
		SetField(new BStringField(name != NULL ? name : ""), kNameField);
		SetField(new BStringField(pattern != NULL ? pattern : ""),
			kPatternField);
	}

	FilterActiveField* ActiveField()
	{
		return dynamic_cast<FilterActiveField*>(GetField(kActiveField));
	}

	BStringField* NameField()
	{
		return dynamic_cast<BStringField*>(GetField(kNameField));
	}

	BStringField* PatternField()
	{
		return dynamic_cast<BStringField*>(GetField(kPatternField));
	}
};


class FilterActiveColumn : public BTitledColumn {
public:
	FilterActiveColumn(FilenameFilterListView* list);

	virtual void DrawField(BField* field, BRect rect, BView* parent);
	virtual int CompareFields(BField* field1, BField* field2);
	virtual bool AcceptsField(const BField* field) const;
	virtual void MouseDown(BColumnListView* parent, BRow* row, BField* field,
		BRect fieldRect, BPoint point, uint32 buttons);

private:
	FilenameFilterListView* fListView;
};


class EditableStringColumn : public BStringColumn {
public:
	EditableStringColumn(const char* title, float width, float minWidth,
		float maxWidth, FilenameFilterListView* list, int32 fieldIndex)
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
	FilenameFilterListView* fListView;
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
			looper->PostMessage(kFilterCancelEdit, fTarget);
		return B_SKIP_MESSAGE;
	}

private:
	BHandler* fTarget;
};

} // namespace


class FilenameFilterListView : public BColumnListView {
public:
	explicit FilenameFilterListView(const char* name);
	virtual ~FilenameFilterListView();

	void AddInitialFilters(const FilenameFilterList& filters);
	void AddRow();
	void RemoveSelected();
	void MoveSelected(bool up);
	void GetFilters(FilenameFilterList& filters);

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
	BColumn* fActiveColumn;
	BColumn* fNameColumn;
	BColumn* fPatternColumn;
};


FilterActiveColumn::FilterActiveColumn(FilenameFilterListView* list)
	:
	BTitledColumn("Active", 76.0f, 64.0f, 160.0f),
	fListView(list)
{
	SetWantsEvents(true);
}


void
FilterActiveColumn::DrawField(BField* field, BRect rect, BView* parent)
{
	FilterActiveField* activeField = dynamic_cast<FilterActiveField*>(field);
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
FilterActiveColumn::CompareFields(BField* field1, BField* field2)
{
	FilterActiveField* left = dynamic_cast<FilterActiveField*>(field1);
	FilterActiveField* right = dynamic_cast<FilterActiveField*>(field2);
	if (left == NULL || right == NULL)
		return 0;

	return static_cast<int>(left->Active()) - static_cast<int>(right->Active());
}


bool
FilterActiveColumn::AcceptsField(const BField* field) const
{
	return dynamic_cast<const FilterActiveField*>(field) != NULL;
}


void
FilterActiveColumn::MouseDown(BColumnListView* parent, BRow* row,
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


FilenameFilterListView::FilenameFilterListView(const char* name)
	:
	BColumnListView(name, B_WILL_DRAW | B_NAVIGABLE, B_FANCY_BORDER, true),
	fEditor(NULL),
	fEditRow(NULL),
	fEditField(-1)
{
	SetSelectionMode(B_SINGLE_SELECTION_LIST);
	SetSortingEnabled(false);
	SetColumnFlags((column_flags)B_ALLOW_COLUMN_RESIZE);

	fActiveColumn = new FilterActiveColumn(this);
	fNameColumn = new EditableStringColumn("Name", 170.0f, 80.0f, 420.0f,
		this, kNameField);
	fPatternColumn = new EditableStringColumn("Pattern", 330.0f, 100.0f,
		900.0f, this, kPatternField);

	AddColumn(fActiveColumn, kActiveField);
	AddColumn(fNameColumn, kNameField);
	AddColumn(fPatternColumn, kPatternField);
}


FilenameFilterListView::~FilenameFilterListView()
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
FilenameFilterListView::AddInitialFilters(const FilenameFilterList& filters)
{
	for (const FilenameFilter& filter : filters) {
		BColumnListView::AddRow(new FilterRow(filter.active,
			filter.name.String(), filter.pattern.String()));
	}
}


void
FilenameFilterListView::AddRow()
{
	FinishEditing(true);
	FilterRow* row = new(std::nothrow) FilterRow(true, "New Filter", "");
	if (row == NULL)
		return;

	int32 index = CountRows();
	BColumnListView::AddRow(row);
	_SelectRow(index, true);
	_NotifyWindow();
}


void
FilenameFilterListView::RemoveSelected()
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
FilenameFilterListView::MoveSelected(bool up)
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
FilenameFilterListView::GetFilters(FilenameFilterList& filters)
{
	filters.clear();
	int32 count = CountRows();
	for (int32 i = 0; i < count; i++) {
		FilterRow* row = dynamic_cast<FilterRow*>(RowAt(i));
		if (row == NULL)
			continue;
		FilterActiveField* active = row->ActiveField();
		BStringField* name = row->NameField();
		BStringField* pattern = row->PatternField();
		if (active == NULL || name == NULL || pattern == NULL)
			continue;
		filters.push_back(FilenameFilter(active->Active(), name->String(),
			pattern->String()));
	}
}


void
FilenameFilterListView::ToggleActive(BRow* row)
{
	if (row == NULL)
		return;

	FinishEditing(true);
	FilterActiveField* field = dynamic_cast<FilterActiveField*>(
		row->GetField(kActiveField));
	if (field == NULL)
		return;

	field->SetActive(!field->Active());
	InvalidateRow(row);
	_NotifyWindow();
}


void
FilenameFilterListView::BeginEditing(BRow* row, int32 fieldIndex)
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
	else if (fieldIndex == kPatternField)
		column = fPatternColumn;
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
		"filename_filter_editor", NULL, fEditOriginal.String(),
		new BMessage(kFilterEditDone), B_FOLLOW_NONE,
		B_WILL_DRAW | B_NAVIGABLE);
	if (editor == NULL) {
		fEditRow = NULL;
		fEditField = -1;
		return;
	}

	fEditor = editor;
	editor->SetTarget(this);
	editor->SetModificationMessage(new BMessage(kFilterEditChanged));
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
FilenameFilterListView::FinishEditing(bool commit)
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
FilenameFilterListView::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kFilterEditChanged:
			_ApplyEditorText();
			break;

		case kFilterEditDone:
		{
			BLooper* looper = Looper();
			if (looper != NULL)
				looper->PostMessage(kFilterFinishEdit, this);
			break;
		}

		case kFilterFinishEdit:
			FinishEditing(true);
			break;

		case kFilterCancelEdit:
			FinishEditing(false);
			break;

		default:
			BColumnListView::MessageReceived(message);
			break;
	}
}


void
FilenameFilterListView::_ApplyEditorText()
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
FilenameFilterListView::SelectionChanged()
{
	BColumnListView::SelectionChanged();
	BWindow* window = Window();
	if (window != NULL)
		window->PostMessage(kFilterSelectionChanged);
}


void
FilenameFilterListView::_SelectRow(int32 index, bool scroll)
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
FilenameFilterListView::_NotifyWindow()
{
	BWindow* window = Window();
	if (window != NULL)
		window->PostMessage(kFilterListChanged);
}


FilenameFiltersWindow::FilenameFiltersWindow(BWindow* owner,
	const FilenameFilterList& filters)
	:
	BWindow(BRect(0, 0, 660, 460), "Filename Filters", B_TITLED_WINDOW_LOOK,
		B_MODAL_SUBSET_WINDOW_FEEL,
		B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_CLOSE_ON_ESCAPE
			| B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS),
	fOwner(owner)
{
	BStringView* description = new BStringView("filename_filters_description",
		"When performing directory comparisons, you may filter out files and "
		"directories by name.");
	description->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	BStringView* hint = new BStringView("filename_filters_hint",
		"Each pattern is a list of shell style wildcards separated by spaces.");
	hint->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));

	FilenameFilterListView* list
		= new FilenameFilterListView("filename_filters_list");
	list->AddInitialFilters(filters);
	list->SetExplicitMinSize(BSize(560.0f, 220.0f));
	fList = list;

	BToolBar* toolbar = new BToolBar(B_HORIZONTAL);
	toolbar->SetName("filename_filters_toolbar");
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
	addAction("add_icon", "Add filter", kAddFilter);
	addAction("remove_icon", "Remove filter", kRemoveFilter);
	toolbar->AddSeparator();
	addAction("back_icon", "Move filter up", kMoveFilterUp);
	addAction("fwd_icon", "Move filter down", kMoveFilterDown);
	toolbar->AddGlue();

	BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
		.SetInsets(B_USE_WINDOW_SPACING)
		.Add(toolbar)
		.Add(description)
		.Add(hint)
		.Add(list, 1.0f);

	_UpdateToolbarState();
	ResizeToPreferred();
	if (owner != NULL)
		CenterIn(owner->Frame());
	MoveOnScreen();
}


FilenameFiltersWindow::~FilenameFiltersWindow()
{
}


void
FilenameFiltersWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kAddFilter:
			if (fList != NULL)
				fList->AddRow();
			break;

		case kRemoveFilter:
			if (fList != NULL)
				fList->RemoveSelected();
			break;

		case kMoveFilterUp:
			if (fList != NULL)
				fList->MoveSelected(true);
			break;

		case kMoveFilterDown:
			if (fList != NULL)
				fList->MoveSelected(false);
			break;

		case kFilterListChanged:
			_SyncFromList();
			_UpdateToolbarState();
			break;

		case kFilterSelectionChanged:
			_UpdateToolbarState();
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


void
FilenameFiltersWindow::_UpdateToolbarState()
{
	BToolBar* toolbar = dynamic_cast<BToolBar*>(
		FindView("filename_filters_toolbar"));
	if (toolbar == NULL)
		return;

	bool hasSelection = fList != NULL && fList->CurrentSelection() != NULL;
	toolbar->SetActionEnabled(kRemoveFilter, hasSelection);
	toolbar->SetActionEnabled(kMoveFilterUp, hasSelection);
	toolbar->SetActionEnabled(kMoveFilterDown, hasSelection);
}


void
FilenameFiltersWindow::_SyncFromList()
{
	if (fList == NULL)
		return;

	FilenameFilterList filters;
	fList->GetFilters(filters);

	BMessage message(FILENAME_FILTERS_CHANGED);
	if (AddFilenameFiltersToMessage(&message, filters) != B_OK) {
		fprintf(stderr, "Unable to prepare filename filter update\n");
		return;
	}

	status_t status = fOwner.SendMessage(&message);
	if (status != B_OK)
		fprintf(stderr, "Unable to send filename filter update: %d\n", status);
}
