const fs = require('fs');
const { src, dest, series } = require('gulp');
const htmlmin = require('gulp-htmlmin');
const cleancss = require('gulp-clean-css');
const uglify = require('gulp-uglify');
const gzip = require('gulp-gzip');
const inline = require('gulp-inline');
const inlineImages = require('gulp-css-inline-images');

const outFolder = 'dist';
const srcFolder = 'src';

function clean(done) {
    fs.rmSync(outFolder, { recursive: true, force: true });
    done();
}

function buildfs_inline() {
    return src(srcFolder + '/*.html')
        .pipe(inline({
            base: srcFolder,
            js: uglify,
            css: [cleancss],
            disabledTypes: ['svg', 'img']
        }))
    	.pipe(inlineImages({
            webRoot: srcFolder
    	}))
        .pipe(htmlmin({
            collapseWhitespace: true,
            removeComments: true,
            minifyCSS: true,
            minifyJS: true
        }))
        .pipe(gzip())
        .pipe(dest(outFolder));
}

// Gzipped like everything else here, though the PNGs barely shrink, so the firmware serves them all the same way
function buildfs_icons() {
    // Not as text, which is gulp's default and mangles the PNGs
    return src([srcFolder + '/favicon.svg', srcFolder + '/favicon.png', srcFolder + '/apple-touch-icon.png'], { encoding: false })
        .pipe(gzip())
        .pipe(dest(outFolder));
}

exports.default = series(clean, buildfs_inline, buildfs_icons);
