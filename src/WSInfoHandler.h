#ifndef WSINFOHANDLER_H_
#define WSINFOHANDLER_H_

#include <ArduinoJson.h>
#include <WSHandler.h>

// Sends the web UI's Info page. addValues adds what main.cpp knows.
class WSInfoHandler : public WSHandler {
public:
	typedef void (*AddValues)(JsonObject value);

	WSInfoHandler(AddValues addValues) : addValues(addValues) {
	}

	virtual void handle(AsyncWebSocketClient *client, char *data);

private:
	AddValues addValues;
};

#endif /* WSINFOHANDLER_H_ */
