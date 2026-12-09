#ifndef MERGE_FOLDER_H
#define MERGE_FOLDER_H

#include <View.h>

class BBitmap;
class BButton;
class BFilePanel;
class BIconOutlineListView;
class BTextControl;


class MergeFolderView : public BView {
public:
						MergeFolderView(const char* name);
	virtual				~MergeFolderView();

	virtual	void		AttachedToWindow();
	virtual	void		MessageReceived(BMessage* message);

private:
	void				_LoadComparison();
	void				_UpdateTabLabel();
	void				_HandleFolderSelection(BMessage* message,
							bool leftSide);
	void				_HandleFileActivation(BMessage* message,
							bool leftSide);

	BTextControl*		fFolderFields[2];
	BIconOutlineListView* fLists[2];
	BButton*			fFolderButtons[2];
	BFilePanel*			fFolderPanels[2];
	BBitmap*			fFolderIcon;
	BBitmap*			fFileIcon;
};

#endif
