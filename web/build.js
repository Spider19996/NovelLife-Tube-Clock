// Puts the web UI's styles and scripts into its pages, and makes everything small, for the firmware

const fs = require('fs');
const { gzipSync } = require('zlib');
const CleanCSS = require('clean-css');
const UglifyJS = require('uglify-js');

function script(code) {
	const result = UglifyJS.minify(code, { toplevel: true });
	if (result.error) {
		throw result.error;
	}
	return result.code;
}

const style = (code) => new CleanCSS().minify(code).styles;
const read = (file) => fs.readFileSync('src/' + file, 'utf8');

function page(html) {
	return html
		.replace(/<link rel="stylesheet" href="(.*?)">/g, (tag, file) => `<style>${read(file)}</style>`)
		.replace(/<script src="(.*?)">/g, (tag, file) => `<script>${read(file)}`)
		.replace(/<style>([^]*?)<\/style>/g, (tag, code) => `<style>${style(code)}</style>`)
		.replace(/<script>([^]*?)<\/script>/g, (tag, code) => `<script>${script(code)}</script>`)
		.replace(/>\s+</g, '><');
}

fs.rmSync('dist', { recursive: true, force: true });
fs.mkdirSync('dist');
for (const file of ['app.html', 'login.html', 'favicon.svg', 'apple-touch-icon.png']) {
	const content = file.endsWith('.html') ? page(read(file)) : fs.readFileSync('src/' + file);
	const small = gzipSync(content, { level: 9 });
	fs.writeFileSync(`dist/${file}.gz`, small);
	console.log(file, small.length);
}
