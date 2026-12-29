#include <LittleFS.h>
#include <memory>
#include <rom/miniz.h>

#include "TFTs.h"
#include "ImageUnpacker.h"

extern void fsChanged();
extern size_t fsFreeBytes();
extern void broadcastValues(const String &values);
extern volatile bool displayBufferLent;

// LittleFS hands out space in blocks of this size, a flash sector
static const size_t blockSize = 4096;

bool ImageUnpacker::newUnpack = true;
const char* ImageUnpacker::unpackName = "";

bool ImageUnpacker::isValidName(const String &name) {
    // Names are stored in config items that hold at most 25 characters, and end up in file
    // paths and in JSON that the web UI builds by hand
    if (name.length() == 0 || name.length() > 25) {
        return false;
    }

    for (int i = 0; i < name.length(); i++) {
        char c = name[i];
        if (c < ' ' || c > '~' || c == '/' || c == '\\' || c == '"') {
            return false;
        }
    }

    return true;
}

void ImageUnpacker::forEachSet(const String &dirName, std::function<void(const String &name, const String &path)> use) {
    fs::File dir = LittleFS.open(dirName);
    for (String path = dir.getNextFileName(); path.length() > 0; path = dir.getNextFileName()) {
        if (path.endsWith(".tar.gz")) {
            use(path.substring(dirName.length() + 1, path.length() - 7), path);
        }
    }
    dir.close();
}

// Where the compressed data starts in a gzip file, or 0 if it isn't one
static size_t gzipHeaderSize(const uint8_t *data, size_t size) {
    if (size < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8) {
        return 0;
    }

    uint8_t flags = data[3];
    size_t pos = 10;
    if (flags & 4) {    // Extra data
        pos += 2 + (data[10] | data[11] << 8);
    }
    for (uint8_t flag : { 8, 16 }) {    // The original file's name, and a comment
        if (flags & flag) {
            while (pos < size && data[pos++] != 0);
        }
    }
    if (flags & 2) {    // Checksum of the header
        pos += 2;
    }

    return pos < size ? pos : 0;
}

// A tar starts with the header of its first file, which has a checksum: the sum of its bytes, with
// the checksum itself taken as spaces
static bool isTarHeader(const uint8_t *header) {
    char checksum[9] = {};
    memcpy(checksum, header + 148, 8);

    unsigned long sum = 0;
    for (int i = 0; i < 512; i++) {
        sum += i >= 148 && i < 156 ? ' ' : header[i];
    }

    return strtoul(checksum, NULL, 8) == sum;
}

bool ImageUnpacker::isTarGz(const String &fileName) {
    struct Buffers {
        tinfl_decompressor inflator;
        uint8_t in[2048];   // More than enough for the first 512 bytes of the tar
        uint8_t out[512];
    };
    std::unique_ptr<Buffers> buffers(new (std::nothrow) Buffers);
    fs::File file = LittleFS.open(fileName);
    if (!buffers || !file) {
        return false;
    }

    size_t size = file.read(buffers->in, sizeof(buffers->in));
    size_t start = gzipHeaderSize(buffers->in, size);
    if (start == 0) {
        return false;
    }

    size_t inSize = size - start;
    size_t outSize = sizeof(buffers->out);
    tinfl_init(&buffers->inflator);
    tinfl_decompress(&buffers->inflator, buffers->in + start, &inSize, buffers->out, buffers->out, &outSize,
        TINFL_FLAG_HAS_MORE_INPUT | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);

    return outSize == sizeof(buffers->out) && isTarHeader(buffers->out);
}

TarGzUnpacker &ImageUnpacker::getUnpacker() {
    static TarGzUnpacker *unpacker = 0;

    if (unpacker == 0) {
        unpacker = new TarGzUnpacker();
        unpacker->setTarVerify( true ); // true = enables health checks but slows down the overall process
        unpacker->setupFSCallbacks( targzTotalBytesFn, targzFreeBytesFn ); // prevent the partition from exploding, recommended
        unpacker->setGzProgressCallback( unpackProgressCallback ); // targzNullProgressCallback or defaultProgressCallback
        unpacker->setLoggerCallback( BaseUnpacker::targzPrintLoggerCallback  );    // gz log verbosity
        unpacker->setTarStatusProgressCallback( statusProgressCallback ); // print the filenames as they're expanded
        unpacker->setTarMessageCallback( BaseUnpacker::targzPrintLoggerCallback ); // tar log verbosity

        // The library's 36 KB of buffers come from the display buffer, as serving web pages can leave
        // the heap without that much in one piece. Taking it from the heap also left too little for
        // Wi-Fi. Unpacking is done by updateDisplays(), holding memMutex, so nothing draws or fetches
        // the weather with the display buffer meanwhile.
        static_assert(sizeof(StaticSprite::output_buffer) >= GZIP_DICT_SIZE + GZIP_BUFF_SIZE + 1, "The display buffer is too small");
        unpacker->setBuffers( StaticSprite::output_buffer );
    }

    return *unpacker;
}

void ImageUnpacker::statusProgressCallback(const char* name, size_t size, size_t total_unpacked) {
	unpackName = name;
}

void ImageUnpacker::unpackProgressCallback(uint8_t progress) {
	tfts->drawMeter(progress, newUnpack, unpackName);
	newUnpack = false;
}

// The size of the tar in a .tar.gz file, from the end of the file. 0 if it isn't a gzip file.
static size_t tarSize(const String &fileName) {
    fs::File file = LittleFS.open(fileName);
    uint8_t magic[2], size[4];

    if (!file || file.size() < 18 || file.read(magic, 2) != 2 || magic[0] != 0x1f || magic[1] != 0x8b
        || !file.seek(file.size() - 4) || file.read(size, 4) != 4) {
        return 0;
    }

    return size[0] | size[1] << 8 | size[2] << 16 | (size_t)size[3] << 24;
}

// The space the files in dir take up, and give back when they're removed
static size_t spaceUsed(const String &dir) {
    size_t used = 0;

    fs::File d = LittleFS.open(dir);
    if (d && d.isDirectory()) {
        fs::File file = d.openNextFile();
        while (file) {
            used += (file.size() + blockSize - 1) / blockSize * blockSize;
            file = d.openNextFile();
        }
    }

    return used;
}

// Whether the unpack failed because the filesystem is full. It fails to create or write a file for
// no other reason.
static bool outOfSpace(int error) {
    switch (error) {
        case ESP32_TARGZ_UZLIB_INVALID_FILE:    // From the library's check of the whole set, as tarSize() found a gzip file
        case ESP32_TARGZ_FS_FULL_ERROR:         // From its check of each file
        case ESP32_TARGZ_FS_ERROR:              // A file couldn't be created, or came out the wrong size
        case ESP32_TARGZ_FS_WRITE_ERROR:        // Or written
        case ESP32_TARGZ_FS_READSIZE_ERROR:     // Or read back
            return true;
        default:
            return false;
    }
}

static bool shortOfMemory(int error) {
    return error == ESP32_TARGZ_HEAP_TOO_LOW || error == ESP32_TARGZ_UZLIB_MALLOC_FAIL || error == ESP32_TARGZ_TAR_ERR_HEAP_TOO_LOW;
}

// The library won't start with less memory free than its buffers take, though they're lent to it, see
// getUnpacker(). Serving web pages can leave too little for a moment, so this waits up to 10 seconds.
static bool waitForMemory() {
    for (int i = 0; i < 20; i++) {
        if (ESP.getFreeHeap() >= GZIP_DICT_SIZE + GZIP_BUFF_SIZE) {
            return true;
        }
        delay(500);
    }

    return false;
}

// Tells the web UI, which shows it on the Files page. An empty message clears it.
static void showError(const String &message) {
    // The web UI shows it as HTML, after putting it in a jQuery selector in single quotes. Names can't
    // have double quotes or backslashes, see isValidName(), so the JSON is fine.
    String html(message);
    html.replace("&", "&amp;");
    html.replace("<", "&lt;");
    html.replace(">", "&gt;");
    html.replace("'", "&#39;");

    broadcastValues("\"file_error\":\"" + html + "\"");
}

// Tells the clock's displays too, for a set chosen with the buttons
static void failed(const String &name, int error) {
    Serial.printf("Couldn't unpack %s, error %d\n", name.c_str(), error);

    if (outOfSpace(error)) {
        tfts->setStatus("Zu wenig Platz!");
        showError("Zu wenig Platz für " + name + ". Lösche Sets, die du nicht brauchst, und versuche es noch einmal.");
    } else if (shortOfMemory(error)) {
        tfts->setStatus("Zu wenig Speicher!");
        showError("Die Uhr war zu beschäftigt, um " + name + " zu entpacken. Versuche es noch einmal.");
    } else {
        tfts->setStatus("Entpackfehler!");
        showError(name + " konnte nicht entpackt werden. Lade es noch einmal hoch.");
    }
}

static void removeImages(const String &from) {
    fs::File dir = LittleFS.open(from);
    String name = dir.getNextFileName();
    while (name.length() > 0) {
        LittleFS.remove(name);
        name = dir.getNextFileName();
    }
    dir.close();
}

const String& ImageUnpacker::unpackImages(const String &srcDir, const String &destDir, const String &newFaces, const String &oldFaces) {
    String fileName(srcDir + newFaces + ".tar.gz");

    // Unpacking needs at least the size of the tar, and the files unpacked now give their space back.
    // Checking before they're removed keeps them if the new set can't fit. Each file takes whole
    // blocks, and the tar doesn't say how many it holds, so a set can pass this and still not fit.
    // That's caught as it's unpacked, see unpackImages() below.
    size_t needed = tarSize(fileName);
    if (needed == 0) {
        failed(newFaces, ESP32_TARGZ_UZLIB_PARSE_HEADER_FAILED);
        return oldFaces;
    } else if (needed > fsFreeBytes() + spaceUsed(destDir)) {
        failed(newFaces, ESP32_TARGZ_FS_FULL_ERROR);
        return oldFaces;
    } else if (!waitForMemory()) {
        failed(newFaces, ESP32_TARGZ_HEAP_TOO_LOW);
        return oldFaces;
    }

    int error = unpackImages(fileName, destDir);
    if (error == ESP32_TARGZ_OK) {
        showError("");
        return newFaces;
    }

    failed(newFaces, error);
    if (newFaces != oldFaces) {     // Otherwise the set in use was replaced, and the old one has gone
        unpackImages(srcDir + oldFaces + ".tar.gz", destDir);
    }
    return oldFaces;
}

// Replaces the files in dest with those in fileName. Returns ESP32_TARGZ_OK, or why it couldn't.
int ImageUnpacker::unpackImages(const String &fileName, const String &dest) {
    if (LittleFS.exists(fileName)) {
        newUnpack = true;
        waitForMemory();    // Again, as the web server may have taken it since, and for going back

        removeImages(dest);

        TarGzUnpacker &unpacker = getUnpacker();

        bool unpacked = unpacker.tarGzExpander(tarGzFS, fileName.c_str(), tarGzFS, dest.c_str(), nullptr );
        fsChanged();    // Files were removed, and maybe added, whether or not that worked
        displayBufferLent = true;   // So everything is drawn again

        if( !unpacked ) {
            Serial.printf("tarGzExpander+intermediate file failed with return code #%d\n", unpacker.tarGzGetError() );
            return unpacker.tarGzGetError();
        } else {
            Serial.println("File unzipped");
        }

        return ESP32_TARGZ_OK;
    }

    return ESP32_TARGZ_STREAM_ERROR;  // As the library has it
}
