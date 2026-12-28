#!/usr/bin/env node

/*
 * A test server
 */
'use strict';

var expressStaticGzip = require("express-static-gzip");
var express = require('express');
var http = require('http');
var ws = require('ws');
var multiparty = require('multiparty');

var app = new express();

var server = http.createServer(app);

var wss = new ws.Server({ server });

var wssConn;

app.use(function(req, res, next) {
    console.log(req.originalUrl);
    next();
});

app.use(expressStaticGzip("src"));

var uploadHandler = function (req, res) {
	var form = new multiparty.Form();
	
    form.parse(req, function(err, fields, files) {
		var status = 500;
		var msg = 'Upload failed';

		if (files.file[0] != 'undefined') {
			var fileName = files.file[0].originalFilename;
			var key = fileName.substring(0, fileName.indexOf('.'));
			console.log(fileName);
			state['3']['face_files'][key] = fileName;
			setTimeout(function sendUpdate() {
				sendFacesValues(wssConn);
			}, 200);			

			status = 200;
			msg = 'File uploaded';
		}

		res.status(status).send(msg);
    });
}

app.post('/upload_face', uploadHandler);

// The Backup page's backup and restore, roughly as SettingsBackup.cpp does them. Groups here are the
// pages, and values aren't checked. MOCK_AP=1 answers as if over the clock's access point.
var settingsPages = { clock: '1', leds: '2', faces: '3', mqtt: '4', network: '6', weather: '7', matrix: '8', buttons: '11' };
var settingsSecrets = ['web_password', 'mqtt_password', 'weather_token', 'ap_password'];
var settingsCareful = { hostname: 'hostname', web_user: 'login', web_password: 'login' };

var isSetting = function(key) {
	return !key.startsWith('set_icon_') && key != 'face_files';
}

var findSetting = function(name) {
	for (var group in settingsPages) {
		var page = settingsPages[group];
		if (isSetting(name) && Object.prototype.hasOwnProperty.call(state[page], name)) {
			return page;
		}
	}
	return null;
}

app.get('/settings.json', function (req, res) {
	var file = { file: 'EleksTubeIPS settings', format: 1, firmware: 'mock', clock: state['5'].description, clock_id: 'MOCK01', settings: {} };
	for (var group in settingsPages) {
		var values = file.settings[group] = {};
		var page = state[settingsPages[group]];
		Object.keys(page).filter(isSetting).forEach(function (key) {
			values[key] = settingsSecrets.indexOf(key) >= 0 ? '' : page[key];
		});
	}
	file.wifi = { ssid: state['5'].wifi_ssid, password: '' };
	// Named like the clock names it, with the date and time
	var now = new Date();
	var two = function (n) { return String(n).padStart(2, '0'); };
	var when = now.getFullYear() + '-' + two(now.getMonth() + 1) + '-' + two(now.getDate()) + '-' + two(now.getHours()) + two(now.getMinutes());
	res.set('Content-Disposition', 'attachment; filename="' + state['6'].hostname + '-settings-' + when + '.json"');
	res.type('application/json').send(JSON.stringify(file, null, 2));
});

app.post('/settings.json', express.json({ limit: '8kb' }), function (req, res) {
	var file = req.body;
	var onAP = process.env.MOCK_AP == '1';
	if (!file || !file.settings) {
		return res.json({ error: "That isn't a settings file from the clock. It has no settings in it." });
	}

	var report = { same_clock: file.clock_id == 'MOCK01', on_ap: onAP, warnings: [], changes: [], refused: [], skipped: [], kept: [], blank: [], unchanged: 0 };
	if (file.firmware != 'mock') {
		report.warnings.push('It was saved by firmware ' + file.firmware + ', and this clock has mock.');
	}
	if (!report.same_clock) {
		report.warnings.push("It's from another clock, so it only restores the settings that should differ between clocks if you switch them on below.");
	}

	var seen = {};
	var toChange = [];
	Object.keys(file.settings).forEach(function (group) {
		Object.keys(file.settings[group] || {}).forEach(function (name) {
			var page = findSetting(name);
			var value = file.settings[group][name];
			if (page === null) {
				report.skipped.push({ name: name, why: 'Not a setting on this clock' });
				return;
			}
			seen[name] = true;
			var secret = settingsSecrets.indexOf(name) >= 0;
			if (secret && (value === '' || value === '********')) {
				return;
			}
			if (value === state[page][name]) {
				report.unchanged++;
				return;
			}
			var change = { name: name };
			if (secret) {
				change.secret = true;
			} else {
				change.from = state[page][name];
				change.to = value;
			}
			if (settingsCareful[name]) {
				change.group = settingsCareful[name];
			}
			report.changes.push(change);
			toChange.push({ page: page, name: name, value: value });
		});
	});

	for (var group in settingsPages) {
		Object.keys(state[settingsPages[group]]).filter(isSetting).forEach(function (name) {
			if (!seen[name] && settingsSecrets.indexOf(name) < 0) {
				report.kept.push(name);
			}
		});
	}
	// Not a password for a login or broker that won't be used
	var resulting = function (name) {
		var change = toChange.find(function (change) { return change.name == name; });
		return change ? change.value : state[findSetting(name)][name];
	};
	settingsSecrets.forEach(function (name) {
		if (toChange.some(function (change) { return change.name == name; })) {
			return;
		}
		if (name == 'ap_password' || (name == 'web_password' && !resulting('web_user')) || (name == 'mqtt_password' && !resulting('mqtt_host'))) {
			return;
		}
		report.blank.push(name);
	});

	if (file.wifi) {
		report.wifi_ssid = file.wifi.ssid;
		if (!file.wifi.password) {
			if (onAP && file.wifi.ssid) {
				report.blank.push('wifi');
			}
		} else if (!onAP) {
			var current = state['5'].wifi_ssid;
			report.skipped.push({ name: 'wifi', why: file.wifi.ssid == current ?
				'The clock is already on ' + current + ". Wi-Fi is only changed over the clock's access point." :
				"Only changed over the clock's access point, so the clock stays on " + current + '.' });
		} else {
			report.changes.push({ name: 'wifi', to: file.wifi.ssid, secret: true, group: 'wifi' });
		}
	}

	if (req.query.apply && report.changes.length > 0) {
		toChange.forEach(function (change) {
			// A password or key is kept as the placeholder, as the web socket keeps them
			state[change.page][change.name] = settingsSecrets.indexOf(change.name) >= 0 ? '********' : change.value;
		});
		report.restart = true;
	}

	res.json(report);
});

app.use('/delete_face/', function (req, res) {
	console.log(req.path);
	if (req.method == 'DELETE') {
		if ('/blue_ribbon.tar.gz' == req.path) {
			res.send('File deleted');
			delete state['3']['face_files']['blue_ribbon'];
			setTimeout(function sendUpdate() {
				sendFacesValues(wssConn);
			}, 200);			
		} else {
			res.status(500).send("Delete failed");
		}
	} else {
		res.status(500).send("Unknown request");
	}
});

var language = {};
app.get('/language.json', function (req, res) { res.json(language); });
app.post('/language.json', express.json({ limit: '32kb' }), function (req, res) { language = req.body; res.send('OK'); });
app.delete('/language.json', function (req, res) { language = {}; res.send('OK'); });

var pages = {
		"type":"sv.init.menu",
		"value": [
			{"1": { "url" : "clock.html", "title" : "Clock" }},
			{"2": { "url" : "leds.html", "title" : "LEDs" }},
			{"3": { "url" : "faces.html", "title" : "Files" }},
			{"7": { "url" : "weather.html", "title" : "Weather" }},
			{"8": { "url" : "matrix.html", "title" : "Screen Saver" }},
			{"11": { "url" : "buttons.html", "title" : "Buttons" }},
			{"4": { "url" : "mqtt.html", "title" : "MQTT" }},
			{"6": { "url" : "network.html", "title" : "Network"}},
			{"10": { "url" : "backup.html", "title" : "Backup"}},
			{"5": { "url" : "info.html", "title" : "Info" }}
		]
	}

var secrets = ['web_password', 'ap_password', 'mqtt_password', 'weather_token'];
var redactSecrets = false;

var redactSecretValues = function(values) {
	if (!redactSecrets) {
		return values;
	}

	if (Array.isArray(values)) {
		return values.map(redactSecretValues);
	}

	if (values !== null && typeof values === 'object') {
		var redacted = {};
		Object.keys(values).forEach(function(key) {
			var value = values[key];
			var isSecret = secrets.indexOf(key) !== -1;
			var hasValue = typeof value === 'string' ? value.length > 0 : value !== null && typeof value !== 'undefined';
			redacted[key] = isSecret && hasValue
				? '*******'
				: redactSecretValues(value);
		});
		return redacted;
	}

	return values;
}

var sendValues = function(conn, type, values) {
	var json = JSON.stringify({
		type: type,
		value: redactSecretValues(values)
	});
	console.log(json);
	conn.send(json);
}

var sendPages = function(conn) {
	var json = JSON.stringify(pages);
	conn.send(json);
	console.log(json);
}

var sendClockValues = function(conn) {
	sendValues(conn, 'sv.init.clock', state[1]);
}

var sendLEDValues = function(conn) {
	sendValues(conn, 'sv.init.leds', state[2]);
}

var sendFacesValues = function(conn) {
	sendValues(conn, 'sv.init.faces', state[3]);
}

var sendWeatherValues = function(conn) {
	sendValues(conn, 'sv.init.weather', state[7]);
}

var sendInfoValues = function(conn) {
	sendValues(conn, 'sv.init.info', state[5]);
}

var sendMQTTValues = function(conn) {
	sendValues(conn, 'sv.init.mqtt', state[4]);
}

var sendNetwork = function(conn) {
	sendValues(conn, 'sv.init.network', state[6]);
}

var sendMatrix = function(conn) {
	sendValues(conn, 'sv.init.matrix', state[8]);
}

var connectionLog = "1798300000,0,1,0,0;1798310000,1,200,-78,14;1798320000,1,255,-55,3;1798330000,0,4,0,0;1798340000,1,201,-80,900;1798345000,2,0,-60,13;0,1,15,0,0;";

var state = {
	"1": {
		'time_or_date':  1,
		'date_format':  1,
		'time_format':  true,
		'leading_zero': false,
		'display_on':  10,
		'display_off':  20,
		'dimming': 1,
		'four_digit_display': 2,
		'brightness_config': 200,
		'display_cycle': 30,
		'time_zone': 'CET-1CEST,M3.5.0,M10.5.0/3',
		'face_tint': 1,
		'face_hue': 20,
		'face_saturation': 255,
		'face_value': 255,
		'slides_available': 'no',
		'set_icon_clock': 'Foo'
	},
	"2": {
		'led_pattern': 3,
		'breath_per_min': 7,
		'led_hue': 255,
		'led_saturation': 200,
		'led_value': 210,
		'set_icon_leds': 'Bar'
	},
	"3": {
		'set_icon_faces': 'Bletch',
		'clock_face': 'divergence',
		'weather_icons': 'yahoo',
		'face_files' : {
			'blue_ribbon': 'blue_ribbon.tar.gz',
			'divergence': 'divergence.tar.gz',
			'dots': 'dots.tar.gz',
			'blank': 'blank.tar.gz'
		},
		'file_set':'faces',	// Deliberately out of order
		'set_icon_weather': 'Bletch'
	},
	"4": {
		'mqtt_host' : "",
		'mqtt_port' : 1883,
		'mqtt_user' : "",
		'mqtt_password' : "",
		'connection_timeout' : 120,
		'ha_clock' : true,
		'ha_content' : true,
		'ha_leds' : true,
		'ha_matrix' : true,
		'ha_pictures' : false,
		'ha_clock_format' : false,
		'ha_displays' : false,
		'ha_animations' : false,
		'ha_weather' : false,
		'mqtt_status' : "<b class=status-off>Not connected</b>, no answer from the broker"
	},
	"5": {
		'description' : "IPSTube Clock With Hardware Dimming, Replacement Firmware",
		'esp_boot_version' : "1234",
		'esp_free_heap' : "5678",
		'esp_free_iram_heap' : "9012",
		'esp_sketch_size' : "90123",
		'esp_sketch_space' : "4567",
		'esp_flash_size' : "8901",
		'esp_chip_id' : "chip id",
		'wifi_ip_address' : "192.168.1.1",
		'wifi_mac_address' : "0E:12:34:56:78",
		'wifi_ssid' : "STC-Wonderful",
		'wifi_signal' : "-67 dBm"
	},
	"6": {
		'hostname' : 'localhost',
		'time_server' : 'pool.ntp.org',
		'web_user' : '',
		'web_password' : 'abcd2345',
		'ap_password' : 'secretsauce',
		'redact_passwords' : false,
		'log_connections' : false
	},
	"7": {
		"weather_token":"some token",
		"weather_status" : "<b class=status-on>Up to date</b>, fetched at 14:32",
		"weather_latitude":"21.2",
		"weather_longitude":"-37.1",
		"units":"imperial",
		'weather_text': 1,
		'weather_hue': 255,
		'weather_saturation': 200,
		'weather_value': 210,
		'set_icon_weather': 'To'
	},
	"8": {
		'screen_saver' : '1',
		'screen_saver_delay' : '53',
		'matrix_hue': 255,
		'matrix_saturation': 200,
		'matrix_value': 210,
		'set_icon_matrix': 'You'
	},
	"11": {
		'button_time': 1, 'button_time_hold': 0, 'button_time_twice': 0,
		'button_date': 2, 'button_date_hold': 0, 'button_date_twice': 0,
		'button_left': 0, 'button_left_hold': 0, 'button_left_twice': 0,
		'button_mode': 5, 'button_mode_hold': 8, 'button_mode_twice': 0,
		'button_right': 0, 'button_right_hold': 0, 'button_right_twice': 0,
		'button_power': 11, 'button_power_hold': 12, 'button_power_twice': 0
	}
}

var broadcastUpdate = function(conn, field, value) {
	var redactedValue = redactSecretValues({[field]: value})[field];
	var json = JSON.stringify({
		type: 'sv.update',
		value: {[field]: redactedValue}
	});
	console.log(json);
	try {
		conn.send(json);
	} catch (e) {
		console.log(e);
	}
}

var updateValue = function(conn, screen, pair) {
	console.log(screen);
	console.log(pair);
	var index = pair.indexOf(':');

	var key = pair.substring(0, index);
	var value = pair.substring(index+1);
	try {
		value = JSON.parse(value);
	} catch (e) {

	}

	if (key === 'redact_passwords') {
		redactSecrets = value === true || value === 'true';
		state[screen][key] = redactSecrets;
		broadcastUpdate(conn, key, redactSecrets);
		return;
	}

	if (redactSecrets && secrets.indexOf(key) !== -1 && value === '*******') {
		broadcastUpdate(conn, key, state[screen][key]);
		return;
	}

	state[screen][key] = value;

	broadcastUpdate(conn, key, state[screen][key]);
}

var updateHue = function(conn) {
	// var hue = state['2']['led_hue'];
	// hue = (hue + 5) % 256;
	// updateValue(conn, 2, "led_hue:" + hue);

	// var intensity = state['2']['led_value'];
	// intensity = (intensity + 2) % 256;
	// updateValue(conn, 2, "led_value:" + intensity);
	// var val = state['1']['time_or_date'];
	// val = (val + 1) % 3;
	// updateValue(conn, 1, "time_or_date:" + val)
}

wss.on('connection', function(conn) {
	wssConn = conn;

    console.log('connected');
	var hueTimer = setInterval(updateHue, 500, conn);

    //connection is up, let's add a simple simple event
	conn.on('message', function(data, isBinary) {

        //log the received message and send it back to the client
        console.log('received: %s', data);
        var message = isBinary ? data : data.toString();
    	var code = parseInt(message.substring(0, message.indexOf(':')));

    	switch (code) {
    	case 0:
    		sendPages(conn);
    		break;
    	case 1:
    		sendClockValues(conn);
    		break;
    	case 2:
    		sendLEDValues(conn);
    		break;
    	case 3:
    		sendFacesValues(conn);
    		break;
    	case 4:
    		sendMQTTValues(conn);
    		break;
    	case 5:
    		sendInfoValues(conn);
    		break;
    	case 6:
    		sendNetwork(conn);
    		break;
    	case 7:
    		sendWeatherValues(conn);
    		break;
    	case 8:
    		sendMatrix(conn);
    		break;
    	case 11:
    		sendValues(conn, 'sv.update', state[11]);
    		break;
    	case 9:
    		message = message.substring(message.indexOf(':')+1);
    		var screen = message.substring(0, message.indexOf(':'));
    		var pair = message.substring(message.indexOf(':')+1);
    		if (/^(get|clear)_connection_log:/.test(pair)) {
    			connectionLog = pair.indexOf('clear') === 0 ? '' : connectionLog;
    			sendValues(conn, 'sv.update', { connection_log: connectionLog });
    		} else if (pair.indexOf('get_weather:') === 0) {
    			// The clock takes several seconds too
    			state[7].weather_status = '<b class=status-busy>Fetching...</b>';
    			sendValues(conn, 'sv.update', { weather_status: state[7].weather_status });
    			setTimeout(function() {
    				state[7].weather_status = '<b class=status-on>Up to date</b>, fetched at ' + new Date().toTimeString().substring(0, 5);
    				sendValues(conn, 'sv.update', { weather_status: state[7].weather_status });
    			}, 6000);
    			break;
    		}
    		updateValue(conn, screen, pair);
    		break;
    	}
    });

	conn.on('close', function() {
		clearInterval(hueTimer);
	});
});

//start our server
server.listen(process.env.PORT || 8080, function() {
    console.log('Server started on port' + server.address().port + ':)');
});

