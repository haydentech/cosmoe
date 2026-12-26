#include "PairingDialog.h"

#include <ctype.h>
#include <string.h>

#include <Button.h>
#include <Catalog.h>
#include <LayoutBuilder.h>
#include <TextControl.h>
#include <TextView.h>

#include "defs.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "Pairing dialog"

static const uint32 kMsgDialogAccept = 'pDok';
static const uint32 kMsgDialogCancel = 'pDcn';


static bool
OnlyDigits(const char* text)
{
	if (text == NULL || text[0] == '\0')
		return false;

	for (const char* p = text; *p != '\0'; p++) {
		if (!isdigit((unsigned char)*p))
			return false;
	}
	return true;
}


PairingDialog::PairingDialog(const BMessenger& owner, int32 requestId,
	Mode mode, const char* text, const char* inputLabel,
	bool numericInput, const char* acceptLabel)
	:
	BWindow(BRect(200, 200, 600, 400), B_TRANSLATE("Bluetooth pairing"),
		B_FLOATING_WINDOW,
		B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fOwner(owner),
	fRequestId(requestId),
	fMode(mode),
	fNumericInput(numericInput),
	fResultSent(false),
	fCancelButton(NULL),
	fAcceptButton(NULL),
	fInput(NULL),
	fTextView(NULL)
{
	fTextView = new BTextView("message", B_WILL_DRAW);
	fTextView->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	fTextView->SetLowColor(fTextView->ViewColor());
	fTextView->MakeEditable(false);
	fTextView->MakeSelectable(false);
	fTextView->SetText(text != NULL ? text : "");
	fTextView->SetExplicitMinSize(BSize(360, 70));

	if (fMode == MODE_INPUT) {
		fInput = new BTextControl("input",
			inputLabel != NULL ? inputLabel : "", "",
			new BMessage(kMsgDialogAccept));
	}

	if (acceptLabel == NULL)
		acceptLabel = B_TRANSLATE("OK");
	fAcceptButton = new BButton("accept", acceptLabel,
		new BMessage(kMsgDialogAccept));
	fAcceptButton->MakeDefault(true);

	BLayoutBuilder::Group<> builder(this, B_VERTICAL,
		B_USE_SMALL_SPACING);
	builder.SetInsets(B_USE_WINDOW_SPACING)
		.Add(fTextView);

	if (fInput != NULL)
		builder.Add(fInput);

	builder.AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING);
	if (fMode != MODE_INFO) {
		fCancelButton = new BButton("cancel", B_TRANSLATE("Cancel"),
			new BMessage(kMsgDialogCancel));
		builder.Add(fCancelButton);
	}
	builder.AddGlue()
		.Add(fAcceptButton)
		.End();

	CenterOnScreen();
}


PairingDialog::~PairingDialog()
{
}


void
PairingDialog::Show()
{
	BWindow::Show();

	if (fInput != NULL)
		fInput->MakeFocus(true);
	else if (fAcceptButton != NULL)
		fAcceptButton->MakeFocus(true);
}


void
PairingDialog::_SendResult(bool accepted, const char* value)
{
	if (fResultSent)
		return;
	fResultSent = true;

	BMessage message(kMsgPairingDialogResult);
	message.AddInt32("id", fRequestId);
	message.AddBool("accepted", accepted);
	if (value != NULL)
		message.AddString("value", value);
	fOwner.SendMessage(&message);
}


void
PairingDialog::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgDialogAccept:
		{
			if (fInput != NULL) {
				BString value = fInput->Text();
				value.Trim();
				if (value.Length() == 0
					|| (fNumericInput
						&& (value.Length() > 6
							|| !OnlyDigits(value.String())))) {
					fInput->MarkAsInvalid(true);
					fInput->MakeFocus(true);
					break;
				}
				_SendResult(true, value.String());
			} else
				_SendResult(true);

			PostMessage(B_QUIT_REQUESTED);
			break;
		}

		case kMsgDialogCancel:
			_SendResult(false);
			PostMessage(B_QUIT_REQUESTED);
			break;

		case kMsgPairingDialogClose:
			// BlueZ canceled the request. Close without sending a result.
			fResultSent = true;
			PostMessage(B_QUIT_REQUESTED);
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


bool
PairingDialog::QuitRequested()
{
	if (!fResultSent)
		_SendResult(false);
	return true;
}
