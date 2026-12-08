/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */
#ifndef SEARCH_MENU_H
#define SEARCH_MENU_H


#include <Entry.h>
#include <Menu.h>
#include <MenuItem.h>
#include <String.h>

#include <vector>


class BBitmap;
class BWindow;


const uint32 kSearchMenuKeyDown = 'smKy';
	// "bytes" data: a key that the Deskbar's window received while the search
	// menu was open. The window the menu opens in is not the one the
	// compositor gives the keyboard to, so the Deskbar passes its keys on.


/*! The width of the magnifying glass button in the Deskbar menu bar. */
float		DefaultSearchItemWidth();

/*! The magnifying glass icon, sized for the current Deskbar font. The caller
	owns the returned bitmap; it may be NULL if allocation failed. */
BBitmap*	CreateSearchIcon(float size);

/*! Whether a key belongs in the search menu's text box: it either adds a
	character to the query or removes one. */
bool		SearchMenuKeyChangesQuery(const char* bytes, int32 numBytes);


/*! One application the search menu may show: an item of the Deskbar menu's
	Applications, Demos or Preferences folders, or one of the desktop's
	applications from the Linux applications menu. */
struct TSearchApp {
			BString				name;
			entry_ref			ref;
			BString				desktopFile;
			BBitmap*			icon;

								TSearchApp()
									:
									icon(NULL)
								{
								}

			bool				IsLinuxApp() const
									{ return !desktopFile.IsEmpty(); }
};


/*! The search menu's first item: a text field showing what has been typed.
	It is disabled so that the menu's keyboard navigation skips it; it draws
	itself either way. */
class TSearchFieldItem : public BMenuItem {
public:
								TSearchFieldItem();

			void				SetQuery(const BString& query);
			const BString&		Query() const;

	virtual	void				Draw();
	virtual	void				GetContentSize(float* width, float* height);

private:
			BString				fQuery;
};


/*! The magnifying glass item next to the Deskbar menu. It owns the search
	menu that opens below it. */
class TSearchMenuItem : public BMenuItem {
public:
								TSearchMenuItem(const BBitmap* icon,
									BMenu* searchMenu);
	virtual						~TSearchMenuItem();

	virtual	void				Draw();
	virtual	void				GetContentSize(float* width, float* height);

			void				SetContentSize(float width, float height);

private:
			float				fWidth;
			float				fHeight;
	const	BBitmap*			fIcon;
};


/*! The search menu: a text field as its first item, followed by every
	application the Deskbar knows about, filtered down to the ones matching
	what has been typed. Typing filters the menu in place, so it also shrinks
	or grows to the number of matches. */
class TSearchMenu : public BMenu {
public:
								TSearchMenu();
virtual						~TSearchMenu();

virtual	void				AttachedToWindow();
virtual	void				DetachedFromWindow();
virtual	void				MessageReceived(BMessage* message);
virtual	void				KeyDown(const char* bytes, int32 numBytes);

			// The search menu whose list is open, or NULL.
static		TSearchMenu*		Current();

			// Handles one key the menu received (from the Deskbar's window, or
			// from its own): appends it to the query and filters the list.
			// The caller holds the menu's lock.
			void				HandleKey(const char* bytes, int32 numBytes);

			// Called by the application items when the menu highlights them.
			void				ItemHighlighted(BMenuItem* item,
									bool highlighted);

private:
			BWindow*			BarWindow() const;
			void				_CollectApps();
			void				_Reset();
			void				_Filter();
			BMenuItem*			_NewItem(const TSearchApp& app);

private:
static		TSearchMenu*		sCurrent;

			TSearchFieldItem*	fFieldItem;
			BMenuItem*			fSelectedItem;
			BString				fQuery;
			std::vector<TSearchApp> fApps;
};


#endif	// SEARCH_MENU_H
