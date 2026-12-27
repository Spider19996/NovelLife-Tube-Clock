#include <LittleFS.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <esp_rom_crc.h>

#include "Language.h"
#include "TFTs.h"
#include "weather.h"

extern Weather *weather;
extern void fsChanged();
extern size_t fsFreeBytes();
extern AsyncWebServerResponse *notModified(AsyncWebServerRequest *request, const String &etag);
extern void addEtag(AsyncWebServerResponse *response, const String &etag);

static const char *const languageFile = "/language.json";
static const char *const uploadedFile = "/language.tmp";
static const size_t maxFileSize = 32768;

static JsonDocument texts;		// Just the displays' texts, to save memory
static String etag("\"en\"");
static SemaphoreHandle_t textsMutex = xSemaphoreCreateMutex();

// Reads the displays' texts from a language file. Returns false if it isn't one.
static bool readTexts(const char *name, JsonDocument &doc) {
	fs::File file = LittleFS.open(name);
	if (!file) {
		return false;
	}

	JsonDocument filter;
	filter["language"] = true;
	filter["clock"] = true;
	bool ok = !deserializeJson(doc, file, DeserializationOption::Filter(filter)) && doc["language"].is<const char*>();
	file.close();
	return ok;
}

void Language::load() {
	JsonDocument doc;
	String newEtag("\"en\"");

	if (LittleFS.exists(languageFile) && readTexts(languageFile, doc)) {
		fs::File file = LittleFS.open(languageFile);
		uint8_t buffer[128];
		uint32_t crc = 0;
		for (size_t len; (len = file.read(buffer, sizeof(buffer))) > 0; ) {
			crc = esp_rom_crc32_le(crc, buffer, len);
		}
		file.close();
		newEtag = "\"" + String(crc, HEX) + "\"";
	}

	xSemaphoreTake(textsMutex, portMAX_DELAY);
	texts = std::move(doc);
	etag = newEtag;
	xSemaphoreGive(textsMutex);
}

String tr(const char *english) {
	xSemaphoreTake(textsMutex, portMAX_DELAY);
	const char *translated = texts["clock"][english];
	String text(translated != NULL ? translated : english);
	xSemaphoreGive(textsMutex);

	if (translated != NULL) {
		// The displays' fonts only have ASCII
		static const char *const spelled[][2] = {
			{ "ä", "ae" }, { "ö", "oe" }, { "ü", "ue" }, { "Ä", "Ae" }, { "Ö", "Oe" }, { "Ü", "Ue" }, { "ß", "ss" }
		};
		for (auto &letter : spelled) {
			text.replace(letter[0], letter[1]);
		}
	}

	return text;
}

static void handleGet(AsyncWebServerRequest *request) {
	xSemaphoreTake(textsMutex, portMAX_DELAY);
	String tag = etag;
	xSemaphoreGive(textsMutex);

	AsyncWebServerResponse *response = notModified(request, tag);
	if (response == NULL) {
		response = LittleFS.exists(languageFile)
			? request->beginResponse(LittleFS, languageFile, "application/json")
			: request->beginResponse(200, "application/json", "{}");
	}
	addEtag(response, tag);
	request->send(response);
}

// The file arrives in pieces, which go straight to the filesystem as memory is short
static void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
	if (index == 0) {
		LittleFS.remove(uploadedFile);		// Left by an upload that was abandoned
	}
	if (total > maxFileSize || (index == 0 && fsFreeBytes() < total + 8192)) {
		return;
	}
	fs::File file = LittleFS.open(uploadedFile, index == 0 ? "w" : "a");
	if (file) {
		file.write(data, len);
		file.close();
	}
}

static void handlePost(AsyncWebServerRequest *request) {
	JsonDocument doc;
	bool ok = LittleFS.exists(uploadedFile) && readTexts(uploadedFile, doc) && LittleFS.rename(uploadedFile, languageFile);

	if (!ok) {
		LittleFS.remove(uploadedFile);
	}
	fsChanged();
	Language::load();
	weather->redraw();
	request->send(ok ? 200 : 400, "text/plain", ok ? "OK" : "That isn't a language file, or there's no space for it.");
}

static void handleDelete(AsyncWebServerRequest *request) {
	LittleFS.remove(languageFile);
	fsChanged();
	Language::load();
	weather->redraw();
	request->send(200, "text/plain", "OK");
}

void Language::begin(AsyncWebServer &server) {
	server.on("/language.json", HTTP_GET, handleGet);
	server.on("/language.json", HTTP_POST, handlePost, NULL, handleBody);
	server.on("/language.json", HTTP_DELETE, handleDelete);
}
