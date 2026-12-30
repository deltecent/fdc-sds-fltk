// Drag and drop text, as each platform delivers it.

#include "../src/dropped_files.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const std::string& text, const std::vector<fs::path>& expected, const char* what)
{
    if (droppedFiles(text) != expected) {
        ++failures;
        std::printf("FAIL  %s\n", what);
    }
}

std::string replaced(std::string s, const std::string& from, const std::string& to)
{
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size())
        s.replace(at, from.size(), to);
    return s;
}

} // namespace

int main()
{
    fs::path dir = fs::temp_directory_path() / "fdcsds_dropped_files_test";
    fs::create_directories(dir);
    fs::path spaced = dir / "a b.txt", percent = dir / "50%25.txt", plain = dir / "50%.txt";
    for (const auto& p : {spaced, percent, plain})
        std::ofstream(p) << "x";

    std::string a = spaced.u8string(), b = percent.u8string();
    check(a, {spaced}, "one path");
    check(a + "\n" + b, {spaced, percent}, "paths, one holding what looks like an escape");
    check(dir.u8string() + "/", {dir}, "folder with a trailing slash");
    check(a + ".gone\n\nhello\n", {}, "things that are not files");
    check("", {}, "nothing");

    // On Windows the path in an address would start with a drive letter, but
    // addresses are only delivered by X11.
    if (a[0] == '/') {
        std::string escaped = replaced(a, " ", "%20");
        std::string escapedPercent = replaced(plain.u8string(), "%", "%25");
        check("file://" + escaped + "\r\nfile://" + escapedPercent + "\r\n", {spaced, plain},
              "X11 addresses");
        check("file://localhost" + escaped + "\r\n", {spaced}, "address with a host");
        check("https://example.com/a\r\n", {}, "web address");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf(failures ? "%d failed\n" : "All tests passed\n", failures);
    return failures ? 1 : 0;
}
