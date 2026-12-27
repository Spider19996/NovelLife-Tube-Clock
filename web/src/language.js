// Shows the web UI in the clock's language, if it has a language file, see Language.h. theme.js loads this once.
// It swaps each English text on the page for its translation, and does so again for whatever is added or
// changes. A * in a text stands for something that varies, such as a number.

(function () {
	var texts = {};
	var patterns = [];
	var languageName = 'English';
	var attributes = ['title', 'placeholder', 'aria-label'];

	function translation(text) {
		var key = text.replace(/\s+/g, ' ').trim();
		if (!key) {
			return text;
		}
		var found = Object.prototype.hasOwnProperty.call(texts, key) ? texts[key] : null;
		for (var i = 0; found === null && i < patterns.length; i++) {
			var match = patterns[i].from.exec(key);
			if (match) {
				var n = 1;
				found = patterns[i].to.replace(/\*/g, function () { return match[n++]; });
			}
		}
		return found === null ? text : text.match(/^\s*/)[0] + found + text.match(/\s*$/)[0];
	}

	function translate(node) {
		if (node.nodeType == 3) {
			// Not the names of the clock faces and other sets
			if (node.parentNode && !$(node.parentNode).closest('script, style, code, #face_files').length) {
				var text = translation(node.nodeValue);
				if (text !== node.nodeValue) {
					node.nodeValue = text;
				}
			}
		} else if (node.nodeType == 1) {
			attributes.forEach(function (name) {
				var value = node.getAttribute(name);
				if (value && translation(value) !== value) {
					node.setAttribute(name, translation(value));
				}
			});
			for (var child = node.firstChild; child; child = child.nextSibling) {
				translate(child);
			}
		}
	}

	function showName() {
		$('#language_name').each(function () {
			if (this.textContent != languageName) {
				this.textContent = languageName;
			}
		});
		$('#language_remove').toggle(languageName != 'English');
	}

	new MutationObserver(function (changes) {
		changes.forEach(function (change) {
			if (change.type == 'childList') {
				$.each(change.addedNodes, function () { translate(this); });
			} else {
				translate(change.target);
			}
		});
		showName();
	}).observe(document.body, { childList: true, characterData: true, subtree: true, attributes: true, attributeFilter: attributes });

	$.getJSON('/language.json', function (file) {
		languageName = file.language || languageName;
		texts = file.web || {};
		Object.keys(texts).forEach(function (key) {
			if (key.indexOf('*') >= 0) {
				patterns.push({ from: new RegExp('^' + key.replace(/[.+?^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '(.+)') + '$'), to: texts[key] });
			}
		});
		translate(document.body);
		showName();
	});

	function send(method, data) {
		$.ajax({ url: '/language.json', method: method, data: data, contentType: 'application/json', dataType: 'text' })
			.done(function () { location.reload(); })
			.fail(function (request) { alert(translation(request.responseText || 'Failed to upload file')); });
	}

	window.languageFileChosen = function (input) {
		var reader = new FileReader();
		reader.onload = function () {
			var file = null;
			try {
				file = JSON.parse(reader.result);
			} catch (e) { }
			if (file && file.language) {
				send('POST', JSON.stringify(file));		// Without the spaces, so it takes less room
			} else {
				alert(translation("That isn't a language file, or there's no space for it."));
			}
		};
		if (input.files.length) {
			reader.readAsText(input.files[0]);
		}
	};

	window.removeLanguage = function () {
		send('DELETE');
	};
})();
