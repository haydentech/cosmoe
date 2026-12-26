#ifndef PAIRING_DIALOG_H_
#define PAIRING_DIALOG_H_


#include <Messenger.h>
#include <Window.h>


class BButton;
class BTextControl;
class BTextView;


class PairingDialog : public BWindow {
public:
	enum Mode {
		MODE_CONFIRM,
		MODE_INPUT,
		MODE_INFO
	};

								PairingDialog(const BMessenger& owner,
									int32 requestId, Mode mode,
									const char* text,
									const char* inputLabel = NULL,
									bool numericInput = false,
									const char* acceptLabel = NULL);
virtual							~PairingDialog();

virtual	void				Show();
virtual	bool				QuitRequested();
virtual	void				MessageReceived(BMessage* message);

private:
			void				_SendResult(bool accepted,
									const char* value = NULL);

			BMessenger			fOwner;
			int32				fRequestId;
			Mode				fMode;
			bool				fNumericInput;
			bool				fResultSent;
			BButton*			fCancelButton;
			BButton*			fAcceptButton;
			BTextControl*		fInput;
			BTextView*			fTextView;
};


#endif	// PAIRING_DIALOG_H_
