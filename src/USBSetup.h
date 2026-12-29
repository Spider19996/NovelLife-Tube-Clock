#ifndef USB_SETUP_H
#define USB_SETUP_H

// Takes a new Wi-Fi network over USB, from tools/set_wifi.py
namespace USBSetup {
	// Call it often, from the task that runs the Wi-Fi manager
	void loop();
}

#endif
