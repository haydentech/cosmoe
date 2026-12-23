#include "FindHelpers.h"

#include "VectorImageButton.h"

#include <Catalog.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <GroupView.h>
#include <LayoutBuilder.h>
#include <Message.h>
#include <MessageFilter.h>
#include <TextControl.h>
#include <View.h>


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "FindHelpers"


bool
ContainsCaseInsensitive(const char* text, int32 length, const char* needle,
	int32 needleLength)
{
	if (text == NULL || needle == NULL || needleLength <= 0
		|| needleLength > length) {
		return false;
	}
	for (int32 start = 0; start <= length - needleLength; start++) {
		int32 i = 0;
		while (i < needleLength
			&& tolower((unsigned char)text[start + i])
				== tolower((unsigned char)needle[i])) {
			i++;
		}
		if (i == needleLength)
			return true;
	}
	return false;
}


bool
ContainsCaseInsensitive(const char* text, const char* needle)
{
	if (text == NULL || needle == NULL || needle[0] == '\0')
		return false;
	return ContainsCaseInsensitive(text, (int32)strlen(text), needle,
		(int32)strlen(needle));
}


class EnterKeyMessageFilter : public BMessageFilter {
public:
	EnterKeyMessageFilter(uint32 messageWhat, BHandler* target,
		int32 side = -1)
		:
		BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_KEY_DOWN),
		fMessageWhat(messageWhat),
		fTarget(target),
		fSide(side)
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
		BMessage request(fMessageWhat);
		if (fSide >= 0)
			request.AddInt32("side", fSide);
		status_t status = looper->PostMessage(&request, fTarget);
		if (status != B_OK)
			fprintf(stderr, "Unable to post request from Enter key: %d\n",
				status);
		return B_DISPATCH_MESSAGE;
	}

private:
	uint32 fMessageWhat;
	BHandler* fTarget;
	int32 fSide;
};


BMessageFilter*
CreateEnterKeyMessageFilter(uint32 messageWhat, BHandler* target, int32 side)
{
	return new EnterKeyMessageFilter(messageWhat, target, side);
}


class WheelFindMessageFilter : public BMessageFilter {
public:
	WheelFindMessageFilter(BTextControl* field, BHandler* target, int32 side)
		:
		BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_MOUSE_WHEEL_CHANGED),
		fField(field),
		fTarget(target),
		fSide(side)
	{
	}

	filter_result Filter(BMessage* message, BHandler** target) override
	{
		(void)target;
		BTextView* view = fField != NULL ? fField->TextView() : NULL;
		if (view == NULL || !view->IsFocus())
			return B_DISPATCH_MESSAGE;

		float deltaY = 0.0f;
		if (message->FindFloat("be:wheel_delta_y", &deltaY) != B_OK
			|| deltaY == 0.0f) {
			return B_DISPATCH_MESSAGE;
		}

		BLooper* looper = Looper();
		if (looper == NULL)
			return B_DISPATCH_MESSAGE;
		BMessage request(deltaY > 0.0f ? FIND_NEXT : FIND_PREV);
		request.AddInt32("side", fSide);
		status_t status = looper->PostMessage(&request, fTarget);
		if (status != B_OK) {
			fprintf(stderr, "Unable to post request from mouse wheel: %d\n",
				status);
		}
		return B_SKIP_MESSAGE;
	}

private:
	BTextControl* fField;
	BHandler* fTarget;
	int32 fSide;
};


BMessageFilter*
CreateWheelFindMessageFilter(BTextControl* field, BHandler* target, int32 side)
{
	return new WheelFindMessageFilter(field, target, side);
}


FindRowViews
CreateFindRow(const char* fieldName, const char* rowName, int32 side,
	BHandler* target)
{
	BTextControl* findField = new BTextControl(fieldName, B_TRANSLATE("Find:"),
		"", NULL);
	findField->TextView()->AddFilter(
		CreateEnterKeyMessageFilter(FIND_NEXT, target, side));
	findField->TextView()->AddFilter(
		CreateWheelFindMessageFilter(findField, target, side));
	BMessage* changeMessage = new BMessage(FIND_CHANGED);
	changeMessage->AddInt32("side", side);
	findField->SetModificationMessage(changeMessage);

	BMessage findPrevRequest(FIND_PREV);
	findPrevRequest.AddInt32("side", side);
	BVectorImageButton* findPrevButton = new BVectorImageButton("up_icon",
		BSize(16, 16), new BMessage(findPrevRequest));
	findPrevButton->SetName("find_prev_button");
	status_t status = findPrevButton->InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Failed to load find prev icon for %s: %d\n",
			fieldName, status);
	}
	
	BMessage findNextRequest(FIND_NEXT);
	findNextRequest.AddInt32("side", side);
	BVectorImageButton* findNextButton = new BVectorImageButton("down_icon",
		BSize(16, 16), new BMessage(findNextRequest));
	findNextButton->SetName("find_next_button");
	status = findNextButton->InitCheck();
	if (status != B_OK) {
		fprintf(stderr, "Failed to load find next icon for %s: %d\n",
			fieldName, status);
	}

	BGroupView* findRow = new BGroupView(B_HORIZONTAL, B_USE_DEFAULT_SPACING);
	findRow->SetName(rowName);
	BLayoutBuilder::Group<>(findRow, B_HORIZONTAL, B_USE_DEFAULT_SPACING)
		.Add(findField, 1.0f)
		.Add(findPrevButton, 0.0f)
		.Add(findNextButton, 0.0f);
	findRow->Hide();

	FindRowViews views;
	views.field = findField;
	views.row = findRow;
	views.nextButton = findNextButton;
	views.prevButton = findPrevButton;
	return views;
}


void
ShowFindRows(BGroupView* const rows[2], BTextControl* const fields[2],
	int32 side)
{
	for (int32 i = 0; i < 2; i++) {
		if (rows[i] != NULL && rows[i]->IsHidden())
			rows[i]->Show();
	}
	if (fields[side] != NULL) {
		fields[side]->MakeFocus(true);
		if (fields[side]->TextView() != NULL)
			fields[side]->TextView()->MakeFocus(true);
	}
}


void
HideFindRows(BGroupView* const rows[2])
{
	for (int32 i = 0; i < 2; i++) {
		if (rows[i] != NULL && !rows[i]->IsHidden())
			rows[i]->Hide();
	}
}
