#ifndef PREFERENCE_LIST_WINDOW_H
#define PREFERENCE_LIST_WINDOW_H

#include "PreferenceList.h"

#include <Messenger.h>
#include <String.h>
#include <Window.h>


class PreferenceListListView;


struct PreferenceListWindowConfig {
	BString				title;
	BString				description;
	BString				hint;
	BString				nameColumnTitle;
	BString				valueColumnTitle;
	BString				newItemName;
	BString				addLabel;
	BString				removeLabel;
	BString				moveUpLabel;
	BString				moveDownLabel;
	uint32				changeMessage;
	PreferenceListMessageKeys keys;
};


class PreferenceListWindow : public BWindow {
public:
						PreferenceListWindow(BWindow* owner,
							const PreferenceListWindowConfig& config,
							const PreferenceListItemList& items);
virtual					~PreferenceListWindow();

virtual	void			MessageReceived(BMessage* message);

private:
		void			_SyncFromList();
		void			_UpdateToolbarState();

		BMessenger		fOwner;
		PreferenceListWindowConfig fConfig;
		PreferenceListListView* fList;
};

#endif	// PREFERENCE_LIST_WINDOW_H
