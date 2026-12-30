// CP/M file system on Altair hard sector disk images.
//
// An image is a series of 137 byte slots, one per hard sector, each holding a
// 128 byte CP/M record. The slot layout depends on the track:
//
//   system: [0]=track|80h [1]=0 [2]=1 [3-130]=data [131]=FFh [132]=checksum
//   data:   [0]=track|80h [1]=sector [2,3,5,6]=0 [4]=checksum [7-134]=data
//           [135]=FFh [136]=0
//
// Bytes 2, 3, 5, and 6 of a data sector belong to Altair DOS. They are zero on
// CP/M disks but count toward the checksum. The sector number is not checked:
// the BIOS ignores it, and some programs write it wrong.
//
// The parameters below are from the disk parameter blocks in Mike Douglas's
// CP/M 2.2 BIOS for each drive type. The 8Mb BIOS looks at only the low seven
// bits of the track number, so the system layout recurs every 128 tracks.

#include "cpm_image.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <tuple>

namespace fs = std::filesystem;

struct CpmGeometry {
    const char* name;
    int tracks;
    int sectors;            // per track
    int dataTrack;          // first track with the data sector layout
    bool altairSkew;        // data tracks: slot = sector * 17 mod 32
    int reservedTracks;
    size_t blockSize;
    int blocks;
    int directoryEntries;
    int directoryBlocks;    // reserved for the directory (AL0, AL1)
    int extentMask;
    const uint8_t* skew;

    size_t imageSize() const;
    int blockRecords() const { return static_cast<int>(blockSize / 128); }
    int entryRecords() const { return 128 * (extentMask + 1); }
    int entryBlocks() const { return entryRecords() / blockRecords(); }
    bool wideBlocks() const { return blocks > 256; }
};

namespace {

constexpr size_t SLOT = 137;
constexpr size_t RECORD = 128;
constexpr size_t ENTRY = 32;
constexpr uint8_t UNUSED = 0xE5;
constexpr uint8_t CTRL_Z = 0x1A;

const uint8_t SKEW_MINI[] = {0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15};
const uint8_t SKEW_8[] = {0, 8, 16, 24, 2, 10, 18, 26, 4, 12, 20, 28, 6, 14, 22, 30,
                          1, 9, 17, 25, 3, 11, 19, 27, 5, 13, 21, 29, 7, 15, 23, 31};

const CpmGeometry GEOMETRIES[] = {
    {"Minidisk", 35, 16, 4, false, 4, 1024, 62, 32, 1, 0, SKEW_MINI},
    {"Eight inch", 77, 32, 6, true, 2, 2048, 150, 64, 2, 0, SKEW_8},
    {"FDC+ 8Mb", 2048, 32, 6, true, 2, 4096, 2046, 512, 4, 1, SKEW_8},
};

uint8_t sum(const uint8_t* p, size_t len)
{
    uint8_t s = 0;
    while (len--)
        s = static_cast<uint8_t>(s + *p++);
    return s;
}

int extentNumber(const uint8_t* e)
{
    return (e[14] & 0x3F) * 32 + (e[12] & 0x1F);
}

std::string entryName(const uint8_t* e)
{
    std::string name, type;
    for (int i = 1; i <= 11; ++i)
        (i <= 8 ? name : type) += static_cast<char>(e[i] & 0x7F);
    name.erase(name.find_last_not_of(' ') + 1);
    type.erase(type.find_last_not_of(' ') + 1);
    return type.empty() ? name : name + "." + type;
}

// CP/M 3 and MP/M keep passwords, labels, and time stamps in the directory.
bool isSpecialEntry(const uint8_t* e)
{
    return e[0] >= 0x10 && e[0] <= 0x21;
}

bool allowedInName(char c)
{
    return c > ' ' && c < 0x7F && !std::strchr("<>.,;:=?*[]", c);
}

} // namespace

size_t CpmGeometry::imageSize() const
{
    return static_cast<size_t>(tracks) * sectors * SLOT;
}

bool CpmImage::open(const fs::path& path, std::string& error)
{
    close();
    path_ = path;
    if (reload(error))
        return true;
    close();
    return false;
}

void CpmImage::close()
{
    *this = CpmImage();
}

bool CpmImage::reload(std::string& error)
{
    std::error_code ec;
    auto size = fs::file_size(path_, ec);
    if (ec) {
        error = "Cannot open the disk image: " + ec.message();
        return false;
    }

    // Images are often padded to a multiple of 128 or 256 bytes.
    const CpmGeometry* geometry = nullptr;
    for (const auto& g : GEOMETRIES)
        if (size >= g.imageSize() && size < g.imageSize() + 256)
            geometry = &g;
    if (!geometry) {
        error = "This is not a Minidisk, eight inch, or 8Mb Altair disk image.";
        return false;
    }

    CpmImage fresh;
    fresh.path_ = path_;
    fresh.geometry_ = geometry;
    fresh.image_.resize(geometry->imageSize());
    std::ifstream in(path_, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(fresh.image_.data()),
                 static_cast<std::streamsize>(fresh.image_.size()))) {
        error = "Cannot read the disk image.";
        return false;
    }
    if (!fresh.parseDirectory(error))
        return false;
    *this = std::move(fresh);
    return true;
}

const char* CpmImage::formatName() const
{
    return geometry_ ? geometry_->name : "";
}

size_t CpmImage::freeBytes() const
{
    return geometry_ ? static_cast<size_t>(std::count(used_.begin(), used_.end(), false))
            * geometry_->blockSize : 0;
}

const CpmFile* CpmImage::find(int user, const std::string& name) const
{
    for (const auto& f : files_)
        if (f.user == user && f.name == name)
            return &f;
    return nullptr;
}

// Find the slot for a record, counted from the start of block 0.
size_t CpmImage::slotOffset(size_t record, int& track, int& sector) const
{
    const auto& g = *geometry_;
    track = g.reservedTracks + static_cast<int>(record / g.sectors);
    sector = g.skew[record % g.sectors];
    int slot = g.altairSkew && (track & 0x7F) >= g.dataTrack ? sector * 17 % 32 : sector;
    return (static_cast<size_t>(track) * g.sectors + slot) * SLOT;
}

bool CpmImage::readRecord(size_t record, uint8_t* data, std::string& error) const
{
    int track, sector;
    const uint8_t* s = &image_[slotOffset(record, track, sector)];

    bool ok = s[0] == ((track & 0xFF) | 0x80);
    if ((track & 0x7F) >= geometry_->dataTrack) {
        std::memcpy(data, s + 7, RECORD);
        ok = ok && s[135] == 0xFF
            && s[4] == static_cast<uint8_t>(sum(data, RECORD) + s[2] + s[3] + s[5] + s[6]);
    } else {
        std::memcpy(data, s + 3, RECORD);
        ok = ok && s[131] == 0xFF && s[132] == sum(data, RECORD);
    }
    if (!ok)
        error = "Bad sector on the disk image (track " + std::to_string(track) + ", sector "
            + std::to_string(sector) + ").";
    return ok;
}

void CpmImage::writeRecord(size_t record, const uint8_t* data)
{
    int track, sector;
    uint8_t* s = &image_[slotOffset(record, track, sector)];

    std::memset(s, 0, SLOT);
    s[0] = static_cast<uint8_t>(track | 0x80);
    if ((track & 0x7F) >= geometry_->dataTrack) {
        s[1] = static_cast<uint8_t>(sector);
        s[4] = sum(data, RECORD);
        std::memcpy(s + 7, data, RECORD);
        s[135] = 0xFF;
    } else {
        s[2] = 1;
        std::memcpy(s + 3, data, RECORD);
        s[131] = 0xFF;
        s[132] = sum(data, RECORD);
    }
}

std::vector<int> CpmImage::blocksOf(size_t entry) const
{
    const uint8_t* map = &directory_[entry * ENTRY + 16];
    std::vector<int> blocks;
    for (int i = 0; i < geometry_->entryBlocks(); ++i)
        blocks.push_back(geometry_->wideBlocks() ? map[2 * i] | map[2 * i + 1] << 8 : map[i]);
    return blocks;
}

bool CpmImage::matches(size_t entry, int user, const std::string& name) const
{
    const uint8_t* e = &directory_[entry * ENTRY];
    return e[0] == user && entryName(e) == name;
}

// Altair DOS and Disk BASIC images are the same size as CP/M images, so the
// directory has to make sense before anything else is believed.
bool CpmImage::parseDirectory(std::string& error)
{
    const auto& g = *geometry_;
    const std::string notCpm = "This does not look like a CP/M disk. "
        "Altair DOS and Disk BASIC disks are not supported.";

    directory_.resize(g.directoryEntries * ENTRY);
    for (size_t r = 0; r < directory_.size() / RECORD; ++r)
        if (!readRecord(r, &directory_[r * RECORD], error)) {
            error = notCpm + "\n\n" + error;
            return false;
        }

    used_.assign(g.blocks, false);
    std::fill_n(used_.begin(), g.directoryBlocks, true);
    std::vector<bool> claimed(g.blocks, false);
    std::set<std::tuple<int, std::string, int>> extents;
    std::map<std::pair<int, std::string>, CpmFile> files;

    for (size_t i = 0; i < static_cast<size_t>(g.directoryEntries); ++i) {
        const uint8_t* e = &directory_[i * ENTRY];
        if (e[0] == UNUSED || isSpecialEntry(e))
            continue;

        bool valid = e[0] < CPM_USERS && e[15] <= 128 && (e[1] & 0x7F) != ' ';
        for (int c = 1; c <= 11; ++c)
            valid = valid && (e[c] & 0x7F) >= ' ' && (e[c] & 0x7F) < 0x7F;
        for (int b : blocksOf(i))
            valid = valid && b < g.blocks;
        if (!valid) {
            error = notCpm;
            return false;
        }

        std::string name = entryName(e);
        int extent = extentNumber(e);
        for (int b : blocksOf(i)) {
            if (b == 0)
                continue;
            if (claimed[b] || static_cast<size_t>(b) * g.blockSize < directory_.size())
                damage_ = "The directory is damaged: " + name
                    + " shares disk space with another file.";
            claimed[b] = used_[b] = true;
        }
        if (!extents.insert({e[0], name, extent / (g.extentMask + 1)}).second)
            damage_ = "The directory is damaged: " + name + " has duplicate entries.";

        CpmFile& f = files[{e[0], name}];
        f.user = e[0];
        f.name = name;
        f.size = std::max(f.size, (static_cast<size_t>(extent) * 128 + e[15]) * RECORD);
        f.readOnly = f.readOnly || (e[9] & 0x80);
    }

    files_.clear();
    for (const auto& f : files)
        files_.push_back(f.second);
    return true;
}

bool CpmImage::read(int user, const std::string& name, std::vector<uint8_t>& data,
                    std::string& error) const
{
    const CpmFile* file = find(user, name);
    if (!file) {
        error = "File not found.";
        return false;
    }

    // Parts of a random access file that were never written read as zeros.
    const auto& g = *geometry_;
    data.assign(file->size, 0);
    for (size_t i = 0; i < static_cast<size_t>(g.directoryEntries); ++i) {
        if (!matches(i, user, name))
            continue;
        size_t first = static_cast<size_t>(extentNumber(&directory_[i * ENTRY])
                                           / (g.extentMask + 1)) * g.entryRecords();
        for (int b : blocksOf(i)) {
            for (int r = 0; r < g.blockRecords(); ++r, ++first)
                if (b != 0 && (first + 1) * RECORD <= data.size()
                    && !readRecord(static_cast<size_t>(b) * g.blockRecords() + r,
                                   &data[first * RECORD], error))
                    return false;
        }
    }
    return true;
}

// Always start from what is in the file now, not what was there earlier.
bool CpmImage::prepareChange(std::string& error)
{
    if (!isOpen()) {
        error = "No disk image is open.";
        return false;
    }
    if (!reload(error))
        return false;
    error = damage_;
    return damage_.empty();
}

bool CpmImage::write(int user, const std::string& name, const std::vector<uint8_t>& data,
                     std::string& error)
{
    if (user < 0 || user >= CPM_USERS || name.empty() || cpmNameFromHost(name) != name) {
        error = "Not a valid CP/M file name.";
        return false;
    }
    if (!prepareChange(error))
        return false;

    const auto& g = *geometry_;
    size_t records = (data.size() + RECORD - 1) / RECORD;
    size_t entries = std::max<size_t>(1, (records + g.entryRecords() - 1) / g.entryRecords());
    size_t blocks = (records + g.blockRecords() - 1) / g.blockRecords();

    // The space of a file being replaced is available, but used only when
    // there is no other, so an interrupted copy usually leaves the old file.
    std::vector<uint8_t> directory = directory_;
    std::vector<int> available, reclaimed;
    std::vector<size_t> slots;
    for (int b = 0; b < g.blocks; ++b)
        if (!used_[b])
            available.push_back(b);
    for (size_t i = 0; i < static_cast<size_t>(g.directoryEntries); ++i) {
        if (matches(i, user, name)) {
            directory[i * ENTRY] = UNUSED;
            for (int b : blocksOf(i))
                if (b >= g.directoryBlocks)
                    reclaimed.push_back(b);
        }
        if (directory[i * ENTRY] == UNUSED)
            slots.push_back(i);
    }
    available.insert(available.end(), reclaimed.begin(), reclaimed.end());

    if (blocks > available.size()) {
        error = "Not enough free space on the disk.";
        return false;
    }
    if (entries > slots.size()) {
        error = "The disk directory is full.";
        return false;
    }

    std::vector<size_t> written;
    for (size_t r = 0; r < blocks * g.blockRecords(); ++r) {
        uint8_t record[RECORD];
        std::memset(record, CTRL_Z, RECORD);
        if (r * RECORD < data.size())
            std::memcpy(record, &data[r * RECORD], std::min(RECORD, data.size() - r * RECORD));
        size_t where = static_cast<size_t>(available[r / g.blockRecords()]) * g.blockRecords()
            + r % g.blockRecords();
        if (r < records) {
            writeRecord(where, record);
            written.push_back(where);
        }
    }

    size_t dot = name.find('.');
    std::string base = name.substr(0, dot);
    std::string type = dot == std::string::npos ? "" : name.substr(dot + 1);
    size_t block = 0;
    for (size_t i = 0; i < entries; ++i) {
        size_t count = std::min<size_t>(records - i * g.entryRecords(), g.entryRecords());
        size_t last = count ? (count - 1) / 128 : 0;    // extent within this entry
        size_t extent = i * (g.extentMask + 1) + last;
        uint8_t* e = &directory[slots[i] * ENTRY];
        std::memset(e, 0, ENTRY);
        std::memset(e + 1, ' ', 11);
        e[0] = static_cast<uint8_t>(user);
        std::memcpy(e + 1, base.data(), base.size());
        std::memcpy(e + 9, type.data(), type.size());
        e[12] = static_cast<uint8_t>(extent % 32);
        e[14] = static_cast<uint8_t>(extent / 32);
        e[15] = static_cast<uint8_t>(count - last * 128);
        for (int b = 0; b < g.entryBlocks() && block < blocks; ++b, ++block) {
            int n = available[block];
            if (g.wideBlocks()) {
                e[16 + 2 * b] = static_cast<uint8_t>(n);
                e[17 + 2 * b] = static_cast<uint8_t>(n >> 8);
            } else {
                e[16 + b] = static_cast<uint8_t>(n);
            }
        }
    }
    return commit(written, directory, error);
}

bool CpmImage::remove(int user, const std::string& name, std::string& error)
{
    if (!prepareChange(error))
        return false;
    if (!find(user, name)) {
        error = "File not found.";
        return false;
    }
    std::vector<uint8_t> directory = directory_;
    for (size_t i = 0; i < static_cast<size_t>(geometry_->directoryEntries); ++i)
        if (matches(i, user, name))
            directory[i * ENTRY] = UNUSED;
    return commit({}, directory, error);
}

// Write the changed sectors to the file, the directory last, then read the
// image back so that what is shown is what is on disk.
bool CpmImage::commit(const std::vector<size_t>& dataRecords,
                      const std::vector<uint8_t>& directory, std::string& error)
{
    std::fstream out(path_, std::ios::binary | std::ios::in | std::ios::out);
    auto put = [&](size_t record) {
        int track, sector;
        size_t offset = slotOffset(record, track, sector);
        out.seekp(static_cast<std::streamoff>(offset));
        out.write(reinterpret_cast<const char*>(&image_[offset]), SLOT);
    };

    for (size_t r : dataRecords)
        put(r);
    out.flush();
    for (size_t r = 0; out && r < directory.size() / RECORD; ++r)
        if (std::memcmp(&directory[r * RECORD], &directory_[r * RECORD], RECORD) != 0) {
            writeRecord(r, &directory[r * RECORD]);
            put(r);
        }
    out.close();

    bool written = !out.fail();
    if (!reload(error))
        return false;
    if (!written)
        error = "Cannot write to the disk image.";
    return written;
}

std::string cpmNameFromHost(const std::string& hostName)
{
    size_t dot = hostName.rfind('.');
    if (dot == 0)
        dot = std::string::npos;

    auto convert = [](const std::string& s, size_t limit) {
        std::string out;
        for (char c : s) {
            if ((c & 0xC0) == 0x80)
                continue;                       // rest of a UTF-8 character
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
            if (out.size() < limit)
                out += allowedInName(c) ? c : '_';
        }
        return out;
    };
    std::string name = convert(hostName.substr(0, dot), 8);
    std::string type = dot == std::string::npos ? "" : convert(hostName.substr(dot + 1), 3);
    return type.empty() ? name : name + "." + type;
}

std::string hostNameFromCpm(const std::string& cpmName)
{
    // entryName() puts the only separator last, so any other dot is part of
    // the name itself.
    size_t dot = cpmName.rfind('.');
    std::string out = cpmName;
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i] <= ' ' || out[i] == 0x7F || std::strchr("<>:\"/\\|?*", out[i])
            || (out[i] == '.' && (i != dot || i == 0 || i + 1 == out.size())))
            out[i] = '_';

    // Windows reserves device names, with or without an extension.
    static const std::set<std::string> RESERVED = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    std::string base = out.substr(0, out.find('.'));
    std::transform(base.begin(), base.end(), base.begin(),
                   [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
    return RESERVED.count(base) ? "_" + out : out;
}

void trimTextPadding(std::vector<uint8_t>& data)
{
    auto end = std::find(data.begin(), data.end(), CTRL_Z);
    if (end == data.end())
        return;
    bool text = std::all_of(data.begin(), end, [](uint8_t c) {
        return (c >= ' ' && c < 0x7F) || (c >= 0x07 && c <= 0x0D) || c == 0x1B;
    });

    // Some programs leave old data after the ^Z in the last record.
    bool padding = data.end() - end <= static_cast<std::ptrdiff_t>(RECORD)
        || std::all_of(end, data.end(), [](uint8_t c) { return c == CTRL_Z; });
    if (text && padding)
        data.erase(end, data.end());
}
