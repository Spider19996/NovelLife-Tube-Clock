#ifndef _LANGUAGE_H
#define _LANGUAGE_H

#include <Arduino.h>

class AsyncWebServer;

// The texts are in English unless there's a language file, which the web UI's Files page uploads. The clock keeps
// one, with the English texts and their translations: those in "clock" for the displays, and those in "web" for
// the web UI, which language.js translates in the browser. See the files in the languages directory.
namespace Language {
	void begin(AsyncWebServer &server);		// Answers /language.json
	void load();
}

// The text for the displays in the clock's language, or as it is if it has no translation
String tr(const char *english);

#endif
