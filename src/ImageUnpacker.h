#ifndef _IPS_IMAGE_UNPACKER_H
#define _IPS_IMAGE_UNPACKER_H
#include <functional>
#include <ESP32-targz.h>

class ImageUnpacker {
public:
    const String& unpackImages(const String &srcDir, const String &destDir, const String &newFaces, const String &oldFaces);

    // Whether name can be used for <name>.tar.gz in one of the /ips directories
    static bool isValidName(const String &name);

    // Whether the file is a tar in a gzip file, going by its content
    static bool isTarGz(const String &fileName);

    // Calls use with the name, without .tar.gz, and the path of each set of images in one of the /ips directories
    static void forEachSet(const String &dirName, std::function<void(const String &name, const String &path)> use);

protected:
    int unpackImages(const String &fileName, const String &dest);

    static bool newUnpack;
    static const char* unpackName;

    static TarGzUnpacker& getUnpacker();

    static void statusProgressCallback(const char* name, size_t size, size_t total_unpacked);
    static void unpackProgressCallback(uint8_t progress);
};

#endif