// The Buttons page: a list of actions for pressing each button, holding it and pressing it twice. The clock
// sends the settings of the buttons it has, which shows them. The numbers match ButtonAction in ButtonActions.h.

var buttonActions = {
	'Display': [[1, 'Show the time'], [2, 'Show the date'], [3, 'Show the weather'], [4, 'Show the slide show'],
		[5, 'Next display'], [6, 'Previous display'], [7, 'Cycle on/off'], [12, 'Displays on/off'],
		[13, 'Brighter'], [14, 'Dimmer'], [24, 'Next off state']],
	'Files': [[8, 'Open the menu'], [9, 'Next clock face'], [10, 'Previous clock face']],
	'LEDs': [[15, 'LEDs on/off'], [16, 'Next pattern'], [17, 'Next color'], [18, 'LEDs brighter'], [19, 'LEDs dimmer']],
	'Time and date': [[20, 'Next number of digits'], [21, '12/24 hour'], [22, 'Leading zero on/off'], [23, 'Next date format']],
	'Weather': [[28, 'Get the weather now'], [27, 'Imperial/metric']],
	'Screen saver': [[11, 'Start the screen saver'], [25, 'Next screen saver'], [26, 'Next matrix color']],
	'Clock': [[29, 'Show the IP address']]
};

(function () {
	var options = '<option value="0">Nothing</option>';
	Object.keys(buttonActions).forEach(function (group) {
		options += '<optgroup label="' + group + '">';
		buttonActions[group].forEach(function (action) {
			options += '<option value="' + action[0] + '">' + action[1] + '</option>';
		});
		options += '</optgroup>';
	});

	var html = '';
	['Time', 'Date', 'Left', 'Mode', 'Right', 'Power'].forEach(function (button) {
		var id = 'button_' + button.toLowerCase();
		html += '<div id="' + id + '_container" style="display: none;"><h3>' + button + '</h3>';
		[['', 'Press'], ['_hold', 'Hold'], ['_twice', 'Press twice']].forEach(function (gesture) {
			html += '<div class="clearFloats"></div><div class="dispInlineLabel"><label for="' + id + gesture[0] + '">' + gesture[1] +
				'</label></div><div class="dispInline"><select onchange="elementChange(this)" type="picklist" data-mini="true" id="' +
				id + gesture[0] + '">' + options + '</select></div>';
		});
		html += '<div class="clearFloats"></div></div>';
	});
	$('#button_list').html(html);
})();
