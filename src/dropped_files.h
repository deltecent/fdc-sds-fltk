// The files named by text from a drag and drop.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

// There is one path per line, except that X11 gives file:// addresses with
// special characters written as %20 and so on. Anything that is not an
// existing file or folder is left out.
std::vector<std::filesystem::path> droppedFiles(const std::string& text);
