// The Buttons page: a list of actions for pressing each button, holding it and pressing it twice. The numbers
// match ButtonAction in ButtonActions.h.

var buttonActions = {
	'Anzeige': [[1, 'Uhrzeit zeigen'], [2, 'Datum zeigen'], [3, 'Wetter zeigen'], [5, 'Nächste Anzeige'],
		[6, 'Vorherige Anzeige'], [7, 'Wechsel an/aus'], [12, 'Displays an/aus'], [13, 'Heller'], [14, 'Dunkler']],
	'Dateien': [[8, 'Menü öffnen'], [9, 'Nächstes Ziffernblatt'], [10, 'Vorheriges Ziffernblatt']],
	'LEDs': [[15, 'LEDs an/aus'], [16, 'Nächstes Muster'], [17, 'Nächste Farbe'], [18, 'LEDs heller'], [19, 'LEDs dunkler']],
	'Uhrzeit': [[20, 'Nächste Ziffernanzahl'], [21, '12/24 Stunden'], [22, 'Führende Null an/aus']],
	'Wetter': [[28, 'Wetter jetzt abrufen']],
	'Bildschirmschoner': [[11, 'Bildschirmschoner starten'], [26, 'Nächste Matrix-Farbe']],
	'Uhr': [[29, 'IP-Adresse zeigen']]
};

(function () {
	var options = '<option value="0">Nichts</option>';
	Object.keys(buttonActions).forEach(function (group) {
		options += '<optgroup label="' + group + '">';
		buttonActions[group].forEach(function (action) {
			options += '<option value="' + action[0] + '">' + action[1] + '</option>';
		});
		options += '</optgroup>';
	});

	// From left to right. They have no names on them, so they're numbered.
	var html = '';
	['time', 'date', 'left', 'mode', 'right', 'power'].forEach(function (button, i) {
		var id = 'button_' + button;
		html += '<h3>Taste ' + (i + 1) + '</h3>';
		[['', 'Drücken'], ['_hold', 'Halten'], ['_twice', 'Zweimal drücken']].forEach(function (gesture) {
			html += '<div class="clearFloats"></div><div class="dispInlineLabel"><label for="' + id + gesture[0] + '">' + gesture[1] +
				'</label></div><div class="dispInline"><select onchange="elementChange(this)" type="picklist" data-mini="true" id="' +
				id + gesture[0] + '">' + options + '</select></div>';
		});
		html += '<div class="clearFloats"></div>';
	});
	html += '<p class="hint">Im Menü: links daneben = hoch, rechts daneben = runter, dieselbe = auswählen, Halten = schließen</p>';
	$('#button_list').html(html);
})();
