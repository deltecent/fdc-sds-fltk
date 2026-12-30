// CP/M file access to Altair disk images: list, read, write, and delete the
// files on a Minidisk, eight inch, or FDC+ 8Mb image. Knows nothing about the
// GUI or the protocol engine.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct CpmFile {
    int user = 0;
    std::string name;           // "NAME.EXT", or "NAME" if there is no type
    size_t size = 0;            // bytes, always a multiple of 128
    bool readOnly = false;
};

struct CpmGeometry;

class CpmImage {
public:
    // All operations return false and set error on failure. The image file is
    // open only for the duration of each call.
    bool open(const std::filesystem::path& path, std::string& error);
    void close();
    bool isOpen() const { return geometry_ != nullptr; }

    // Read the image again, to see changes made by others.
    bool reload(std::string& error);

    const std::filesystem::path& path() const { return path_; }
    const char* formatName() const;
    size_t freeBytes() const;
    const std::vector<CpmFile>& files() const { return files_; } // by user, then name
    const CpmFile* find(int user, const std::string& name) const;

    // Why the image must not be changed (a damaged directory), or empty.
    const std::string& damage() const { return damage_; }

    bool read(int user, const std::string& name, std::vector<uint8_t>& data, std::string& error) const;

    // Replaces any existing file of the same name. The last record is padded
    // with ^Z. Nothing is written if the file does not fit.
    bool write(int user, const std::string& name, const std::vector<uint8_t>& data, std::string& error);
    bool remove(int user, const std::string& name, std::string& error);

private:
    size_t slotOffset(size_t record, int& track, int& sector) const;
    bool readRecord(size_t record, uint8_t* data, std::string& error) const;
    void writeRecord(size_t record, const uint8_t* data);
    bool parseDirectory(std::string& error);
    bool matches(size_t entry, int user, const std::string& name) const;
    std::vector<int> blocksOf(size_t entry) const;
    bool prepareChange(std::string& error);
    bool commit(const std::vector<size_t>& dataRecords, const std::vector<uint8_t>& directory,
                std::string& error);

    std::filesystem::path path_;
    const CpmGeometry* geometry_ = nullptr;
    std::vector<uint8_t> image_;
    std::vector<uint8_t> directory_;    // 32 byte entries
    std::vector<bool> used_;            // by allocation block
    std::vector<CpmFile> files_;
    std::string damage_;
};

constexpr int CPM_USERS = 16;

// The CP/M name for a file from this computer: upper case, 8.3, and only
// characters CP/M accepts.
std::string cpmNameFromHost(const std::string& hostName);

// A name for a CP/M file that is safe on Windows, macOS, and Linux.
std::string hostNameFromCpm(const std::string& cpmName);

// Remove the ^Z padding from the end of a text file. Data that is not clearly
// plain text is left alone.
void trimTextPadding(std::vector<uint8_t>& data);
