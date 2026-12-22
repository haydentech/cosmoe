#ifndef MERGE_FOLDER_H
#define MERGE_FOLDER_H

#include <View.h>

#include "FilenameFilters.h"

#define M_RECORD_RECENT_FOLDER_DIFF 'RcFo'

class BBitmap;
class BButton;
class BFilePanel;
class BGroupView;
class BIconOutlineListView;
class BTextControl;
class OverviewMapView;


class MergeFolderView : public BView {
public:
						MergeFolderView(const char* name);
	virtual				~MergeFolderView();

	virtual	void		AttachedToWindow();
	virtual	void		MessageReceived(BMessage* message);
			void		LoadFolders(const char* leftPath,
							const char* rightPath);
			void		SetShowOverviewMaps(bool showOverviewMaps);
			void		SetFilenameFilters(const FilenameFilterList& filters);
			void		UpdateOverviewMaps();
			void		UpdateOverviewViewport();
			void		RequestOverviewUpdate();
			bool		HasDifferences() const;
			void		NavigateDifference(bool forward);
			void		SwapPanes();
			bool		CanCopyFromSide(int32 side) const;
			bool		CopyFromSide(int32 side);
			void		ShowContextMenu(int32 side, BPoint screenWhere,
								int32 index = -1);
			void		ShowFind();
			void		SetFocusedSide(int32 side);

private:
	bool				_IsChangedFile(int32 index) const;
	bool				_HasSelectedItems(int32 side) const;
	bool				_CopySelection(int32 side);
	void				_CopyPathsToClipboard(int32 side);
	void				_OpenContainingFolder(int32 side);
	void				_UpdateNavigationState();
	void				_LoadComparison();
	void				_UpdateTabLabel();
	void				_HandleFolderSelection(BMessage* message,
							bool leftSide);
	void				_HandleFileActivation(BMessage* message,
							bool leftSide);
	void				_FindMatch(int32 side, bool forward, bool fromStart = false);

	BTextControl*		fFindFields[2];
	BGroupView*			fFindRows[2];
	BButton*			fFindNextButtons[2];
	BButton*			fFindPrevButtons[2];
	int32				fLastFocusedSide;
	BTextControl*		fFolderFields[2];
	BIconOutlineListView* fLists[2];
	BButton*			fFolderButtons[2];
	BFilePanel*			fFolderPanels[2];
	BBitmap*			fFolderIcon;
	BBitmap*			fFileIcon;
	OverviewMapView*	fOverviewMaps[2];
	bool				fShowOverviewMaps;
	FilenameFilterList	fFilenameFilters;
	bool				fOverviewUpdatePending;
};


#endif
