/*
 * Copyright 2026, Hokku contributors.
 * Distributed under the terms of the MIT License.
 */
#ifndef LINUX_APPS_MENU_H
#define LINUX_APPS_MENU_H


#include <Menu.h>
#include <String.h>

#include <vector>


class BBitmap;
class BMenuItem;


const uint32 kLaunchLinuxApp = 'LXap';
	// "path" string: the app's .desktop file


/*! One of the desktop's applications, as the Linux applications menu shows
	it: its displayed name and the .desktop file that launches it. */
struct TLinuxApp {
			BString				name;
			BString				desktopFile;
			BString				icon;
				// the icon's names, as GetIcon() takes them
};


/*! The desktop's own applications, as the Plasma and Xfce menus list them:
	every .desktop file in the XDG data folders that the desktop would show,
	in submenus by freedesktop main category. Choosing one sends
	kLaunchLinuxApp to the Deskbar, which launches it with LaunchLinuxApp().
*/
class TLinuxAppsMenu : public BMenu {
public:
									TLinuxAppsMenu();

	virtual	void				AttachedToWindow();

	// The menu's item for the Deskbar menu, with the desktop's start icon.
	static	BMenuItem*			NewItem();
	static	void				LaunchLinuxApp(const char* desktopFile);

	// All applications the menu would show, for the Deskbar's search.
	static	void				GetApps(std::vector<TLinuxApp>& apps);

	// The icon of one of those applications. The caller owns the bitmap;
	// it may be NULL if the icon could not be loaded. A pixelSize of 0 gives
	// the size the menus draw; another size gives a bitmap of that many
	// pixels, drawn at the same size, for menus that want the plain icon.
	static	BBitmap*			GetIcon(const char* iconNames,
									int32 pixelSize = 0);

private:
			void				_Build();

			bool				fBuilt;
};


#endif	// LINUX_APPS_MENU_H