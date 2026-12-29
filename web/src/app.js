// The whole web UI. "tabs" at the end says what's on it: each tab has the numbers of the clock's settings that
// it asks for, in wsHandlers in main.cpp, and its sections of rows. A row's control has the name of its setting.

const values = {};	// The clock's settings, as it last sent them
const updaters = [];	// Each shows them in a part of the page
let socket;

// ---- The connection to the clock

function send(message) {
	if (socket && socket.readyState == 1) {
		socket.send(message);
	}
}

// 8 is the screen saver's settings, which don't stop it, so it can be watched while they change
function set(name, value) {
	values[name] = value;
	send(`9:${/^(matrix|screen)_/.test(name) ? 8 : 1}:${name}:${value}`);
	update();
}

// For sliders: the last value, at most ten times a second
const waiting = {};
function setSoon(name, value) {
	if (!(name in waiting)) {
		setTimeout(() => {
			set(name, waiting[name]);
			delete waiting[name];
		}, 100);
	}
	waiting[name] = value;
}

function update() {
	updaters.forEach((updater) => updater());
}

function showState(text, className) {
	$("#state").textContent = text;
	$("#state").className = className;
}

// The connection stays open for minutes when the clock hangs or loses its power, so this asks it for something
// small every 10 seconds
let answered = true;
setInterval(() => {
	if (socket.readyState == 1 && !document.hidden) {
		if (!answered) {
			showState("Keine Antwort", "status-off");
		}
		answered = false;
		send("8:");
	}
}, 10000);

function connect() {
	socket = new WebSocket(`ws://${location.host}/ws`);
	socket.onopen = () => {
		answered = true;
		showTab();
	};
	socket.onmessage = (event) => {
		answered = true;
		showState("Verbunden", "status-on");
		const news = JSON.parse(event.data).value;
		if ("connection_log" in news) {
			if (askedForLog) {	// Every browser gets it
				showLog(news.connection_log);
			}
			askedForLog = false;
			delete news.connection_log;
		}
		Object.assign(values, news);
		update();
	};
	socket.onclose = () => {
		showState("Verbinde ...", "status-busy");
		// The password was set or changed, so this shows the login page
		fetch("/favicon.svg", { cache: "no-store" }).then((response) => response.status == 401 && location.reload()).catch(() => {});
		setTimeout(connect, 2000);
	};
}

// ---- Parts of the page

const $ = (selector) => document.querySelector(selector);

// An element with its properties, such as { onclick: ... }, and what's in it
function make(tag, properties, ...content) {
	const element = Object.assign(document.createElement(tag), properties);
	element.append(...content.flat().filter((part) => part != null));
	return element;
}

let toastTimer;
function toast(text) {
	$("#toast").textContent = text;
	$("#toast").className = "on";
	clearTimeout(toastTimer);
	toastTimer = setTimeout(() => $("#toast").className = "", 4000);
}

// "when" says whether the row shows at the moment
function row(label, controls, help, when) {
	const element = make("div", { className: "row" }, make("div", {}, label, help && make("small", {}, help)), controls);
	element.querySelectorAll("input, select").forEach((control) => control.ariaLabel = label);
	if (when) {
		updaters.push(() => element.hidden = !when());
	}
	return element;
}

const link = (text, href) => make("a", { href, target: "_blank", rel: "noopener" }, text);
const button = (text, onclick, className = "") => make("button", { onclick, className }, text);

function toggle(name, label, help, control) {
	const input = make("input", { type: "checkbox", onchange: () => set(name, input.checked) });
	updaters.push(() => input.checked = values[name]);
	return row(label, control ? make("div", { className: "buttons" }, control, input) : input, help);
}

function slider(name, label, min, max, help, when) {
	const input = make("input", { type: "range", min, max, oninput: () => setSoon(name, number.value = input.value) });
	const number = make("input", {
		type: "number", min, max,
		onchange: () => {
			input.value = number.value || values[name];	// Which keeps it in the range
			setSoon(name, number.value = input.value);
		}
	});
	updaters.push(() => {
		if (!(name in waiting) && number != document.activeElement) {	// Not while it's being changed
			number.value = input.value = values[name];
		}
	});
	return row(label, [input, number], help, when);
}

// A few options side by side, given as { value: text }
function pick(name, label, options, help, when) {
	const buttons = Object.entries(options).map(([value, text]) => {
		const element = button(text, () => set(name, value));
		updaters.push(() => element.className = String(values[name]) == value ? "on" : "");
		return element;
	});
	return row(label, make("div", { className: "pick" }, buttons), help, when);
}

function list(name, options) {
	const select = make("select", { onchange: () => set(name, select.value) }, options());
	updaters.push(() => select.value = values[name]);
	return select;
}

const option = (value, text) => make("option", { value }, text);

// A password's field, with an eye that shows and hides it
function secret(input) {
	const eye = button("", () => {
		const shown = input.type == "text";
		input.type = shown ? "password" : "text";
		eye.className = shown ? "eye" : "eye on";
		eye.ariaLabel = shown ? "Anzeigen" : "Verbergen";
	}, "eye");
	eye.ariaLabel = "Anzeigen";
	eye.innerHTML = '<svg viewBox="0 0 24 24"><path d="M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/><path class="slash" d="M4 20 20 4"/></svg>';
	input.type = "password";
	input.autocomplete = "new-password";
	return make("div", { className: "secret" }, input, eye);
}

// Sent when it's done and matches the pattern. The clock only sends a placeholder for passwords.
function text(name, label, help, { pattern = ".*", ...properties } = {}, when) {
	const input = make("input", { autocomplete: "off", maxLength: 63, pattern, ...properties });
	const isSecret = properties.type == "password";
	const element = row(label, isSecret ? secret(input) : input, help, when);
	input.onchange = () => {
		const valid = input.checkValidity();
		element.firstChild.classList.toggle("bad", !valid);
		if (valid) {
			set(name, input.value);
		} else {
			toast("Ungültiger Wert");
		}
	};
	updaters.push(() => {
		if (input != document.activeElement && !element.querySelector(".bad")) {	// Not over something to correct
			input.value = values[name] ?? "";
		}
	});
	if (isSecret) {
		input.onfocus = () => input.select();	// So typing replaces the placeholder
	}
	return element;
}

const info = (label, name) => {
	const value = make("div", { className: "text" });
	updaters.push(() => value.textContent = values[name]);
	return row(label, value, "", () => values[name] != null && values[name] !== "");
};

// The clock's own HTML, which colors a word or two
function status(label, name, control) {
	const value = make("div", { className: "text" });
	updaters.push(() => value.innerHTML = values[name] || "");
	return row(label, [value, control]);
}

// ---- Colors: hue, saturation and value in settings of their own, from 0 to 255

function toHex(hue, saturation) {
	const part = (n) => {
		const k = (n + hue * 6 / 255) % 6;
		return Math.round(255 - saturation * Math.max(0, Math.min(k, 4 - k, 1))).toString(16).padStart(2, "0");
	};
	return "#" + part(5) + part(3) + part(1);
}

function fromHex(hex) {
	const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.substr(i, 2), 16));
	const max = Math.max(r, g, b);
	const range = max - Math.min(r, g, b);
	const hue = !range ? 0 : max == r ? (g - b) / range + 6 : max == g ? (b - r) / range + 2 : (r - g) / range + 4;
	return [Math.round(hue % 6 * 255 / 6), max ? Math.round(range * 255 / max) : 0];
}

// The brightness has a slider of its own, so the color is shown at its brightest. Where "hasHue" says no, the
// clock goes through all the hues, so there's only the saturation to choose.
function color(prefix, label, help, when = () => true, hasHue = () => true) {
	const input = make("input", {
		type: "color",
		oninput: () => {
			const [hue, saturation] = fromHex(input.value);
			setSoon(prefix + "_hue", hue);
			setSoon(prefix + "_saturation", saturation);
		}
	});
	updaters.push(() => {
		if (!(prefix + "_hue" in waiting)) {
			input.value = toHex(+values[prefix + "_hue"] || 0, +values[prefix + "_saturation"] || 0);
		}
	});
	return [
		row(label, input, help, () => when() && hasHue()),
		slider(prefix + "_saturation", "Sättigung", 0, 255, "Niedrig = blasser", () => when() && !hasHue()),
		slider(prefix + "_value", "Helligkeit der Farbe", 0, 255, "", when)
	];
}

// ---- Weather: the place

// The browser asks Photon, which searches OpenStreetMap, as OpenWeatherMap mixes up villages with the towns
// they belong to. The clock only gets and stores the coordinates.
function placeSearch() {
	const input = make("input", { placeholder: "Ort oder PLZ", maxLength: 60 });
	input.onkeydown = (event) => {
		if (event.key == "Enter") {
			search();
		}
	};
	const results = make("div", { className: "wide buttons" });
	const here = make("small");
	updaters.push(() => here.textContent = `Gespeichert: ${values.weather_latitude}, ${values.weather_longitude}`);

	// What counts as a place, and how much nearer than a hamlet it counts for its size
	const sizes = { city: 50, town: 10, municipality: 5, village: 2, borough: 2, suburb: 2, quarter: 1, neighbourhood: 1, hamlet: 1, postcode: 1 };

	// Germany first, then near where the clock is now
	function rank(place) {
		const north = place.latitude - values.weather_latitude;
		const east = (place.longitude - values.weather_longitude) * Math.cos(values.weather_latitude * Math.PI / 180);
		return (place.countrycode == "DE" ? 0 : 1000) + Math.hypot(north, east) / sizes[place.osm_value];
	}

	// Postcode and place, and the town it belongs to, as there are many villages of the same name
	function describe(place) {
		const isPostcode = place.osm_value == "postcode";
		const name = isPostcode ? place.city : place.name;
		const postcode = isPostcode ? place.name : place.postcode;
		const town = place.city || (postcode ? "" : place.county);
		return [[postcode, name].filter(Boolean).join(" "), town != name && town, place.countrycode != "DE" && place.country].filter(Boolean).join(", ");
	}

	async function search() {
		const wanted = input.value.trim().toLowerCase();
		if (!wanted) {
			return;
		}
		results.replaceChildren("Suche ...");
		try {
			const answer = await (await fetch("https://photon.komoot.io/api/?lang=de&limit=50&osm_tag=place&q=" + encodeURIComponent(wanted))).json();
			let places = answer.features.map(({ properties, geometry: { coordinates: [longitude, latitude] } }) => ({ ...properties, longitude, latitude }));
			places = places.filter((place) => sizes[place.osm_value]);
			// Not Rotterdam for Rott, unless there's nothing else
			const exact = places.filter((place) => (place.name || "").toLowerCase() == wanted);
			const found = new Map();
			(exact.length ? exact : places).sort((a, b) => rank(a) - rank(b)).forEach((place) => {
				const name = describe(place);
				if (!found.has(name)) {
					found.set(name, place);
				}
			});
			results.replaceChildren(...[...found].slice(0, 6).map(([name, place]) => button(name, () => {
				set("weather_latitude", place.latitude.toFixed(4));
				set("weather_longitude", place.longitude.toFixed(4));
				input.value = name;
				results.replaceChildren();
			})));
			if (!found.size) {
				results.append("Nichts gefunden");
			}
		} catch (e) {
			results.replaceChildren("Die Ortssuche ist nicht erreichbar");
		}
	}

	const element = row("Ort", [input, button("Suchen", search), results]);
	element.firstChild.append(here);
	return element;
}

// ---- Files

function files() {
	const box = make("div");
	let shown;
	updaters.push(() => {
		const setting = values.file_set == "weather" ? "weather_icons" : "clock_face";
		const now = JSON.stringify([values.face_files, values[setting]]);
		if (now == shown) {
			return;
		}
		shown = now;
		box.replaceChildren(...Object.entries(values.face_files || {}).map(([name, size]) => {
			const used = name == values[setting];
			return make("div", { className: used ? "row file on" : "row file" },
				make("b", { onclick: () => set(setting, name) }, name.replace(/_/g, " "), make("small", {}, size)),
				make("div", { className: "buttons" },
					button(used ? "Aktiv" : "Benutzen", () => set(setting, name)),
					button("Löschen", () => confirm(`${name} löschen?`) && request(`/delete_face/${encodeURIComponent(name)}.tar.gz`, { method: "DELETE" }))));
		}));
		(box.querySelector(".on button") || {}).disabled = true;
	});
	return box;
}

function request(url, options) {
	return fetch(url, options).then((response) => response.text()).then(toast).catch(() => toast("Fehlgeschlagen"));
}

// Opens a file dialog, and takes files that are dropped on it
function uploadButton() {
	async function upload(files) {
		for (const file of files) {	// One by one, as the clock can't take several at once
			if (!file.name.endsWith(".tar.gz")) {
				toast("Nur .tar.gz-Dateien");
				continue;
			}
			const body = new FormData();
			body.append("file", file);
			toast("Wird hochgeladen ...");
			await request("/upload_face", { method: "POST", body });
		}
	}

	const input = make("input", {
		type: "file", accept: ".gz",
		onchange: () => {
			upload([...input.files]);
			input.value = "";
		}
	});
	const space = make("small");
	updaters.push(() => space.textContent = `${values.fs_free || "?"} frei`);
	const element = button("Hochladen", () => input.click(), "main");
	element.append(space);

	const mark = (on) => element.classList.toggle("drop", on);
	element.ondragenter = () => mark(true);
	element.ondragleave = () => mark(false);
	element.ondrop = (event) => {
		mark(false);
		upload([...event.dataTransfer.files]);
	};
	// Or the browser opens the file instead of the page, also when it's dropped next to the button
	["dragover", "drop"].forEach((type) => addEventListener(type, (event) => event.dataTransfer.types.includes("Files") && event.preventDefault()));
	return element;
}

// ---- Buttons. The numbers match ButtonAction in ButtonActions.h.

const actions = {
	"Anzeige": { 1: "Uhrzeit zeigen", 2: "Datum zeigen", 3: "Wetter zeigen", 5: "Nächste Anzeige", 6: "Vorherige Anzeige", 7: "Wechsel an/aus", 12: "Displays an/aus", 13: "Heller", 14: "Dunkler" },
	"Dateien": { 8: "Menü öffnen", 9: "Nächstes Ziffernblatt", 10: "Vorheriges Ziffernblatt" },
	"LEDs": { 15: "LEDs an/aus", 16: "Nächstes Muster", 17: "Nächste Farbe", 18: "LEDs heller", 19: "LEDs dunkler" },
	"Uhrzeit": { 20: "Nächste Ziffernanzahl", 21: "12/24 Stunden", 22: "Führende Null an/aus" },
	"Sonstiges": { 28: "Wetter jetzt abrufen", 11: "Bildschirmschoner starten", 26: "Nächste Matrix-Farbe", 29: "IP-Adresse zeigen" }
};

const actionOptions = () => Object.entries(actions).map(([label, group]) =>
	make("optgroup", { label }, Object.entries(group).map(([value, text]) => option(value, text))));

// From left to right. They have no names on them, so they're numbered.
const keys = ["time", "date", "left", "mode", "right", "power"];
const gestures = { "": "drücken", _hold: "halten", _twice: "zweimal drücken" };

// What's assigned, and a form to assign more
function buttonRows() {
	const isFree = (key, gesture) => !+values[`button_${key}${gesture}`];
	const assigned = keys.flatMap((key, i) => Object.entries(gestures).map(([gesture, text]) => {
		const name = `button_${key}${gesture}`;
		return row(`Taste ${i + 1} ${text}`, make("div", { className: "buttons" }, list(name, actionOptions), button("Löschen", () => set(name, 0))),
			"", () => !isFree(key, gesture));
	}));

	let adding = false;
	const show = (on) => {
		adding = on;
		update();
	};
	const key = make("select", { onchange: update }, keys.map((name, i) => option(name, `Taste ${i + 1}`)));
	const gesture = make("select", {}, Object.entries(gestures).map(([value, text]) => option(value, text)));
	const action = make("select", {}, actionOptions());
	const isOpen = () => adding;
	const firstFree = (select) => {
		if (select.selectedIndex < 0 || select.selectedOptions[0].disabled) {
			select.selectedIndex = [...select.options].findIndex((choice) => !choice.disabled);
		}
	};
	updaters.push(() => {	// Only what's free can be chosen
		[...key.options].forEach((choice) => choice.disabled = !Object.keys(gestures).some((name) => isFree(choice.value, name)));
		firstFree(key);
		[...gesture.options].forEach((choice) => choice.disabled = !isFree(key.value, choice.value));
		firstFree(gesture);
	});

	const add = button("Hinzufügen", () => show(true), "main");
	updaters.push(() => add.hidden = adding || [...key.options].every((choice) => choice.disabled));

	return [
		add,
		row("Taste", key, "Von links gezählt", isOpen),
		row("Art", gesture, "", isOpen),
		row("Aktion", action, "", isOpen),
		row("", make("div", { className: "buttons" }, button("Abbrechen", () => show(false)), button("Speichern", () => {
			adding = false;
			set(`button_${key.value}${gesture.value}`, action.value);
		}, "main")), "", isOpen),
		...assigned
	];
}

// ---- Time zone

// The countries that use each rule for the time. Those with several have one place for each. Made
// from the tz database's zone.tab, and the last line of each of its zones.
const zoneRules = {
	'<+00>0': 'MA',
	'<+0330>-3:30': 'IR',
	'<+03>-3': 'BH BY IQ JO KW QA SA SY TR YE',
	'<+0430>-4:30': 'AF',
	'<+04>-4': 'AE AM AZ GE MU OM RE RU:Astrakhan SC',
	'<+0530>-5:30': 'LK',
	'<+0545>-5:45': 'NP',
	'<+05>-5': 'KZ MV RU:Yekaterinburg TF TJ TM UZ',
	'<+0630>-6:30': 'CC MM',
	'<+06>-6': 'BD BT CN:Urumqi IO KG RU:Omsk',
	'<+07>-7': 'CX KH LA MN:Hovd RU:Novosibirsk TH VN',
	'<+0845>-8:45': 'AU:Eucla',
	'<+08>-8': 'BN MN:Ulaanbaatar MY RU:Irkutsk SG',
	'<+09>-9': 'PW RU:Chita TL',
	'<+1030>-10:30<+11>-11,M10.1.0,M4.1.0': 'AU:Lord_Howe',
	'<+10>-10': 'FM:Chuuk PG:Port_Moresby RU:Vladivostok',
	'<+11>-11': 'FM:Pohnpei NC PG:Bougainville RU:Magadan SB VU',
	'<+11>-11<+12>,M10.1.0,M4.1.0/3': 'NF',
	'<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45': 'NZ:Chatham',
	'<+12>-12': 'FJ KI:Tarawa MH NR RU:Kamchatka TV WF',
	'<+13>-13': 'KI:Kanton TK TO WS',
	'<+14>-14': 'KI:Kiritimati',
	'<-01>1': 'CV',
	'<-01>1<+00>,M3.5.0/0,M10.5.0/1': 'PT:Azores',
	'<-02>2': 'BR:Noronha GS',
	'<-02>2<-01>,M3.5.0/-1,M10.5.0/0': 'GL:Nuuk',
	'<-03>3': 'AR BR:Sao_Paulo CL:Punta_Arenas FK GF PY SR UY',
	'<-03>3<-02>,M3.2.0,M11.1.0': 'PM',
	'<-04>4': 'BO BR:Manaus GY VE',
	'<-04>4<-03>,M9.1.6/24,M4.1.6/24': 'CL:Santiago',
	'<-05>5': 'BR:Rio_Branco CO EC:Guayaquil PE',
	'<-06>6': 'EC:Galapagos',
	'<-06>6<-05>,M9.1.6/22,M4.1.6/22': 'CL:Easter',
	'<-08>8': 'PN',
	'<-0930>9:30': 'PF:Marquesas',
	'<-09>9': 'PF:Gambier',
	'<-10>10': 'CK PF:Tahiti',
	'<-11>11': 'NU',
	'ACST-9:30': 'AU:Darwin',
	'ACST-9:30ACDT,M10.1.0,M4.1.0/3': 'AU:Adelaide',
	'AEST-10': 'AU:Brisbane',
	'AEST-10AEDT,M10.1.0,M4.1.0/3': 'AU:Sydney',
	'AKST9AKDT,M3.2.0,M11.1.0': 'US:Anchorage',
	'AST4': 'AG AI AW BB BL BQ CA:Blanc-Sablon CW DM DO GD GP KN LC MF MQ MS PR SX TT VC VG VI',
	'AST4ADT,M3.2.0,M11.1.0': 'BM CA:Halifax GL:Thule',
	'AWST-8': 'AU:Perth',
	'CAT-2': 'BI BW CD:Lubumbashi MW MZ NA RW SD SS ZM ZW',
	'CET-1': 'DZ TN',
	'CET-1CEST,M3.5.0,M10.5.0/3': 'AD AL AT BA BE CH CZ DE DK ES:Madrid FR GI HR HU IT LI LU MC ME MK MT NL NO PL RS SE SI SJ SK SM VA',
	'CST-8': 'CN:Shanghai MO TW',
	'CST5CDT,M3.2.0/0,M11.1.0/1': 'CU',
	'CST6': 'BZ CA:Edmonton CR GT HN MX:Mexico_City NI SV',
	'CST6CDT,M3.2.0,M11.1.0': 'CA:Resolute MX:Matamoros US:Chicago',
	'ChST-10': 'GU MP',
	'EAT-3': 'DJ ER ET KE KM MG SO TZ UG YT',
	'EET-2': 'LY RU:Kaliningrad',
	'EET-2EEST,M3.4.4/50,M10.4.4/50': 'PS',
	'EET-2EEST,M3.5.0/0,M10.5.0/0': 'LB',
	'EET-2EEST,M3.5.0/3,M10.5.0/4': 'AX BG CY EE FI GR LT LV MD RO UA:Kyiv',
	'EET-2EEST,M4.5.5/0,M10.5.4/24': 'EG',
	'EST5': 'CA:Winnipeg JM KY MX:Cancun PA',
	'EST5EDT,M3.2.0,M11.1.0': 'BS CA:Toronto HT TC US:New_York',
	'GMT0': 'BF CI GH GL:Danmarkshavn GM GN GW IS LR ML MR SH SL SN ST TG',
	'GMT0BST,M3.5.0/1,M10.5.0': 'GB GG IM JE',
	'GMT0IST,M3.5.0/1,M10.5.0': 'IE',
	'HKT-8': 'HK',
	'HST10': 'US:Honolulu',
	'HST10HDT,M3.2.0,M11.1.0': 'US:Adak',
	'IST-2IDT,M3.4.4/26,M10.5.0': 'IL',
	'IST-5:30': 'IN',
	'JST-9': 'JP',
	'KST-9': 'KP KR',
	'MSK-3': 'RU:Moscow UA:Simferopol',
	'MST7': 'CA:Vancouver MX:Mazatlan US:Phoenix',
	'MST7MDT,M3.2.0,M11.1.0': 'CA:Cambridge_Bay MX:Ciudad_Juarez US:Denver',
	'NST3:30NDT,M3.2.0,M11.1.0': 'CA:St_Johns',
	'NZST-12NZDT,M9.5.0,M4.1.0/3': 'NZ:Auckland',
	'PKT-5': 'PK',
	'PST-8': 'PH',
	'PST8PDT,M3.2.0,M11.1.0': 'MX:Tijuana US:Los_Angeles',
	'SAST-2': 'LS SZ ZA',
	'SST11': 'AS',
	'WAT-1': 'AO BJ CD:Kinshasa CF CG CM GA GQ NE NG TD',
	'WET0WEST,M3.5.0/1,M10.5.0': 'ES:Canary FO PT:Lisbon',
	'WIB-7': 'ID:Jakarta',
	'WIT-9': 'ID:Jayapura',
	'WITA-8': 'ID:Makassar'};

// Many countries share a rule, so it shows the one chosen here before, or else the browser's
function timeZone() {
	const names = new Intl.DisplayNames(["de"], { type: "region" });
	const places = Object.entries(zoneRules).flatMap(([rule, codes]) => codes.split(" ").map((code) => {
		const [country, city] = code.split(":");
		return { code, rule, name: names.of(country) + (city ? ", " + city.replace(/_/g, " ") : "") };
	})).sort((a, b) => a.name.localeCompare(b.name, "de"));

	const select = make("select", {
		onchange: () => {
			const place = places.find(({ code }) => code == select.value);
			if (place) {
				localStorage.zone = place.code;
				set("time_zone", place.rule);
			}
		}
	}, option("", "Andere"), places.map(({ code, name }) => option(code, name)));
	const same = () => places.filter(({ rule }) => rule == values.time_zone);
	updaters.push(() => {
		const home = localStorage.zone || new Intl.Locale(navigator.language).maximize().region;
		select.value = (same().find(({ code }) => code == home) || same()[0] || { code: "" }).code;
	});
	return [
		row("Zeitzone", select, "Für Uhrzeit und Sommerzeit"),
		text("time_zone", "Zeitzonen-Regel", link("Liste der Regeln", "https://github.com/nayarsystems/posix_tz_db/blob/master/zones.csv"), { maxLength: 80 }, () => !same().length)
	];
}

// ---- Connection log

const logDialog = make("dialog");
let askedForLog = false;
function askForLog(what) {
	askedForLog = true;
	send(`9:1:${what}_connection_log:`);
}

function showLog(log) {
	const starts = { 1: "Strom eingeschaltet", 2: "zurückgesetzt", 3: "Neustart durch die Uhr", 4: "abgestürzt", 5: "hing fest", 6: "hing fest", 7: "hing fest", 9: "Stromversorgung zu schwach" };
	const losses = { 8: "von der Uhr getrennt", 200: "kein Signal vom Router", 201: "Netzwerk nicht gefunden", 255: "die Uhr konnte nicht senden" };
	const lines = log.split(";").filter(Boolean).reverse().map((line) => {
		const [time, event, reason, signal, seconds] = line.split(",").map(Number);
		const when = time ? new Date(time * 1000).toLocaleString("de", { dateStyle: "short", timeStyle: "short" }) + " " : "";
		if (event == 0) {
			return `${when}Gestartet, ${starts[reason] || "Grund " + reason}`;
		}
		return when + (event == 2 ? "MQTT-Verbindung verloren" : "WLAN verloren, " + (losses[reason] || (reason < 10 ? "vom Router getrennt" : "Grund " + reason)))
			+ (signal ? `, Signal ${signal} dBm` : "")
			+ (!seconds ? ", nicht wiedergekommen" : seconds < 120 ? `, nach ${seconds} s wieder da` : `, nach ${Math.round(seconds / 60)} min wieder da`);
	});
	logDialog.replaceChildren(...(lines.length ? lines : ["Leer"]).map((line) => make("p", {}, line)),
		make("div", { className: "buttons" }, button("Schließen", () => logDialog.close()), lines.length ? button("Leeren", () => askForLog("clear")) : null));
	if (!logDialog.open) {
		logDialog.showModal();
	}
}

// ---- Restoring settings: the clock says what a file would change, then gets it again to restore, without what
// was switched off and with the passwords typed in. See SettingsBackup.cpp.

const restoreGroups = { hostname: "Hostname", address: "Feste IP-Adresse", login: "Passwort der Weboberfläche", wifi: "WLAN" };
const secretNames = { web_password: "Passwort der Weboberfläche", mqtt_password: "MQTT-Passwort", weather_token: "Wetter-API-Schlüssel", wifi: "WLAN-Passwort" };

function restoreRows() {
	const box = make("div");
	const input = make("input", { type: "file", accept: ".json", hidden: true, onchange: check });

	const say = (message, className) => box.replaceChildren(make("div", { className: "row" }, make("div", { className }, message)));
	const post = (file, apply) => fetch("/settings.json" + (apply ? "?apply=1" : ""), {
		method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(file)
	}).then((response) => response.json());

	async function check() {
		try {
			const file = JSON.parse(await input.files[0].text());
			input.value = "";
			const report = await post(file);
			if (report.error) {
				say(report.error, "bad");
			} else {
				showReport(file, report);
			}
		} catch (e) {
			say("Das ist keine Einstellungsdatei der Uhr", "bad");
		}
	}

	function showReport(file, { changes, blank, same_clock, warnings, unchanged, refused, skipped, kept }) {
		const groups = {};	// Its switch, for each group the file would change
		const typed = {};
		const describe = ({ name, from, to, secret }) => make("small", {}, name + (secret ? "" : `: ${from} → ${to}`));
		const why = ({ name, why }) => make("small", {}, `${name}: ${why}`);
		const rows = [make("div", { className: "row" }, make("div", {},
			`${changes.length} Änderungen, ${unchanged} gleich`,
			warnings.map((warning) => make("small", { className: "bad" }, warning)),
			changes.filter(({ group }) => !group).map(describe)))];

		Object.entries(restoreGroups).forEach(([group, label]) => {
			const mine = changes.filter((change) => change.group == group);
			if (mine.length) {
				groups[group] = make("input", { type: "checkbox", checked: same_clock || group == "wifi" });
				rows.push(row(label, groups[group], mine.map(describe)));
			}
		});
		blank.forEach((name) => {
			typed[name] = make("input");
			rows.push(row(secretNames[name] || name, secret(typed[name]), "Leer = bleibt"));
		});
		const left = [...refused, ...skipped].map(why);
		if (kept.length) {
			left.push(make("small", {}, "Nicht in der Datei: " + kept.join(", ")));
		}
		if (left.length) {
			rows.push(make("div", { className: "row" }, make("div", {}, "Bleibt, wie es ist", left)));
		}

		rows.push(row("", make("div", { className: "buttons" }, button("Abbrechen", () => box.replaceChildren()), button("Anwenden", async () => {
			const remove = (name) => Object.values(file.settings).forEach((group) => delete group[name]);
			changes.filter(({ group }) => group && !groups[group].checked).forEach(({ name }) => name == "wifi" ? delete file.wifi : remove(name));
			Object.entries(typed).filter(([, { value }]) => value).forEach(([name, { value }]) => {
				if (name == "wifi") {
					file.wifi.password = value;
				} else {
					remove(name);
					file.settings.typed = { ...file.settings.typed, [name]: value };
				}
			});
			say("Wird wiederhergestellt ...");
			try {
				const result = await post(file, true);
				say(result.error || (!result.restart ? "Nichts zu ändern" : "Wiederhergestellt, die Uhr startet neu." +
					(result.on_ap ? " Das Setup-WLAN geht dabei aus. Die neue Adresse steht auf den Displays." : "")), result.error && "bad");
			} catch (e) {
				say("Wiederherstellen fehlgeschlagen", "bad");
			}
		}, "main"))));
		box.replaceChildren(...rows);
	}

	return [row("Wiederherstellen", [input, button("Datei auswählen", () => input.click())], "Zeigt erst, was sich ändert"), box];
}

// ---- What's where

const ledPattern = (...patterns) => () => patterns.includes(+values.led_pattern);
const printable = "[ -~]*";
const weatherButton = button("Abrufen", () => set("get_weather", ""));
updaters.push(() => weatherButton.disabled = /status-busy/.test(values.weather_status));

const tabs = {
	"Uhr": [[1, 7], {
		"Anzeige": () => [
			pick("time_or_date", "Inhalt", { 0: "Uhrzeit", 1: "Datum", 2: "Wetter" }, "Was die Uhr gerade zeigt"),
			slider("display_cycle", "Automatischer Wechsel", 0, 240, "Sekunden je Inhalt, 0 = aus"),
			slider("brightness_config", "Helligkeit", 10, 255, "Nur Displays, nicht LEDs")
		],
		"Uhrzeit": () => [
			pick("four_digit_display", "Ziffern", { 0: "Sechs", 1: "Vier + Wetter" }, "Sechs = mit Sekunden"),
			pick("hour_format", "Format", { false: "24 h", true: "12 h" }),
			toggle("leading_zero", "Führende Null", "09:05 statt 9:05")
		],
		"Ziffernfarbe": () => [
			pick("face_tint", "Farbe", { 0: "Original", 1: "Eine", 2: "Regenbogen", 3: "Zufällig" }, "Für Uhrzeit und Datum"),
			color("face", "Eigene Farbe", "Gilt für alle Ziffern", () => values.face_tint == 1)
		],
		"Wetter": () => [
			color("weather", "Schrift", "Auch für einfarbige Symbole"),
			toggle("weather_background", "Hintergrund", "Je Ziffernblatt gemerkt")
		]
	}],
	"LEDs": [[2], {
		"Beleuchtung": () => [
			row("Muster", list("led_pattern", () => Object.entries({ 0: "Aus", 2: "Dauerhaft", 3: "Regenbogen", 4: "Puls", 5: "Atmen", 6: "Polarlicht" }).map(([value, text]) => option(value, text)))),
			slider("breath_per_min", "Tempo", 1, 20, "Höher = schneller", ledPattern(3, 4, 5, 6)),
			slider("hue_per_led", "Farbabstand", 1, 10, "Höher = mehr Farben gleichzeitig", ledPattern(6)),
			color("led", "Farbe", "", ledPattern(2, 3, 4, 5, 6), ledPattern(2, 4, 5))
		]
	}],
	"Matrix": [[8], {
		"Matrix": () => [
			slider("screen_saver_delay", "Startet nach", 0, 120, "Minuten ohne Bedienung, 0 = nie"),
			slider("matrix_speed", "Tempo", 1, 50, "Bilder pro Sekunde"),
			toggle("matrix_hue_cycling", "Farbwechsel", "Durchläuft alle Farben"),
			slider("matrix_hue_cycle_time", "Dauer", 1, 1200, "Sekunden für einen Durchlauf", () => values.matrix_hue_cycling),
			color("matrix", "Farbe", "", undefined, () => !values.matrix_hue_cycling)
		]
	}],
	"Dateien": [[3], {
		"Dateien": () => [
			pick("file_set", "Art", { faces: "Ziffernblätter", weather: "Wettersymbole" }, "Welche Dateien unten stehen"),
			files(),
			uploadButton(),
			row("Mehr davon", make("div", { className: "buttons" },
				link("Ziffernblätter", "https://github.com/judge2005/EleksTubeIPS/tree/main/more_faces"),
				link("mehr", "https://github.com/Spider19996/Tube-Clock-Faces"),
				link("Wettersymbole", "https://github.com/judge2005/EleksTubeIPS/tree/main/weather_icons")))
		]
	}],
	"System": [[1, 4, 5, 6, 7, 11], {
		"Netzwerk": () => [
			text("hostname", "Hostname", "Name der Uhr im Netzwerk", { pattern: "[A-Za-z0-9]([A-Za-z0-9\\-]*[A-Za-z0-9])?", required: true }),
			text("web_password", "Passwort dieser Seite", "Leer = keine Anmeldung", { type: "password", pattern: printable }),
			toggle("wifi_ap", "Setup-WLAN", "Eigenes WLAN der Uhr zum Einrichten"),
			text("ap_password", "Passwort des Setup-WLANs", "Mindestens 8 Zeichen", { type: "password", pattern: "([ -~]{8,63})?" }),
			toggle("log_connections", "Protokoll", "Merkt sich Abbrüche", button("Anzeigen", () => askForLog("get")))
		],
		"Zeit": () => [
			timeZone(),
			text("time_server", "Zeitserver", "Stellt die Uhr übers Internet")
		],
		"Wetter": () => [
			status("Status", "weather_status", weatherButton),
			placeSearch(),
			text("weather_token", "API-Schlüssel", link("Kostenlos bei OpenWeatherMap", "https://openweathermap.org/"), { type: "password", pattern: "[A-Za-z0-9*]*" })
		],
		"MQTT": () => [
			status("Status", "mqtt_status"),
			text("mqtt_host", "Broker", "IP-Adresse, leer = aus", { pattern: "((\\d{1,2}|1\\d\\d|2[0-4]\\d|25[0-5])(\\.(?!$)|$)){4}" }),
			text("mqtt_port", "Port", "Meist 1883", { pattern: "\\d{1,5}", required: true, inputMode: "numeric" }),
			text("mqtt_user", "Benutzer", "", { maxLength: 25 }),
			text("mqtt_password", "Passwort", "", { type: "password", maxLength: 25, pattern: printable }),
			text("connection_timeout", "Als getrennt melden nach", "30 bis 3600 Sekunden", { pattern: "[3-9]\\d|[1-9]\\d\\d|[12]\\d{3}|3[0-5]\\d\\d|3600", required: true, inputMode: "numeric" }),
			toggle("ha_controls", "Steuerung", "Uhr, Inhalt, LEDs, Matrix, Wettersymbole"),
			toggle("ha_configuration", "Konfiguration", "Startzeit der Matrix, Wechsel, Tempo")
		],
		"Tasten": () => [
			row("Im Menü", null, "Links daneben = hoch, rechts = runter, dieselbe = auswählen, halten = schließen"),
			...buttonRows()
		],
		"Backup": () => [
			row("Sichern", make("a", { className: "button", href: "/settings.json", download: "" }, "Herunterladen"), "Ohne Passwörter und API-Schlüssel"),
			restoreRows()
		],
		"Info": () => [
			info("Version", "software_revision"),
			info("IP-Adresse", "wifi_ip_address"),
			info("MAC-Adresse", "wifi_mac_address"),
			info("WLAN", "wifi_ssid"),
			info("Signal", "wifi_signal"),
			info("Setup-WLAN", "wifi_ap_ssid"),
			info("MQTT-ID", "mqtt_id"),
			info("Laufzeit", "up_time"),
			info("RTC", "rtc_state"),
			info("Letzter Zeitabgleich", "sync_time"),
			info("Letzter Abgleichfehler", "sync_failed_msg"),
			info("Fehlgeschlagene Abgleiche", "sync_failed_cnt"),
			info("Dateispeicher", "fs_size"),
			info("Dateispeicher frei", "fs_free"),
			info("Firmware", "esp_sketch_size"),
			info("Firmware frei", "esp_sketch_space"),
			info("RAM frei", "esp_free_heap"),
			info("RAM frei, niedrigster Wert", "esp_free_heap_min"),
			info("RAM, größter freier Block", "esp_max_alloc_heap")
		]
	}]
};

// ---- Start

// The one in the address, or else the last one used here
const currentTab = () => [decodeURI(location.hash.slice(1)), localStorage.tab].find((name) => tabs[name]) || "Uhr";

function showTab() {
	localStorage.tab = currentTab();
	document.querySelectorAll(".tab").forEach((tab) => tab.hidden = tab.id != "tab-" + currentTab());
	document.querySelectorAll("nav a").forEach((tab) => tab.className = tab.textContent == currentTab() ? "on" : "");
	tabs[currentTab()][0].forEach((number) => send(number + ":"));
	markSection();
}

// The section at the top, or the last one at the end of the page
function markSection() {
	const sections = [...document.querySelectorAll(".tab:not([hidden]) section")];
	const atEnd = innerHeight + scrollY > document.body.scrollHeight - 4 && scrollY > 0;
	const top = atEnd ? sections.length - 1 : Math.max(0, sections.findLastIndex((section) => section.getBoundingClientRect().top < 160));
	document.querySelectorAll(".tab:not([hidden]) .sub a").forEach((entry, i) => {
		if (i == top && !entry.className) {
			entry.parentNode.scrollLeft = entry.offsetLeft - 60;
		}
		entry.className = i == top ? "on" : "";
	});
}

Object.entries(tabs).forEach(([name, [, sections]]) => {
	$("nav").append(make("a", { href: "#" + name }, name));
	const parts = Object.entries(sections).map(([title, rows]) => {
		const content = rows().flat(2);
		const isButton = (part) => part.tagName == "BUTTON";	// These go in the heading
		return make("section", {}, make("h2", {}, title, content.filter(isButton)), content.filter((part) => !isButton(part)));
	});
	$("main").append(make("div", { id: "tab-" + name, className: "tab", hidden: true },
		make("div", { className: "sub", hidden: parts.length == 1 }, parts.map((section) => make("a", { onclick: () => section.scrollIntoView({ behavior: "smooth" }) }, section.querySelector("h2").firstChild.textContent))),
		make("div", {}, parts)));
});
document.body.append(logDialog);
addEventListener("hashchange", () => {
	scrollTo(0, 0);
	showTab();
});
addEventListener("scroll", markSection, { passive: true });
showTab();
connect();
