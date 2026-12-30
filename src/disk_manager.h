// Disk Manager window: copies files between this computer and CP/M disk
// images, and deletes files from them. An image that is mounted in a drive
// can be read but not changed, because the Altair may be using it.
#pragma once

#include "cpm_image.h"

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Fl_Box;
class Fl_Button;
class Fl_Check_Button;
class Fl_Choice;
class Fl_Double_Window;
class Fl_Output;
class Fl_Preferences;
class FileList;

// True if both paths name the same existing file, however they are written.
bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b);

class DiskManager {
public:
    // Returns the drive number an image is mounted in, or -1.
    using MountedDrive = std::function<int(const std::filesystem::path&)>;

    DiskManager(Fl_Preferences& prefs, MountedDrive mountedDrive);

    void show();
    void hide();
    void savePreferences();

    // Call after a drive is loaded or unloaded.
    void mountsChanged();

    // True if path is open here and is not mounted, so it could be changed.
    bool isEditing(const std::filesystem::path& path) const;

    // True once after path has been changed here.
    bool takeChanged(const std::filesystem::path& path);

private:
    struct HostEntry {
        std::filesystem::path path;
        std::string name;
        bool folder = false;
        uintmax_t size = 0;
    };
    struct Upload {
        std::filesystem::path path;
        int user = 0;
        std::string name;
    };

    void build();
    void chooseFolder();
    void folderUp();
    void openFolderEntry();
    void openDisk();
    void closeDisk();
    void refresh();
    void refreshHost();
    void showInHostList(const std::vector<std::string>& names);
    void refreshDisk();
    void showInDiskList(const std::set<std::pair<int, std::string>>& names);
    void updateState(const std::string& result = "");
    void copyToDisk();
    void upload(const std::vector<std::filesystem::path>& paths);
    void copyToHost();
    void deleteFromDisk();
    void onKey(FileList* list);
    bool beginChange();
    bool backUp(std::string& error);
    bool canChange() const;
    int uploadUser(const std::filesystem::path& path) const;
    std::vector<CpmFile> selectedFiles() const;

    Fl_Preferences& prefs_;
    MountedDrive mountedDrive_;
    CpmImage image_;
    std::filesystem::path folder_;
    std::vector<HostEntry> hostEntries_;
    std::vector<int> diskRows_;             // index into image_.files(), or -1 for a heading
    std::vector<std::filesystem::path> backedUp_;
    std::vector<std::filesystem::path> changed_;
    FileList* copiedFrom_ = nullptr;        // list Ctrl-C was pressed in

    Fl_Double_Window* window_ = nullptr;
    Fl_Output* folderPath_ = nullptr;
    Fl_Output* diskPath_ = nullptr;
    FileList* hostList_ = nullptr;
    FileList* diskList_ = nullptr;
    Fl_Button* toDisk_ = nullptr;
    Fl_Button* toHost_ = nullptr;
    Fl_Button* delete_ = nullptr;
    Fl_Button* closeDisk_ = nullptr;
    Fl_Choice* user_ = nullptr;
    Fl_Check_Button* trim_ = nullptr;
    Fl_Check_Button* userFolders_ = nullptr;
    Fl_Check_Button* backups_ = nullptr;
    Fl_Box* status_ = nullptr;
};
