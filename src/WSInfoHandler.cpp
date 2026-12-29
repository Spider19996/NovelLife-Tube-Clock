#include <WSInfoHandler.h>
#include <AsyncWebSocket.h>
extern "C" {
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_heap_caps.h"
}

String sizeText(size_t bytes);	// main.cpp

// The running firmware's size, and the size of its partition
static void sketchSize(uint32_t &size, uint32_t &available) {
	// Verifying the image reads and hashes all of it, which takes a while,
	// and the running image can't change until the next restart
	static uint32_t imageSize = 0;
	static uint32_t partitionSize = 0;

	const esp_partition_t *running = esp_ota_get_running_partition();
	if (partitionSize == 0 && running) {
		esp_image_metadata_t data;
		const esp_partition_pos_t position = {
			.offset = running->address,
			.size = running->size,
		};
		data.start_addr = position.offset;
		esp_image_verify(ESP_IMAGE_VERIFY, &position, &data);
		imageSize = data.image_len;
		partitionSize = position.size;
	}

	size = imageSize;
	available = partitionSize;
}

void WSInfoHandler::handle(AsyncWebSocketClient *client, char *data) {
	JsonDocument doc;
	doc["type"] = "sv.init.info";
	JsonObject value = doc["value"].to<JsonObject>();

	const uint32_t heap = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
	value["esp_free_heap"] = sizeText(heap_caps_get_free_size(heap));
	value["esp_free_heap_min"] = sizeText(heap_caps_get_minimum_free_size(heap));
	value["esp_max_alloc_heap"] = sizeText(heap_caps_get_largest_free_block(heap));

	uint32_t size, available;
	sketchSize(size, available);
	value["esp_sketch_size"] = sizeText(size);
	value["esp_sketch_space"] = sizeText(available - size);

	value["wifi_ip_address"] = WiFi.localIP().toString();
	value["wifi_mac_address"] = WiFi.macAddress();
	value["wifi_ssid"] = WiFi.SSID();
	if (WiFi.isConnected()) {
		value["wifi_signal"] = String(WiFi.RSSI()) + " dBm";
	}

	addValues(value);

	String json;
	serializeJson(doc, json);
	client->text(json);
}
