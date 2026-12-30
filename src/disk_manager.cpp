#include "disk_manager.h"
#include "dropped_files.h"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Flex.H>
#include <FL/Fl_Multi_Browser.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_Output.H>
#include <FL/Fl_Preferences.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <utility>

namespace fs = std::filesystem;

namespace {

constexpr int SIZE_COLUMN = 100;
constexpr uintmax_t MAX_UPLOAD = 8 * 1024 * 1024;   // larger than any disk
constexpr size_t MAX_LISTED = 10;                   // names shown in a message

std::string withCommas(uintmax_t n)
{
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
        s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string count(size_t n)
{
    return std::to_string(n) + (n == 1 ? " file" : " files");
}

std::string listed(const std::vector<std::string>& lines)
{
    std::string out;
    for (size_t i = 0; i < lines.size() && i < MAX_LISTED; ++i)
        out += "\n    " + lines[i];
    if (lines.size() > MAX_LISTED)
        out += "\n    ...and " + std::to_string(lines.size() - MAX_LISTED) + " more";
    return out;
}

// A browser line. "@." stops '@' in a file name from being taken as a format.
std::string row(const std::string& name, const std::string& size, const char* format = "")
{
    std::string shown = name;
    std::replace_if(shown.begin(), shown.end(),
                    [](char c) { return static_cast<unsigned char>(c) < ' '; }, '_');
    return std::string(format) + "@." + shown + "\t" + format + "@r@." + size;
}

std::string upperCase(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 32);
    return s;
}

// The user number of a folder named USER0 to USER15, or -1.
int userFolder(const std::string& name)
{
    for (int u = 0; u < CPM_USERS; ++u)
        if (upperCase(name) == "USER" + std::to_string(u))
            return u;
    return -1;
}

bool isHidden(const fs::path& path)
{
    return path.filename().u8string().substr(0, 1) == ".";
}

bool readFile(const fs::path& path, std::vector<uint8_t>& data, std::string& error)
{
    std::error_code ec;
    uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    if (size > MAX_UPLOAD) {
        error = "Too large for a CP/M disk.";
        return false;
    }
    data.resize(static_cast<size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in || (size > 0 && !in.read(reinterpret_cast<char*>(data.data()),
                                     static_cast<std::streamsize>(size)))) {
        error = "Cannot read the file.";
        return false;
    }
    return true;
}

bool writeFile(const fs::path& path, const std::vector<uint8_t>& data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    return !out.fail();
}

bool contains(const std::vector<fs::path>& paths, const fs::path& path)
{
    return std::any_of(paths.begin(), paths.end(),
                       [&](const fs::path& p) { return sameFile(p, path); });
}

Fl_Button* button(const char* label, int width, std::function<void()>& action)
{
    auto* b = new Fl_Button(0, 0, width, 26, label);
    b->labelsize(12);
    b->callback([](Fl_Widget*, void* f) { (*static_cast<std::function<void()>*>(f))(); }, &action);
    return b;
}

Fl_Output* pathBox()
{
    auto* o = new Fl_Output(0, 0, 100, 24);
    o->box(FL_FLAT_BOX);
    o->color(FL_BACKGROUND_COLOR);
    o->textsize(12);
    return o;
}

} // namespace

bool sameFile(const fs::path& a, const fs::path& b)
{
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

// Two column list of names and sizes with multiple selection. Dragging a
// selected line drags the selected files; any other drag changes the selection.
class FileList : public Fl_Multi_Browser {
public:
    FileList() : Fl_Multi_Browser(0, 0, 100, 100)
    {
        textsize(13);
        linespacing(3);
        column_widths(widths_);
    }

    std::function<void()> onKey;
    std::function<void()> onDoubleClick;

    // Files can be dropped from the other list, or, with a null list, from
    // another program.
    std::function<bool(const FileList* from)> canDrop;
    std::function<void(const FileList* from, const std::string& text)> onDrop;

    void resize(int x, int y, int w, int h) override
    {
        widths_[0] = std::max(100, w - SIZE_COLUMN - Fl::scrollbar_size() - 8);
        Fl_Multi_Browser::resize(x, y, w, h);
    }

    int handle(int event) override
    {
        if (event == FL_KEYBOARD) {
            int key = Fl::event_key();
            bool command = Fl::event_state(FL_COMMAND) != 0;
            if (key == FL_F + 5 || key == FL_Delete || key == FL_BackSpace
                || (command && (key == 'c' || key == 'v' || key == 'a'))) {
                if (onKey)
                    onKey();
                return 1;
            }
        }
        switch (event) {
        case FL_PUSH:
            pressed_ = onSelectedLine();
            if (pressed_) {
                take_focus();
                return 1;
            }
            break;
        case FL_DRAG:
            if (!pressed_)
                break;
            if (!Fl::event_is_click()) {
                pressed_ = false;
                startDrag();
            }
            return 1;
        case FL_RELEASE:
            // It was only a click, so select the line under the mouse.
            if (pressed_) {
                pressed_ = false;
                Fl_Multi_Browser::handle(FL_PUSH);
            }
            break;
        case FL_DND_ENTER:
        case FL_DND_DRAG:
        case FL_DND_RELEASE:
            dropping_ = event == FL_DND_RELEASE && canDrop(dragged_);
            return canDrop(dragged_);
        case FL_DND_LEAVE:
            return 1;
        case FL_PASTE:
            if (dropping_) {
                // Finish the drag before showing any message.
                dropping_ = false;
                droppedFrom_ = dragged_;
                droppedText_.assign(Fl::event_text(), static_cast<size_t>(Fl::event_length()));
                Fl::add_timeout(0, [](void* self) {
                    auto* list = static_cast<FileList*>(self);
                    list->onDrop(list->droppedFrom_, list->droppedText_);
                }, this);
            }
            return 1;
        default:
            break;
        }

        int handled = Fl_Multi_Browser::handle(event);
        if (event == FL_RELEASE && Fl::event_clicks() > 0 && Fl::event_inside(this)) {
            Fl::event_clicks(0);
            if (onDoubleClick)
                onDoubleClick();
        }
        return handled;
    }

private:
    bool onSelectedLine()
    {
        int x, y, w, h;
        bbox(x, y, w, h);
        if (Fl::event_button() != FL_LEFT_MOUSE || Fl::event_state(FL_SHIFT | FL_CTRL | FL_COMMAND)
            || !Fl::event_inside(x, y, w, h))
            return false;
        void* line = find_item(Fl::event_y());
        return line && item_selected(line);
    }

    // Other programs see only this text; FLTK cannot drag files to them.
    void startDrag()
    {
        static const char TEXT[] = "Disk Manager files";
        Fl::remove_timeout(endDrag);
        dragged_ = this;
        Fl::copy(TEXT, static_cast<int>(sizeof(TEXT) - 1), 0);
        Fl::dnd();
        // The drop can be delivered after dnd() returns, so forget the source
        // only when events already waiting have been handled.
        Fl::add_timeout(0.5, endDrag);
    }

    static void endDrag(void*) { dragged_ = nullptr; }

    static const FileList* dragged_;        // list being dragged from
    bool pressed_ = false;                  // mouse went down on a selected line
    bool dropping_ = false;
    const FileList* droppedFrom_ = nullptr;
    std::string droppedText_;
    int widths_[2] = {200, 0};
};

const FileList* FileList::dragged_ = nullptr;

DiskManager::DiskManager(Fl_Preferences& prefs, MountedDrive mountedDrive)
    : prefs_(prefs), mountedDrive_(std::move(mountedDrive))
{
}

void DiskManager::build()
{
    int w, h;
    prefs_.get("ManagerWidth", w, 900);
    prefs_.get("ManagerHeight", h, 600);
    window_ = new Fl_Double_Window(std::max(w, 840), std::max(h, 360), "Disk Manager");
    window_->callback([](Fl_Widget*, void* self) {
        // Escape must not close the window, as in the main window.
        if (Fl::event() != FL_SHORTCUT || Fl::event_key() != FL_Escape)
            static_cast<DiskManager*>(self)->hide();
    }, this);

    // Button actions live as long as the program, like the window.
    static std::function<void()> choose, up, reread, toDisk, open, close, toHost, erase;
    choose = [this] { chooseFolder(); };
    up = [this] { folderUp(); };
    reread = [this] { refresh(); };
    toDisk = [this] { copyToDisk(); };
    open = [this] { openDisk(); };
    close = [this] { closeDisk(); };
    toHost = [this] { copyToHost(); };
    erase = [this] { deleteFromDisk(); };

    auto* page = new Fl_Flex(0, 0, window_->w(), window_->h(), Fl_Flex::COLUMN);
    page->margin(8, 8, 8, 4);
    page->gap(6);

    auto* panes = new Fl_Flex(Fl_Flex::ROW);
    panes->gap(10);

    auto* left = new Fl_Flex(Fl_Flex::COLUMN);
    left->gap(4);
    auto* leftButtons = new Fl_Flex(Fl_Flex::ROW);
    leftButtons->gap(6);
    leftButtons->fixed(button("Choose Folder", 104, choose), 104);
    leftButtons->fixed(button("Up", 44, up), 44);
    leftButtons->fixed(button("Refresh", 66, reread), 66);
    toDisk_ = button("Copy to DSK @>", 116, toDisk);
    leftButtons->fixed(toDisk_, 116);
    new Fl_Box(0, 0, 0, 0);
    leftButtons->end();
    left->fixed(leftButtons, 26);
    folderPath_ = pathBox();
    left->fixed(folderPath_, 24);
    hostList_ = new FileList();
    left->end();

    auto* right = new Fl_Flex(Fl_Flex::COLUMN);
    right->gap(4);
    auto* rightButtons = new Fl_Flex(Fl_Flex::ROW);
    rightButtons->gap(6);
    rightButtons->fixed(button("Open DSK", 76, open), 76);
    closeDisk_ = button("Close", 50, close);
    rightButtons->fixed(closeDisk_, 50);
    toHost_ = button("@< Copy to PC", 104, toHost);
    rightButtons->fixed(toHost_, 104);
    delete_ = button("Delete", 58, erase);
    rightButtons->fixed(delete_, 58);
    user_ = new Fl_Choice(0, 0, 84, 26);
    user_->textsize(12);
    user_->add("All users");
    for (int u = 0; u < CPM_USERS; ++u)
        user_->add(("User " + std::to_string(u)).c_str());
    user_->value(0);
    user_->callback([](Fl_Widget*, void* self) {
        static_cast<DiskManager*>(self)->refreshDisk();
        static_cast<DiskManager*>(self)->updateState();
    }, this);
    rightButtons->fixed(user_, 84);
    new Fl_Box(0, 0, 0, 0);
    rightButtons->end();
    right->fixed(rightButtons, 26);
    diskPath_ = pathBox();
    right->fixed(diskPath_, 24);
    diskList_ = new FileList();
    right->end();
    panes->end();

    auto* options = new Fl_Flex(Fl_Flex::ROW);
    trim_ = new Fl_Check_Button(0, 0, 170, 22, "Trim ^Z from text files");
    userFolders_ = new Fl_Check_Button(0, 0, 190, 22, "Put files in USER folders");
    backups_ = new Fl_Check_Button(0, 0, 150, 22, "Back up DSK first");
    backups_->tooltip("Copy the disk image to a .bak file before changing it");
    for (auto* c : {trim_, userFolders_, backups_})
        c->labelsize(12);
    options->fixed(trim_, 165);
    options->fixed(userFolders_, 185);
    options->fixed(backups_, 135);
    auto* help = new Fl_Box(0, 0, 100, 22);
    std::string command = FL_COMMAND == FL_META ? "Cmd" : "Ctrl";
    help->copy_label((command + "+C / " + command
                      + "+V copy, F5 copies across, Del deletes").c_str());
    help->labelsize(11);
    help->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
    options->end();
    page->fixed(options, 22);

    status_ = new Fl_Box(0, 0, 100, 20);
    status_->labelsize(12);
    status_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
    page->fixed(status_, 20);
    page->end();
    window_->end();
    window_->resizable(page);
    window_->size_range(840, 360);

    hostList_->onKey = [this] { onKey(hostList_); };
    diskList_->onKey = [this] { onKey(diskList_); };
    hostList_->onDoubleClick = [this] { openFolderEntry(); };

    hostList_->canDrop = [this](const FileList* from) { return from == diskList_; };
    hostList_->onDrop = [this](const FileList*, const std::string&) { copyToHost(); };
    diskList_->canDrop = [this](const FileList* from) { return from != diskList_ && canChange(); };
    diskList_->onDrop = [this](const FileList* from, const std::string& text) {
        if (from)
            copyToDisk();
        else
            upload(droppedFiles(text));
    };

    int value;
    prefs_.get("ManagerTrim", value, 1);
    trim_->value(value);
    prefs_.get("ManagerUserFolders", value, 0);
    userFolders_->value(value);
    prefs_.get("ManagerBackups", value, 1);
    backups_->value(value);

    char* saved = nullptr;
    prefs_.get("ManagerFolder", saved, "");
    folder_ = fs::u8path(saved ? saved : "");
    std::free(saved);
    std::error_code ec;
    if (folder_.empty() || !fs::is_directory(folder_, ec))
        folder_ = fs::current_path(ec);
}

void DiskManager::show()
{
    if (!window_)
        build();
    if (!window_->shown())
        refresh();
    window_->show();
}

// Closing the window also closes the image, so it can be loaded in a drive.
void DiskManager::hide()
{
    if (!window_)
        return;
    closeDisk();
    window_->hide();
}

void DiskManager::savePreferences()
{
    if (!window_)
        return;
    prefs_.set("ManagerWidth", window_->w());
    prefs_.set("ManagerHeight", window_->h());
    prefs_.set("ManagerTrim", trim_->value());
    prefs_.set("ManagerUserFolders", userFolders_->value());
    prefs_.set("ManagerBackups", backups_->value());
    prefs_.set("ManagerFolder", folder_.u8string().c_str());
}

void DiskManager::mountsChanged()
{
    // The Altair may write to a mounted image, so it needs a new backup before
    // the next change made here.
    backedUp_.erase(std::remove_if(backedUp_.begin(), backedUp_.end(),
                                   [this](const fs::path& p) { return mountedDrive_(p) >= 0; }),
                    backedUp_.end());
    if (window_ && image_.isOpen())
        refresh();
}

bool DiskManager::isEditing(const fs::path& path) const
{
    return image_.isOpen() && mountedDrive_(image_.path()) < 0 && sameFile(image_.path(), path);
}

bool DiskManager::takeChanged(const fs::path& path)
{
    auto it = std::find_if(changed_.begin(), changed_.end(),
                           [&](const fs::path& p) { return sameFile(p, path); });
    if (it == changed_.end())
        return false;
    changed_.erase(it);
    return true;
}

bool DiskManager::canChange() const
{
    return image_.isOpen() && image_.damage().empty() && mountedDrive_(image_.path()) < 0;
}

void DiskManager::chooseFolder()
{
    Fl_Native_File_Chooser chooser(Fl_Native_File_Chooser::BROWSE_DIRECTORY);
    chooser.title("Choose Folder");
    std::string start = folder_.u8string();
    chooser.directory(start.c_str());
    if (chooser.show() != 0)
        return;
    folder_ = fs::u8path(chooser.filename());
    refreshHost();
    updateState();
}

void DiskManager::folderUp()
{
    if (folder_.has_parent_path())
        folder_ = folder_.parent_path();
    refreshHost();
    updateState();
}

void DiskManager::openFolderEntry()
{
    int line = hostList_->value();
    if (line < 1 || line > static_cast<int>(hostEntries_.size())
        || !hostEntries_[static_cast<size_t>(line - 1)].folder)
        return;
    folder_ = fs::path(hostEntries_[static_cast<size_t>(line - 1)].path);
    refreshHost();
    updateState();
}

void DiskManager::openDisk()
{
    Fl_Native_File_Chooser chooser(Fl_Native_File_Chooser::BROWSE_FILE);
    chooser.title("Open DSK");
    chooser.filter("Disk Image Files\t*.dsk\nAll Files\t*");
    std::string start = (image_.isOpen() ? image_.path().parent_path() : folder_).u8string();
    chooser.directory(start.c_str());
    if (chooser.show() != 0)
        return;

    CpmImage opened;
    std::string error;
    if (!opened.open(fs::u8path(chooser.filename()), error)) {
        fl_alert("%s", error.c_str());
        return;
    }
    image_ = std::move(opened);
    refreshDisk();
    updateState();
}

void DiskManager::closeDisk()
{
    image_.close();
    refreshDisk();
    updateState();
}

void DiskManager::refresh()
{
    std::string error;
    if (image_.isOpen() && !image_.reload(error)) {
        image_.close();
        fl_alert("The disk image was closed.\n%s", error.c_str());
    }
    refreshHost();
    refreshDisk();
    updateState();
}

void DiskManager::refreshHost()
{
    hostEntries_.clear();
    std::error_code ec;
    for (fs::directory_iterator it(folder_, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (isHidden(it->path()))
            continue;
        HostEntry e;
        std::error_code entryError;
        e.path = it->path();
        e.name = e.path.filename().u8string();
        e.folder = it->is_directory(entryError);
        if (!e.folder && !it->is_regular_file(entryError))
            continue;
        if (!e.folder)
            e.size = it->file_size(entryError);
        if (!entryError)
            hostEntries_.push_back(std::move(e));
    }
    std::sort(hostEntries_.begin(), hostEntries_.end(), [](const HostEntry& a, const HostEntry& b) {
        if (a.folder != b.folder)
            return a.folder;
        int ua = a.folder ? userFolder(a.name) : -1, ub = b.folder ? userFolder(b.name) : -1;
        return ua >= 0 && ub >= 0 ? ua < ub : a.name < b.name;
    });

    hostList_->clear();
    for (const auto& e : hostEntries_)
        hostList_->add(e.folder ? row("[" + e.name + "]", "").c_str()
                                : row(e.name, withCommas(e.size)).c_str());
    folderPath_->value(folder_.u8string().c_str());
    if (ec)
        fl_alert("Cannot read the folder: %s", ec.message().c_str());
}

// Select the named entries and scroll to the first one.
void DiskManager::showInHostList(const std::vector<std::string>& names)
{
    int first = 0;
    for (const auto& name : names) {
        // Replacing a file can keep the old name's upper and lower case.
        auto it = std::find_if(hostEntries_.begin(), hostEntries_.end(),
                               [&](const HostEntry& e) { return e.name == name; });
        if (it == hostEntries_.end())
            it = std::find_if(hostEntries_.begin(), hostEntries_.end(), [&](const HostEntry& e) {
                return upperCase(e.name) == upperCase(name);
            });
        if (it == hostEntries_.end())
            continue;
        int line = static_cast<int>(it - hostEntries_.begin()) + 1;
        hostList_->select(line);
        first = first == 0 ? line : std::min(first, line);
    }
    if (first > 0)
        hostList_->make_visible(first);
}

void DiskManager::refreshDisk()
{
    diskList_->clear();
    diskRows_.clear();
    diskPath_->value(image_.isOpen() ? image_.path().u8string().c_str() : "");

    const auto& files = image_.files();
    for (int u = 0; u < CPM_USERS; ++u) {
        if (user_->value() > 0 && user_->value() - 1 != u)
            continue;
        auto n = std::count_if(files.begin(), files.end(), [u](const CpmFile& f) { return f.user == u; });
        if (n == 0)
            continue;
        diskList_->add(row("USER " + std::to_string(u), count(static_cast<size_t>(n)), "@b").c_str());
        diskRows_.push_back(-1);
        for (size_t i = 0; i < files.size(); ++i)
            if (files[i].user == u) {
                diskList_->add(row("    " + files[i].name, withCommas(files[i].size)).c_str());
                diskRows_.push_back(static_cast<int>(i));
            }
    }
}

// Select the files with these users and names and scroll to the first one.
void DiskManager::showInDiskList(const std::set<std::pair<int, std::string>>& names)
{
    int first = 0;
    for (size_t i = 0; i < diskRows_.size(); ++i) {
        if (diskRows_[i] < 0)
            continue;
        const CpmFile& f = image_.files()[static_cast<size_t>(diskRows_[i])];
        if (names.count({f.user, f.name}) == 0)
            continue;
        int line = static_cast<int>(i) + 1;
        diskList_->select(line);
        if (first == 0)
            first = line;
    }
    if (first > 0)
        diskList_->make_visible(first);
}

void DiskManager::updateState(const std::string& result)
{
    for (Fl_Button* b : {closeDisk_, toHost_}) {
        if (image_.isOpen())
            b->activate();
        else
            b->deactivate();
    }
    for (Fl_Button* b : {toDisk_, delete_}) {
        if (canChange())
            b->activate();
        else
            b->deactivate();
    }

    std::string text = "Open a DSK to see its files";
    if (image_.isOpen()) {
        text = std::string(image_.formatName()) + " image, "
            + std::to_string(image_.freeBytes() / 1024) + "K free";
        int drive = mountedDrive_(image_.path());
        if (drive >= 0)
            text += ". Read-only while mounted: unload it from Disk " + std::to_string(drive)
                + " to make changes.";
        else if (!image_.damage().empty())
            text += ". Read-only. " + image_.damage();
    }
    if (!result.empty())
        text = result + "  |  " + text;
    status_->copy_label(text.c_str());
}

void DiskManager::onKey(FileList* list)
{
    int key = Fl::event_key();
    bool fromHost = list == hostList_;
    if (key == 'a') {
        for (int i = 1; i <= list->size(); ++i)
            list->select(i, fromHost ? !hostEntries_[static_cast<size_t>(i - 1)].folder
                                     : diskRows_[static_cast<size_t>(i - 1)] >= 0);
    } else if (key == 'c') {
        copiedFrom_ = list;
    } else if (key == FL_Delete || key == FL_BackSpace) {
        if (!fromHost)
            deleteFromDisk();
    } else if (key == FL_F + 5 ? fromHost : copiedFrom_ == hostList_ && !fromHost) {
        copyToDisk();
    } else if (key == FL_F + 5 || (copiedFrom_ == diskList_ && fromHost)) {
        copyToHost();
    }
}

std::vector<CpmFile> DiskManager::selectedFiles() const
{
    std::vector<CpmFile> out;
    for (size_t i = 0; i < diskRows_.size(); ++i)
        if (diskRows_[i] >= 0 && diskList_->selected(static_cast<int>(i) + 1))
            out.push_back(image_.files()[static_cast<size_t>(diskRows_[i])]);
    return out;
}

// Files go to the user chosen in the list, else the user whose folder they
// are in, else user 0.
int DiskManager::uploadUser(const fs::path& path) const
{
    if (user_->value() > 0)
        return user_->value() - 1;
    return std::max(0, userFolder(path.parent_path().filename().u8string()));
}

// Checks shared by everything that changes the image.
bool DiskManager::beginChange()
{
    std::string error;
    if (!image_.isOpen())
        error = "Open a DSK first.";
    else if (mountedDrive_(image_.path()) >= 0)
        error = "This image is mounted. Unload it before making changes.";
    else if (!image_.damage().empty())
        error = image_.damage() + "\nThe image cannot be changed.";
    else if (backUp(error))
        return true;
    fl_alert("%s", error.c_str());
    return false;
}

// Before the first change to an image, copy it to NAME.bak, replacing any older
// backup. The old backup is kept until the new one is complete. Does nothing
// if backups are turned off.
bool DiskManager::backUp(std::string& error)
{
    if (contains(backedUp_, image_.path()))
        return true;
    if (!std::fstream(image_.path(), std::ios::binary | std::ios::in | std::ios::out)) {
        error = "The disk image is write protected.";
        return false;
    }
    if (!backups_->value())
        return true;
    fs::path backup = image_.path(), partial = image_.path();
    backup += ".bak";
    partial += ".bak.tmp";
    if (mountedDrive_(backup) >= 0) {
        error = "The backup of this image is mounted. Unload it before making changes.";
        return false;
    }

    std::error_code ec, ignored;
    fs::copy_file(image_.path(), partial, fs::copy_options::overwrite_existing, ec);
    if (!ec)
        fs::rename(partial, backup, ec);
    if (ec) {
        fs::remove(partial, ignored);
        error = "Cannot make a backup copy of the image, so it was not changed.\n" + ec.message();
        return false;
    }
    backedUp_.push_back(image_.path());
    return true;
}

void DiskManager::copyToDisk()
{
    std::vector<fs::path> paths;
    for (size_t i = 0; i < hostEntries_.size(); ++i)
        if (hostList_->selected(static_cast<int>(i) + 1))
            paths.push_back(hostEntries_[i].path);
    upload(paths);
}

void DiskManager::upload(const std::vector<fs::path>& paths)
{
    if (!canChange()) {
        updateState(image_.isOpen() ? "Not copied" : "");
        return;
    }

    // Collect the files. A selected USER folder stands for the files in it.
    std::vector<Upload> uploads;
    std::vector<std::string> problems;
    for (const auto& path : paths) {
        std::error_code ec;
        std::string name = path.filename().u8string();
        if (!fs::is_directory(path, ec)) {
            uploads.push_back({path, uploadUser(path), cpmNameFromHost(name)});
            continue;
        }
        int user = userFolder(name);
        if (user < 0) {
            problems.push_back(name + ": only USER folders can be copied");
            continue;
        }
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code entryError;
            if (!isHidden(it->path()) && it->is_regular_file(entryError))
                uploads.push_back({it->path(), user,
                                   cpmNameFromHost(it->path().filename().u8string())});
        }
        if (ec)
            problems.push_back(name + ": " + ec.message());
    }

    std::string error;
    if (!image_.reload(error)) {
        fl_alert("%s", error.c_str());
        return;
    }

    std::map<std::pair<int, std::string>, int> uses;
    for (const auto& u : uploads)
        ++uses[{u.user, u.name}];
    std::vector<std::string> renamed, replaced;
    std::vector<Upload> accepted;
    for (const auto& u : uploads) {
        std::string hostName = u.path.filename().u8string();
        if (uses[{u.user, u.name}] > 1) {
            problems.push_back(hostName + ": another file would also be named " + u.name);
            continue;
        }
        if (upperCase(hostName) != u.name)
            renamed.push_back(hostName + "  as  " + u.name);
        if (const CpmFile* old = image_.find(u.user, u.name))
            replaced.push_back("User " + std::to_string(u.user) + ": " + u.name
                               + (old->readOnly ? " (read-only)" : ""));
        accepted.push_back(u);
    }

    std::string question;
    if (!renamed.empty())
        question += "These names do not fit CP/M and will be changed:" + listed(renamed) + "\n\n";
    if (!replaced.empty())
        question += "These files on the DSK will be replaced:" + listed(replaced) + "\n\n";
    if (!question.empty()
        && fl_choice("%sCopy %s to the DSK?", "Cancel", "Copy", nullptr, question.c_str(),
                     count(accepted.size()).c_str()) != 1)
        return;

    size_t copied = 0;
    if (!accepted.empty() && beginChange()) {
        std::set<int> users;
        std::set<std::pair<int, std::string>> created;
        for (const auto& u : accepted) {
            std::vector<uint8_t> data;
            if (readFile(u.path, data, error) && image_.write(u.user, u.name, data, error)) {
                ++copied;
                users.insert(u.user);
                created.insert({u.user, u.name});
            } else {
                problems.push_back(u.name + ": " + error);
            }
        }
        // Even a failed write may have changed something.
        if (!contains(changed_, image_.path()))
            changed_.push_back(image_.path());
        refreshDisk();
        showInDiskList(created);
        std::string where = users.size() == 1 ? "user " + std::to_string(*users.begin()) : "the DSK";
        updateState("Copied " + count(copied) + " to " + where);
    }
    if (!problems.empty())
        fl_alert("Some files were not copied:%s", listed(problems).c_str());
}

void DiskManager::copyToHost()
{
    if (!image_.isOpen())
        return;
    std::string error;
    std::vector<CpmFile> files = selectedFiles();

    // The Altair may have changed a mounted image since it was listed.
    if (!image_.reload(error)) {
        fl_alert("%s", error.c_str());
        return;
    }

    struct Download {
        CpmFile file;
        fs::path path;
    };
    std::vector<Download> downloads;
    std::vector<std::string> problems, replaced;
    std::set<std::string> names;
    std::error_code ec;
    for (const auto& f : files) {
        std::string name = hostNameFromCpm(f.name);
        fs::path folder = folder_;
        if (userFolders_->value())
            folder /= "USER" + std::to_string(f.user);
        fs::path path = folder / fs::u8path(name);

        // Names that differ only in case are the same file on most computers.
        if (!names.insert(upperCase(path.u8string())).second) {
            problems.push_back("User " + std::to_string(f.user) + ": " + f.name
                               + ": another file has the same name");
            continue;
        }
        if (fs::exists(path, ec))
            replaced.push_back(path.lexically_relative(folder_).u8string());
        downloads.push_back({f, path});
    }
    if (!replaced.empty()
        && fl_choice("These files on this computer will be replaced:%s\n\nCopy %s from the DSK?",
                     "Cancel", "Copy", nullptr, listed(replaced).c_str(),
                     count(downloads.size()).c_str()) != 1)
        return;

    size_t copied = 0;
    std::vector<std::string> created;       // files, or the USER folders they are in
    for (const auto& d : downloads) {
        std::vector<uint8_t> data;
        if (!image_.read(d.file.user, d.file.name, data, error)) {
            problems.push_back(d.file.name + ": " + error);
            continue;
        }
        if (trim_->value())
            trimTextPadding(data);
        fs::create_directories(d.path.parent_path(), ec);
        if (sameFile(d.path, image_.path()) || mountedDrive_(d.path) >= 0)
            problems.push_back(d.file.name + ": would replace a disk image that is in use");
        else if (!writeFile(d.path, data))
            problems.push_back(d.file.name + ": cannot write to the folder");
        else {
            ++copied;
            created.push_back(d.path.lexically_relative(folder_).begin()->u8string());
        }
    }
    refreshHost();
    showInHostList(created);
    refreshDisk();
    updateState("Copied " + count(copied) + " to this computer");
    if (!problems.empty())
        fl_alert("Some files were not copied:%s", listed(problems).c_str());
}

void DiskManager::deleteFromDisk()
{
    std::vector<CpmFile> files = selectedFiles();
    if (files.empty() || !canChange())
        return;
    std::vector<std::string> names;
    for (const auto& f : files)
        names.push_back("User " + std::to_string(f.user) + ": " + f.name
                        + (f.readOnly ? " (read-only)" : ""));
    if (fl_choice("Delete %s from the DSK?%s", "Cancel", "Delete", nullptr,
                  count(files.size()).c_str(), listed(names).c_str()) != 1
        || !beginChange())
        return;

    size_t deleted = 0;
    std::vector<std::string> problems;
    for (const auto& f : files) {
        std::string error;
        if (image_.remove(f.user, f.name, error))
            ++deleted;
        else
            problems.push_back(f.name + ": " + error);
    }
    if (!contains(changed_, image_.path()))
        changed_.push_back(image_.path());
    refreshDisk();
    updateState("Deleted " + count(deleted));
    if (!problems.empty())
        fl_alert("Some files were not deleted:%s", listed(problems).c_str());
}
