#ifndef BLUETOOTH_WINDOW_H
#define BLUETOOTH_WINDOW_H


#include <Application.h>
#include <Button.h>
#include <Message.h>
#include <Window.h>
#include <TabView.h>


class BluetoothSettingsView;
class RemoteDevicesView;


class BluetoothWindow : public BWindow {
public:
								BluetoothWindow(BRect frame);
	virtual	bool				QuitRequested();
	virtual	void				MessageReceived(BMessage* message);

private:
			RemoteDevicesView*	fRemoteDevices;
			BButton*			fDefaultsButton;
			BButton*			fRevertButton;
			BMenuBar*			fMenubar;

			BluetoothSettingsView* fSettingsView;
};


#endif	// BLUETOOTH_WINDOW_H
