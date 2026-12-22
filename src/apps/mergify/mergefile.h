#ifndef MERGE_FILE_H
#define MERGE_FILE_H

#include <View.h>
#include <String.h>

#include <stdint.h>
#include <vector>

#include "OverviewMapView.h"
#include "TextFilters.h"

#define M_RECORD_RECENT_FILE_DIFF 'RcFd'

class BBitmap;
class BButton;
class BFilePanel;
class BGroupView;
class BTextControl;
class DifferenceLinksView;
class DifferenceTextView;


class MergeFileView : public BView {
public:
						MergeFileView(const char* name);
	virtual				~MergeFileView();

	virtual	void		AttachedToWindow();
	virtual	void		DetachedFromWindow();
	virtual	void		MessageReceived(BMessage* message);

			void		LoadFiles(const char* leftPath,
							const char* rightPath);
			void		SetIgnoreWhitespace(bool ignoreWhitespace);
			void		SetTextFilters(const TextFilterList& filters);
			void		SetShowWhitespace(bool showWhitespace);
			void		SetShowLineNumbers(bool showLineNumbers);
			void		SetShowOverviewMaps(bool showOverviewMaps);
			void		UpdateOverviewMaps();
			bool		ActivePaneModified() const;
			const char*	ActiveFilePath() const;
			status_t	SaveActiveFile();
			bool		PaneModified(int32 side) const;
			const char*	FilePath(int32 side) const;
			status_t	SaveFile(int32 side);
			bool		HasDifferences() const;
			void		NavigateDifference(bool forward);
			void		SwapPanes();
			bool		CanCopyFromSide(int32 side) const;
			bool		CopyFromSide(int32 side);
			void		ShowFind();
			void		SetFocusedSide(int32 side);

private:
	friend class DifferenceTextView;
	friend class DifferenceLinksView;

	void				_LoadComparison();
	void				_RequestDiffUpdate();
	void				_RecomputeDiff();
	void				_MergeChunk(int32 index, int32 sourceSide);
	int32				_ChunkAtCaret(int32 side) const;
	void				_UpdateNavigationState();
	void				_InvalidateLinks();
	void				_TextChanged();
	void				_SetActiveTextView(DifferenceTextView* view);
	void				_UpdateTabLabel();
	void				_HandleFileSelection(BMessage* message, bool leftSide);
	void				_FindMatch(int32 side, bool forward, bool fromStart = false);

	BTextControl*		fFindFields[2];
	BGroupView*			fFindRows[2];
	BButton*			fFindNextButtons[2];
	BButton*			fFindPrevButtons[2];
	int32				fLastFocusedSide;
	BTextControl*		fFileFields[2];
	BButton*			fFileButtons[2];
	BFilePanel*			fFilePanels[2];
	DifferenceTextView*	fTextViews[2];
	DifferenceLinksView* fLinksView;
	OverviewMapView*		fOverviewMaps[2];
	BString				fLoadedPaths[2];
	int32				fActiveSide;
	bool				fDiffUpdatePending;
	bool				fDiffNeedsUpdate;
	bool				fIgnoreWhitespace;
	TextFilterList		fTextFilters;
	bool				fShowWhitespace;
	bool				fShowLineNumbers;
	bool				fShowOverviewMaps;
	int32				fOverviewUnitCount[2];
	uint64				fOverviewDataVersion[2];
	std::vector<OverviewRange> fOverviewChanged[2];
	std::vector<OverviewRange> fOverviewAdded[2];
};

#endif
