
#ifndef MERGE_WINDOW_H
#define MERGE_WINDOW_H

#include <Window.h>
#include <MenuBar.h>
#include <StatusBar.h>
#include <FilePanel.h>

class BBitmap;

class MergeWindow : public BWindow
{
public:
		MergeWindow (BRect aRect);

virtual	bool			QuitRequested();
virtual	void			MessageReceived(BMessage* message);

		void			Populate();
private:
		void			SetupMenus();

		BMenuBar*		mMenuBar;

		BBitmap*		fIcon;
		BFilePanel*		fFilePanel;
		BFilePanel*		fSavePanel;
		BFilePanel*		fTrackerPanel;

		bool			fResized = false;
};
#endif
