/*
 * Copyright 2008-10, Oliver Ruiz Dorantes, <oliver.ruiz.dorantes_at_gmail.com>
 * All rights reserved. Distributed under the terms of the MIT License.
 */
#include <stdio.h>

#include <AboutWindow.h>
#include <Alert.h>
#include <Catalog.h>
#include <MessageRunner.h>
#include <Roster.h>

#include "BluetoothMain.h"
#include "BluetoothWindow.h"
#include "defs.h"


#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "main"


BluetoothApplication::BluetoothApplication()
	:
	BApplication(BLUETOOTH_APP_SIGNATURE),
	fWindow(NULL)
{
	gBluetoothBackend = CreateBluetoothBackend();
}


void
BluetoothApplication::ReadyToRun()
{
	fWindow = new BluetoothWindow(BRect(100, 100, 750, 420));
	fWindow->Show();
}


void
BluetoothApplication::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgAddToRemoteList:
			if (fWindow != NULL)
				fWindow->PostMessage(message);
			break;

		default:
			BApplication::MessageReceived(message);
			break;
	}
}


void
BluetoothApplication::AboutRequested()
{
	BAboutWindow* about = new BAboutWindow(
		B_TRANSLATE_SYSTEM_NAME("Bluetooth"), BLUETOOTH_APP_SIGNATURE);

	const char* authors[] = {
		"Oliver Ruiz Dorantes",
		"Mika Lindqvist",
		"Adrien Destugues",
		"Maksym Yevmenkin",
		NULL
	};

	about->AddCopyright(2008, "Haiku, Inc.");
	about->AddAuthors(authors);
	about->AddExtraInfo(B_TRANSLATE("Cosmoe port with Linux BlueZ and "
		"FreeBSD support"));
	about->Show();
}


int
main(int, char**)
{
	BluetoothApplication app;
	app.Run();

	return 0;
}
