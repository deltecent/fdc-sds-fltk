#include "dropped_files.h"

#include <cstdlib>
#include <sstream>

namespace fs = std::filesystem;

namespace {

bool isHex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

std::string percentDecoded(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && isHex(s[i + 1]) && isHex(s[i + 2])) {
            out += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

} // namespace

std::vector<fs::path> droppedFiles(const std::string& text)
{
    std::vector<fs::path> paths;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        // file://host/path; the host is normally empty.
        bool address = line.compare(0, 7, "file://") == 0;
        if (address) {
            size_t slash = line.find('/', 7);
            line = slash == std::string::npos ? "" : line.substr(slash);
        }

        // A percent sign in a plain path is just a percent sign.
        std::error_code ec;
        fs::path path = fs::u8path(address ? percentDecoded(line) : line);
        if (!path.has_filename())
            path = path.parent_path();          // folder with a trailing slash
        if (path.is_absolute() && fs::exists(path, ec))
            paths.push_back(path);
    }
    return paths;
}
