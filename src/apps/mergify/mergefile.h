#ifndef MERGE_FILE_H
#define MERGE_FILE_H

#include <View.h>

#define M_NEW_FILE_COMPARISON 'NFlC'

class BBitmap;
class BButton;
class BFilePanel;
class BTextControl;
class BTextView;


class MergeFileView : public BView {
public:
						MergeFileView(const char* name);
	virtual				~MergeFileView();

	virtual	void		AttachedToWindow();
	virtual	void		MessageReceived(BMessage* message);

			void		LoadFiles(const char* leftPath,
							const char* rightPath);

private:
	void				_LoadComparison();
	void				_UpdateTabLabel();
	void				_HandleFileSelection(BMessage* message, bool leftSide);

	BTextControl*		fFileFields[2];
	BButton*			fFileButtons[2];
	BFilePanel*			fFilePanels[2];
	BTextView*			fTextViews[2];
};

#endif
