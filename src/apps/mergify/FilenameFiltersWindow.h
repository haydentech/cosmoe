#ifndef FILENAME_FILTERS_WINDOW_H
#define FILENAME_FILTERS_WINDOW_H

#include "FilenameFilters.h"

#include <Messenger.h>
#include <Window.h>

#define FILENAME_FILTERS_CHANGED 'FlCh'

class FilenameFilterListView;


class FilenameFiltersWindow : public BWindow {
public:
						FilenameFiltersWindow(BWindow* owner,
							const FilenameFilterList& filters);
virtual					~FilenameFiltersWindow();

virtual	void			MessageReceived(BMessage* message);

private:
		void			_SyncFromList();
		void			_UpdateToolbarState();

		BMessenger				fOwner;
		FilenameFilterListView*	fList;
};

#endif	// FILENAME_FILTERS_WINDOW_H
