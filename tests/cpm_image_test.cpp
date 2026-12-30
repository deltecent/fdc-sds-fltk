// CP/M disk image tests, run on blank images generated here.

#include "../src/cpm_image.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<uint8_t>;

int failures = 0;

void check(bool ok, const std::string& what)
{
    if (!ok) {
        ++failures;
        std::printf("FAIL  %s\n", what.c_str());
    }
}

struct Format {
    const char* name;
    int tracks, sectors, dataTrack;
    size_t padding, blockSize, freeBlocks, entries, entryBytes;
};

const Format FORMATS[] = {
    {"Minidisk", 35, 16, 4, 80, 1024, 61, 32, 16384},
    {"Eight inch", 77, 32, 6, 96, 2048, 148, 64, 16384},
    {"FDC+ 8Mb", 2048, 32, 6, 0, 4096, 2042, 512, 32768},
};
const Format& MINI = FORMATS[0];
const Format& EIGHT = FORMATS[1];
const Format& BIG = FORMATS[2];

const fs::path IMAGE = fs::temp_directory_path() / "fdcsds_cpm_image_test.dsk";

Bytes load()
{
    std::ifstream in(IMAGE, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

void store(const Bytes& data)
{
    std::ofstream out(IMAGE, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

// A freshly formatted disk: every sector filled with E5.
void format(const Format& f)
{
    Bytes image;
    for (int t = 0; t < f.tracks; ++t)
        for (int s = 0; s < f.sectors; ++s) {
            uint8_t slot[137] = {};
            bool data = t % 128 >= f.dataTrack;
            slot[0] = static_cast<uint8_t>(t | 0x80);
            std::memset(slot + (data ? 7 : 3), 0xE5, 128);
            slot[data ? 135 : 131] = 0xFF;
            slot[data ? 4 : 132] = 0x80;    // 128 * E5h
            if (data)
                slot[1] = static_cast<uint8_t>(f.sectors == 32 ? s * 17 % 32 : s);
            else
                slot[2] = 1;
            image.insert(image.end(), slot, slot + 137);
        }
    image.resize(image.size() + f.padding);
    store(image);
}

Bytes pattern(size_t size, unsigned seed)
{
    Bytes data(size);
    for (auto& b : data) {
        seed = seed * 1103515245 + 12345;
        b = static_cast<uint8_t>(seed >> 16);
    }
    return data;
}

Bytes padded(Bytes data)
{
    data.resize((data.size() + 127) / 128 * 128, 0x1A);
    return data;
}

Bytes text(const std::string& s)
{
    return Bytes(s.begin(), s.end());
}

void testRoundTrip(const Format& f)
{
    std::string n = f.name, error;
    format(f);
    CpmImage image;
    check(image.open(IMAGE, error), n + ": opens (" + error + ")");
    check(image.formatName() == n, n + ": recognized");
    check(image.freeBytes() == f.freeBlocks * f.blockSize, n + ": free space when blank");

    const size_t sizes[] = {0, 1, 128, 129, 1024, 1025, 4096, 16256, 16384, 16385};
    int i = 0;
    for (size_t size : sizes) {
        ++i;
        check(image.write(i % 16, "FILE" + std::to_string(i) + ".DAT", pattern(size, i), error),
              n + ": write " + std::to_string(size) + " " + error);
    }
    CpmImage again;
    check(again.open(IMAGE, error) && again.damage().empty(), n + ": reopens clean");
    i = 0;
    for (size_t size : sizes) {
        ++i;
        Bytes data;
        check(again.read(i % 16, "FILE" + std::to_string(i) + ".DAT", data, error)
                  && data == padded(pattern(size, i)),
              n + ": reads back " + std::to_string(size));
    }

    i = 0;
    for (size_t size : sizes) {
        (void)size;
        ++i;
        check(image.remove(i % 16, "FILE" + std::to_string(i) + ".DAT", error), n + ": remove");
    }
    check(image.files().empty() && image.freeBytes() == f.freeBlocks * f.blockSize,
          n + ": all space returned");
}

void testFull(const Format& f)
{
    std::string n = f.name, error;
    format(f);
    CpmImage image;
    image.open(IMAGE, error);
    size_t space = image.freeBytes();

    Bytes before = load();
    check(!image.write(0, "BIG", Bytes(space + 1), error), n + ": too big is refused");
    check(load() == before, n + ": refused write changes nothing");

    Bytes all = pattern(space, 7), data;
    check(image.write(0, "BIG", all, error), n + ": fills the disk " + error);
    check(image.freeBytes() == 0, n + ": no space left");
    check(image.write(0, "BIG", pattern(space, 8), error), n + ": replaces a file on a full disk");
    check(image.read(0, "BIG", data, error) && data == pattern(space, 8), n + ": full disk reads back");
    size_t entries = (space + f.entryBytes - 1) / f.entryBytes;
    check(entries <= f.entries, n + ": test is consistent");

    format(f);
    image.open(IMAGE, error);
    for (size_t i = 0; i < f.entries; ++i)
        check(image.write(3, "F" + std::to_string(i), {}, error), n + ": fills the directory");
    check(!image.write(3, "ONEMORE", {}, error), n + ": full directory is refused");
    check(image.write(3, "F0", {1}, error), n + ": replaces with a full directory");
}

void testUsersAndReplace()
{
    std::string error;
    format(EIGHT);
    CpmImage image;
    image.open(IMAGE, error);
    image.write(0, "A.TXT", pattern(5000, 1), error);
    image.write(5, "A.TXT", pattern(300, 2), error);
    image.write(0, "A.TXT", pattern(200, 3), error);
    Bytes data;
    check(image.files().size() == 2, "same name in two users");
    check(image.read(0, "A.TXT", data, error) && data == padded(pattern(200, 3)), "user 0 replaced");
    check(image.read(5, "A.TXT", data, error) && data == padded(pattern(300, 2)), "user 5 untouched");
    image.remove(0, "A.TXT", error);
    check(!image.find(0, "A.TXT") && image.find(5, "A.TXT"), "remove is per user");
    check(!image.write(0, "lower.txt", {}, error) && !image.write(16, "A", {}, error),
          "bad names and users are refused");
}

// Exact bytes, worked out by hand from the BIOS.
void testLayout()
{
    std::string error;
    CpmImage image;

    format(EIGHT);
    image.open(IMAGE, error);
    image.write(2, "HI.TXT", Bytes(129, 1), error);
    Bytes raw = load();
    const uint8_t* s = &raw[2 * 32 * 137];              // track 2 sector 0
    const uint8_t entry[] = {2, 'H', 'I', ' ', ' ', ' ', ' ', ' ', ' ', 'T', 'X', 'T',
                             0, 0, 0, 2, 2, 0};
    check(std::memcmp(s + 3, entry, sizeof(entry)) == 0, "eight inch directory entry");
    check(s[0] == 0x82 && s[1] == 0 && s[2] == 1 && s[131] == 0xFF, "system sector header");
    s = &raw[3 * 32 * 137];                             // block 2 is track 3
    check(s[3] == 1 && s[132] == 128, "first record of block 2");
    check(raw[(3 * 32 + 8) * 137 + 4] == 0x1A, "second record is skewed by 8");

    // Block 4 starts on track 4; block 8 on track 6, the first data track.
    format(EIGHT);
    image.open(IMAGE, error);
    image.write(0, "X", Bytes(7 * 2048, 2), error);     // blocks 2 to 8
    raw = load();
    s = &raw[(6 * 32 + 2) * 137];                       // fifth record: sector 2
    check(s[0] == 0x86 && s[1] == 2 && s[4] == 0 && s[7] == 2 && s[135] == 0xFF, "data sector");
    image.write(0, "Y", Bytes(2048, 3), error);         // block 9, rest of the track
    raw = load();
    s = &raw[(6 * 32 + 17) * 137];                      // sector 1 is in slot 17
    check(s[1] == 1 && s[4] == 128 * 3 % 256 && s[7] == 3, "Altair skew on an odd sector");

    // The Minidisk has data sectors from track 4 and no Altair skew.
    format(MINI);
    image.open(IMAGE, error);
    image.write(0, "Z", Bytes(1024, 4), error);         // block 1, sectors 1 to 15
    raw = load();
    s = &raw[(4 * 16 + 1) * 137];
    check(s[0] == 0x84 && s[1] == 1 && s[7] == 4 && s[135] == 0xFF, "Minidisk data sector");

    // The system layout recurs at track 128 of an 8Mb disk.
    format(BIG);
    image.open(IMAGE, error);
    image.write(0, "BIG.DAT", Bytes(140 * 4096, 5), error);
    raw = load();
    s = &raw[128 * 32 * 137];
    check(s[0] == 0x80 && s[2] == 1 && s[3] == 5 && s[131] == 0xFF, "track 128 system layout");
    s = &raw[2 * 32 * 137 + 3];                         // first entry covers extents 0 and 1
    check(s[12] == 1 && s[15] == 128 && s[16] == 4 && s[17] == 0, "8Mb directory entry");
    s += 3 * 32;
    check(s[12] == 7 && s[14] == 0, "8Mb fourth entry");
}

void testRejects()
{
    std::string error;
    CpmImage image;

    store(Bytes(1000));
    check(!image.open(IMAGE, error) && !image.isOpen(), "wrong size");

    store(Bytes(337664));
    check(!image.open(IMAGE, error), "bad sectors in the directory");

    // Good sectors, but not a CP/M directory.
    format(EIGHT);
    Bytes raw = load();
    uint8_t* s = &raw[2 * 32 * 137];
    std::memset(s + 3, 0, 128);
    s[132] = 0;
    store(raw);
    check(!image.open(IMAGE, error), "zeros are not a directory");

    // A bad sector in a file is reported, a wrong sector number is not.
    format(EIGHT);
    image.open(IMAGE, error);
    image.write(0, "X", Bytes(7 * 2048, 2), error);
    raw = load();
    raw[(6 * 32 + 2) * 137 + 1] = 9;
    store(raw);
    Bytes data;
    check(image.reload(error) && image.read(0, "X", data, error), "sector number is ignored");
    raw[(6 * 32 + 2) * 137 + 50] ^= 1;
    store(raw);
    check(image.reload(error) && !image.read(0, "X", data, error), "bad checksum is reported");

    // Two files claiming the same block: readable, but not to be changed.
    format(EIGHT);
    image.open(IMAGE, error);
    image.write(0, "A", {1}, error);
    image.write(0, "B", {2}, error);
    raw = load();
    s = &raw[2 * 32 * 137];
    s[132] = static_cast<uint8_t>(s[132] - s[3 + 32 + 16] + s[3 + 16]);
    s[3 + 32 + 16] = s[3 + 16];
    store(raw);
    check(image.reload(error) && !image.damage().empty(), "shared block is detected");
    check(!image.write(0, "C", {}, error) && !image.remove(0, "A", error) && load() == raw,
          "damaged disk is not changed");
}

void testNames()
{
    check(cpmNameFromHost("hello.txt") == "HELLO.TXT", "upper case");
    check(cpmNameFromHost("long file name.text") == "LONG_FIL.TEX", "8.3");
    check(cpmNameFromHost("a.b.c") == "A_B.C", "one dot");
    check(cpmNameFromHost("caf\xC3\xA9.x") == "CAF_.X", "UTF-8");
    check(cpmNameFromHost("noext") == "NOEXT" && cpmNameFromHost("dot.") == "DOT", "no type");
    check(hostNameFromCpm("A/B.C?M") == "A_B.C_M", "unsafe characters");
    check(hostNameFromCpm("CON.COM") == "_CON.COM" && hostNameFromCpm("CONS.COM") == "CONS.COM",
          "device names");
    check(hostNameFromCpm("..") == "__" && hostNameFromCpm("X") == "X", "dots");
}

void testTrim()
{
    auto trimmed = [](Bytes data) { trimTextPadding(data); return data; };
    Bytes com = {0xC3, 0, 1, 0x1A, 0x1A};
    Bytes longTail = text("abc\x1A" + std::string(200, 'x'));
    check(trimmed(text("abc\r\n\x1A\x1A")) == text("abc\r\n"), "text is trimmed");
    check(trimmed(text("abc\x1Ajunk")) == text("abc"), "junk after ^Z is trimmed");
    check(trimmed(text("abc" + std::string(1000, '\x1A'))) == text("abc"), "long padding is trimmed");
    check(trimmed(com) == com, "programs are not trimmed");
    check(trimmed(longTail) == longTail, "data after ^Z is kept");
    check(trimmed({}).empty(), "empty file");
}

} // namespace

int main()
{
    for (const auto& f : FORMATS) {
        testRoundTrip(f);
        testFull(f);
    }
    testUsersAndReplace();
    testLayout();
    testRejects();
    testNames();
    testTrim();
    std::error_code ec;
    fs::remove(IMAGE, ec);
    std::printf(failures ? "%d failed\n" : "All tests passed\n", failures);
    return failures ? 1 : 0;
}
