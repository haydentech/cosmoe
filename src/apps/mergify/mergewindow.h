
#ifndef MERGE_WINDOW_H
#define MERGE_WINDOW_H

#include <Window.h>
#include <MenuBar.h>
#include <ToolBar.h>
#include <StatusBar.h>
#include <FilePanel.h>
#include <String.h>

#include "FilenameFilters.h"
#include "TextFilters.h"

class BBitmap;
class BListView;
class BMenuItem;
class MergeFileView;

#define NEW_FILE_COMPARISON 'NFiC'
#define NEW_FOLDER_COMPARISON 'NFlC'

#define FIND_TEXT 'FndT'
#define NEXT_CHANGE 'NChg'
#define PREV_CHANGE 'PChg'
#define MOVE_RIGHT 'MvRt'
#define MOVE_LEFT 'MvLt'
#define SAVE_FILE 'SvFl'
#define SWAP_PANES 'SwPn'
#define SHOW_FILENAME_FILTERS 'ShFl'
#define SHOW_TEXT_FILTERS 'ShTf'

class MergeWindow : public BWindow
{
public:
		MergeWindow (BRect aRect);
virtual	~MergeWindow();

virtual	bool			QuitRequested();
virtual	void			MessageReceived(BMessage* message);

		void			Populate();
		void			UpdateSaveState();
		void			UpdateNavigationState();
		BFilePanel*		OpenPanel();
		BFilePanel*		SavePanel();
private:
		enum { kRecentDiffLimit = 5 };

		void			SetupMenus();
		void			SetupToolBar();
		MergeFileView*	_ActiveFileView() const;
		void			_LoadPreferences();
		void			_SavePreferences();
		void			_UpdateRecentLists();
		void			_RecordRecentFileDiff(const char* leftPath,
												const char* rightPath);
		void			_RecordRecentFolderDiff(const char* leftPath,
												const char* rightPath);
		void			_OpenRecentFile(int32 index);
		void			_OpenRecentFolder(int32 index);

		BMenuBar*		mMenuBar;
		BToolBar*		mToolBar;
		BMenuItem*		fIgnoreWhitespaceItem = NULL;
		BMenuItem*		fShowWhitespaceItem = NULL;
		BMenuItem*		fShowLineNumbersItem = NULL;
		BMenuItem*		fShowOverviewMapsItem = NULL;
		BMenuItem*		fSaveItem = NULL;
		bool			fIgnoreWhitespace = false;
		bool			fShowWhitespace = false;
		bool			fShowLineNumbers = false;
		bool			fShowOverviewMaps = true;
		FilenameFilterList fFilenameFilters;
		TextFilterList fTextFilters;
		BListView*		fRecentFileList = NULL;
		BListView*		fRecentFolderList = NULL;
		BString			fRecentFileLeft[kRecentDiffLimit];
		BString			fRecentFileRight[kRecentDiffLimit];
		BString			fRecentFolderLeft[kRecentDiffLimit];
		BString			fRecentFolderRight[kRecentDiffLimit];
		int32			fRecentFileCount = 0;
		int32			fRecentFolderCount = 0;

		BBitmap*		fIcon;
		BFilePanel*		fOpenPanel = NULL;
		BFilePanel*		fSavePanel = NULL;

		bool			fResized = false;
};
#endif
