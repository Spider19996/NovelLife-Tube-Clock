// The theme picked with the header's button, kept in the browser. Without one, it's
// OLED. The build inlines this into every settings page, so a
// clock whose app.html is older than its firmware gets it too, and the new icon. It's a class on <html> rather than
// data-theme, which jQuery Mobile would take for one of its own themes.

function getCurrentTheme(root) {
	root = root || (typeof document !== 'undefined' ? document.documentElement : null);
	if (!root) {
		return 'auto';
	}
	if (root.classList.contains('oled')) {	// It has dark as well, see applyTheme()
		return 'oled';
	}
	if (root.classList.contains('light')) {
		return 'light';
	}
	if (root.classList.contains('dark')) {
		return 'dark';
	}
	if (root.classList.contains('auto')) {
		return 'auto';
	}
	return 'auto';
}

function getNextTheme(theme) {
	if (theme === 'light') {
		return 'dark';
	}
	if (theme === 'dark') {
		return 'oled';
	}
	if (theme === 'oled') {
		return 'auto';
	}
	return 'light';
}

function getThemeDisplayName(theme) {
	if (theme === 'light') {
		return 'light';
	}
	if (theme === 'dark') {
		return 'dark';
	}
	if (theme === 'oled') {
		return 'OLED';
	}
	return 'system';
}

function getThemeIcon(theme) {
	if (theme === 'light') {
		return 'url("data:image/svg+xml,<svg xmlns=\'http://www.w3.org/2000/svg\' viewBox=\'0 0 24 24\' fill=\'none\' stroke=\'black\' stroke-width=\'2\' stroke-linecap=\'round\'><circle cx=\'12\' cy=\'12\' r=\'4\'/><path d=\'M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4\'/></svg>")';
	}
	if (theme === 'dark') {
		return 'url("data:image/svg+xml,<svg xmlns=\'http://www.w3.org/2000/svg\' viewBox=\'0 0 24 24\' fill=\'none\' stroke=\'black\' stroke-width=\'2\' stroke-linejoin=\'round\'><path d=\'M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z\'/></svg>")';
	}
	if (theme === 'oled') {
		return 'url("data:image/svg+xml,<svg xmlns=\'http://www.w3.org/2000/svg\' viewBox=\'0 0 24 24\' fill=\'none\' stroke=\'black\' stroke-width=\'2\' stroke-linecap=\'round\'><rect x=\'3\' y=\'4\' width=\'18\' height=\'13\' rx=\'2\' fill=\'black\'/><path d=\'M8 21h8\'/></svg>")';
	}
	return 'url("data:image/svg+xml,<svg xmlns=\'http://www.w3.org/2000/svg\' viewBox=\'0 0 24 24\' fill=\'none\' stroke=\'black\' stroke-width=\'2\'><circle cx=\'12\' cy=\'12\' r=\'9\'/><path d=\'M12 3a9 9 0 0 0 0 18Z\' fill=\'black\' stroke=\'none\'/></svg>")';
}

function updateThemeButtonIcons(root) {
	if (typeof document === 'undefined') {
		return;
	}

	var currentTheme = getCurrentTheme(root);
	var buttons = document.querySelectorAll('.ui-icon-theme');
	for (var i = 0; i < buttons.length; i++) {
		var button = buttons[i];
		button.style.setProperty('--theme-icon', getThemeIcon(currentTheme));
		button.setAttribute('title', 'Theme: currently ' + getThemeDisplayName(currentTheme) + ', click to switch');
		button.setAttribute('aria-label', 'Theme: currently ' + getThemeDisplayName(currentTheme) + ', click to switch');
	}
}

function updateBrowserThemeColor(root) {
	if (typeof document === 'undefined') {
		return;
	}
	root = root || document.documentElement;
	if (!root) {
		return;
	}

	var bg = '';
	if (typeof getComputedStyle === 'function') {
		bg = getComputedStyle(root).getPropertyValue('--bg').trim();
	}

	// Fallback if theme.css inside <div data-role="page"> hasn't finished loading yet
	if (!bg) {
		var current = getCurrentTheme(root);
		var isDark = current === 'dark' || (
			current === 'auto' &&
			typeof window !== 'undefined' &&
			typeof window.matchMedia === 'function' &&
			window.matchMedia('(prefers-color-scheme: dark)').matches
		);
		bg = current === 'oled' ? '#000' : isDark ? '#0b0820' : '#daeaf7';
	}

	var meta = document.querySelector('meta[name="theme-color"]');
	if (!meta) {
		meta = document.createElement('meta');
		meta.setAttribute('name', 'theme-color');
		if (document.head) {
			document.head.appendChild(meta);
		}
	}
	meta.setAttribute('content', bg);
}

function applyTheme(theme, root, storage) {
	root = root || (typeof document !== 'undefined' ? document.documentElement : null);
	storage = storage || (typeof localStorage !== 'undefined' ? localStorage : null);
	if (!root || !root.classList) {
		return theme;
	}

	root.classList.remove('light', 'dark', 'auto', 'oled');
	if (theme === 'light' || theme === 'dark' || theme === 'auto') {
		root.classList.add(theme);
	} else if (theme === 'oled') {
		root.classList.add('dark', 'oled');	// Dark, with what's different about it on top
	}

	if (storage && typeof storage.setItem === 'function') {
		try {
			// An app.html from before OLED replaces a theme it doesn't know, so to it that's dark, which also
			// keeps the page dark until this script runs
			storage.setItem('theme', theme === 'oled' ? 'dark' : theme);
			storage.setItem('theme_oled', theme === 'oled' ? 'yes' : 'no');
			storage.setItem('theme_auto', theme === 'auto' ? 'yes' : 'no');
		} catch (e) {
		}
	}

	if (typeof document !== 'undefined') {
		updateThemeButtonIcons(root);
		updateBrowserThemeColor(root);
	}

	return theme;
}

(function () {
	if (typeof document === 'undefined') {
		return;
	}

	var root = document.documentElement;
	var theme = null;
	try {
		theme = localStorage.getItem('theme');
		if (theme === 'dark' && localStorage.getItem('theme_oled') === 'yes') {
			theme = 'oled';
		}
		// An app.html from before OLED was the default saves this without anyone choosing it
		if (theme === 'auto' && localStorage.getItem('theme_auto') !== 'yes') {
			theme = null;
		}
	} catch (e) {
	}

	if (theme !== 'light' && theme !== 'dark' && theme !== 'oled' && theme !== 'auto') {
		theme = 'oled';
	}
	applyTheme(theme, root);

	// Re-sync once the <link rel="stylesheet" href="...theme.css"> inside this page finishes loading
	var links = document.querySelectorAll('link[rel="stylesheet"][href*="theme.css"]');
	for (var i = 0; i < links.length; i++) {
		if (!links[i].__themeCssBound) {
			links[i].__themeCssBound = true;
			links[i].addEventListener('load', function () {
				updateBrowserThemeColor(root);
			});
		}
	}

	// An older app.html has a picture of a mermaid for its icon, in the page itself
	var icon = document.querySelector('link[rel~="icon"][href^="data:"]');
	if (icon) {
		icon.type = 'image/svg+xml';
		icon.href = '/favicon.svg';
	}

	// Also once, but apart from the listeners below: an older app.html, from a clock's filesystem image, has
	// an older copy of this script, which has already added those when a settings page brings this one
	if (typeof window !== 'undefined' && !window.__pageSetupDone && typeof window.jQuery === 'function') {
		window.__pageSetupDone = true;

		window.jQuery.ajax({ url: '/language.js', dataType: 'script', cache: true });

		// jQuery Mobile hides the header when the page is tapped or a field is used. Every page's header is
		// made after this runs.
		if (window.jQuery.mobile && window.jQuery.mobile.toolbar) {
			window.jQuery.extend(window.jQuery.mobile.toolbar.prototype.options, { tapToggle: false, hideDuringFocus: '' });
		}
	}

	// Register global listeners once across jQuery Mobile AJAX page loads
	if (typeof window !== 'undefined' && !window.__themeListenersAttached) {
		window.__themeListenersAttached = true;

		if (typeof window.jQuery === 'function') {
			window.jQuery(document).on('pagecontainershow', function () {
				updateThemeButtonIcons(root);
				updateBrowserThemeColor(root);
			});
		}

		if (typeof window.matchMedia === 'function') {
			var mq = window.matchMedia('(prefers-color-scheme: dark)');
			if (mq && typeof mq.addEventListener === 'function') {
				mq.addEventListener('change', function () {
					if (getCurrentTheme(root) === 'auto') {
						updateBrowserThemeColor(root);
					}
				});
			}
		}
	}
})();

function toggleTheme() {
	var root = document.documentElement;
	var theme = getCurrentTheme(root);
	applyTheme(getNextTheme(theme), root);
}

if (typeof module !== 'undefined') {
	module.exports = {
		getCurrentTheme: getCurrentTheme,
		getNextTheme: getNextTheme,
		getThemeDisplayName: getThemeDisplayName,
		getThemeIcon: getThemeIcon,
		applyTheme: applyTheme,
		updateBrowserThemeColor: updateBrowserThemeColor
	};
}
