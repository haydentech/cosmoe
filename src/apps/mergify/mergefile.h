#ifndef MERGE_FILE_H
#define MERGE_FILE_H

#include <View.h>

#define M_RECORD_RECENT_FILE_DIFF 'RcFd'

class BBitmap;
class BButton;
class BFilePanel;
class BTextControl;
class DifferenceLinksView;
class DifferenceTextView;


class MergeFileView : public BView {
public:
						MergeFileView(const char* name);
	virtual				~MergeFileView();

	virtual	void		AttachedToWindow();
	virtual	void		MessageReceived(BMessage* message);

			void		LoadFiles(const char* leftPath,
							const char* rightPath);
			void		SetIgnoreWhitespace(bool ignoreWhitespace);

private:
	friend class DifferenceTextView;
	friend class DifferenceLinksView;

	void				_LoadComparison();
	void				_RequestDiffUpdate();
	void				_RecomputeDiff();
	void				_MergeChunk(int32 index, int32 sourceSide);
	void				_InvalidateLinks();
	void				_UpdateTabLabel();
	void				_HandleFileSelection(BMessage* message, bool leftSide);

	BTextControl*		fFileFields[2];
	BButton*			fFileButtons[2];
	BFilePanel*			fFilePanels[2];
	DifferenceTextView*	fTextViews[2];
	DifferenceLinksView* fLinksView;
	bool				fDiffUpdatePending;
	bool				fIgnoreWhitespace;
};

#endif
