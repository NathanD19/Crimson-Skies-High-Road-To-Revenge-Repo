#include "dlc.h"

#include "file_tools.h"
#include "xbe_merge.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "kernel/crypto.h"
#include "miniz.h"

extern const char* const kTitleUpdateList[];  // config/title_update.txt in pieces, written by CMake; null ends it

namespace fs = std::filesystem;

namespace dlc {

bool g_on = false;
fs::path g_update_copy;

namespace {

using file_tools::ReadFile;
using file_tools::U32;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t kTitle = 0x4D530021;
constexpr char kMeta[] = "contentmeta.xbx";
constexpr char kUpdateData[] = "autoupdate.zip";
constexpr char kUpdateProgram[] = "default.xbe";
constexpr char kCopyDone[] = "done.txt";  // in g_update_copy
constexpr size_t kMaxFile = 64u << 20;   // the biggest pack file is 25 MB
constexpr size_t kMaxFiles = 50000;      // in the folder or zip the player picks
constexpr int kMaxDepth = 8;

enum class Kind { Plane, Map, Modes };
struct Pack {
    uint64_t id;
    Kind kind;
    const char* name;
};
// 4D530021:01000102 and 01000103 are the Japanese editions of the Fury and Caverns, with the same files
constexpr Pack kPacks[] = {
    {0x4D53002101000001, Kind::Plane, "Firebrand"}, {0x4D53002101000002, Kind::Plane, "Fury"},
    {0x4D53002101000003, Kind::Map, "Caverns"},     {0x4D53002101000004, Kind::Modes, "Chicken Pox and Gun Heist"},
    {0x4D53002101000005, Kind::Plane, "Vampire"},   {0x4D53002101000006, Kind::Plane, "Hellhound"},
    {0x4D53002101000007, Kind::Map, "Lost Plateau"}, {0x4D53002101000008, Kind::Map, "Badlands"}};

std::string Hex(uint64_t v) {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
    return b;
}

std::string Utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

fs::path Store() { return app::ExeDir() / "dlc" / "installed"; }
fs::path HardDisk() { return HddFolder() / "E" / "TDATA" / "4d530021"; }

// beside its final name first, so a stopped run leaves no half file under it
bool WriteFile(const fs::path& path, const Bytes& data) {
    fs::path temp = path;
    temp += ".tmp";
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        if (!f.flush()) return false;
    }
    return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// ---- contentmeta.xbx: a signature, "XCSF", the size of the signed part at 0x18, the title at 0x24, the pack's id at 0x28,
// then two parts (offset, size, SHA-1) at 0x34 and 0x50: the names shown, and the list of files with their SHA-1s
//
// the list: the number of files, 0, the offset of the names (all u32), a SHA-1 for each file, then for each name: 4 bytes,
// u16 1, u16 length, u32 size, u32 0, u32 size, u16 which SHA-1, the name, filled up to 4 bytes

constexpr size_t kSignature = 20, kSigned = 0x88, kFileList = 0x50;
using Sha1 = std::array<uint8_t, 20>;

struct Meta {
    Bytes b;
    uint64_t id = 0;  // 0 in the title update
    std::map<std::string, Sha1> files;  // by name, in lower case

    bool Parse() {
        if (b.size() < kSigned || b.size() > (1u << 20) || std::memcmp(b.data() + kSignature, "XCSF", 4)) return false;
        if (U32(b, 0x24) != kTitle) return false;
        id = uint64_t(U32(b, 0x2C)) << 32 | U32(b, 0x28);
        uint32_t at = U32(b, kFileList), size = U32(b, kFileList + 4);
        if (size < 4 || at > b.size() || size > b.size() - at) return false;
        uint8_t digest[20];
        Digest(b.data() + at, size, digest);
        if (std::memcmp(digest, b.data() + kFileList + 8, sizeof digest)) return false;
        const Bytes list(b.begin() + at, b.begin() + at + size);
        const uint32_t count = U32(list, 0);
        size_t entry = U32(list, 8);
        if (!count || count >= 64 || entry != 12 + sizeof(Sha1) * count) return false;
        files.clear();
        for (uint32_t i = 0; i < count; i++) {
            const size_t length = U32(list, entry + 4) >> 16, which = U32(list, entry + 20) & 0xFFFF;
            if (entry + 22 + length > list.size() || which >= count) return false;
            const auto name = list.begin() + std::ptrdiff_t(entry + 22);
            Sha1& sha1 = files[Lower(std::string(name, name + std::ptrdiff_t(length)))];
            std::copy_n(list.begin() + std::ptrdiff_t(12 + sizeof(Sha1) * which), sizeof(Sha1), sha1.begin());
            entry = (entry + 22 + length + 3) & ~size_t(3);
        }
        return files.size() == count;
    }
    static void Digest(const uint8_t* p, size_t n, uint8_t out[20]) {
        alignas(8) uint8_t ctx[128];
        crypto::ShaInit(ctx);
        crypto::ShaUpdate(ctx, p, n);
        crypto::ShaFinal(ctx, out);
    }
    // is this the file that the list has under this name
    bool Lists(const std::string& name, const Bytes& file) const {
        Sha1 digest;
        Digest(file.data(), file.size(), digest.data());
        auto it = files.find(name);
        return it != files.end() && it->second == digest;
    }
    // what a console does when it saves a download: HMAC-SHA1 with a key made from its hard disk key and the title.
    // The port's hard disk key (kernel export XboxHDKey) is all zeros
    void Sign() {
        const uint8_t disk_key[16] = {};
        uint8_t title[4], key[20], sig[20];
        std::memcpy(title, &kTitle, 4);
        crypto::Hmac(disk_key, sizeof disk_key, title, sizeof title, nullptr, 0, key);
        size_t end = std::clamp<size_t>(U32(b, 0x18), kSignature + 4, kSigned);
        crypto::Hmac(key, sizeof key, b.data() + kSignature, end - kSignature, nullptr, 0, sig);
        std::memcpy(b.data(), sig, sizeof sig);
    }
};

// signed as Sign does it
bool Signed(const fs::path& path) {
    Meta m;
    if (!ReadFile(path, m.b) || !m.Parse()) return false;
    Bytes before = m.b;
    m.Sign();
    return m.b == before;
}

// ---- where the player's copy comes from: a folder or a zip, both seen as folders of files

struct Entry {
    std::string name;  // lower case, no folder
    std::function<bool(Bytes&)> read;
};
using Folders = std::map<std::string, std::vector<Entry>>;

bool ListFolder(const fs::path& root, Folders& out) {
    std::error_code ec;
    size_t n = 0;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (++n > kMaxFiles) return false;
        if (it.depth() >= kMaxDepth) it.disable_recursion_pending();
        std::error_code one;
        if (!it->is_regular_file(one) || it->file_size(one) > kMaxFile) continue;
        fs::path p = it->path();
        out[Utf8(p.parent_path())].push_back({Lower(Utf8(p.filename())), [p](Bytes& b) { return ReadFile(p, b); }});
    }
    return !ec;
}

struct Zip {
    mz_zip_archive z{};
    FILE* f = nullptr;
    bool open = false;
    bool Open(const fs::path& path) {
        if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
        return open = mz_zip_reader_init_cfile(&z, f, 0, 0);
    }
    ~Zip() {
        if (open) mz_zip_reader_end(&z);
        if (f) std::fclose(f);
    }
};

bool ListZip(Zip& zip, Folders& out) {
    mz_uint n = mz_zip_reader_get_num_files(&zip.z);
    if (n > kMaxFiles) return false;
    for (mz_uint i = 0; i < n; i++) {
        mz_zip_archive_file_stat s;
        if (!mz_zip_reader_file_stat(&zip.z, i, &s) || s.m_is_directory || !s.m_is_supported || s.m_uncomp_size > kMaxFile) continue;
        std::string name = s.m_filename;
        std::replace(name.begin(), name.end(), '\\', '/');
        size_t slash = name.rfind('/');
        size_t size = size_t(s.m_uncomp_size);
        out[slash == name.npos ? "" : name.substr(0, slash)].push_back(
            {Lower(slash == name.npos ? name : name.substr(slash + 1)), [&zip, i, size](Bytes& b) {
                 b.resize(size);
                 return mz_zip_reader_extract_to_mem(&zip.z, i, b.data(), b.size(), 0) != 0;
             }});
    }
    return true;
}

// the files a contentmeta.xbx lists, from its own folder
struct Download {
    Meta meta;
    std::map<std::string, Bytes> files;
};

// a name that is only a name: it comes from a zip or a folder and becomes a file of ours
bool PlainName(const std::string& s) {
    return !s.empty() && s.size() < 64 && s[0] != '.' &&
           std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'; });
}

enum class Found { Nothing, Damaged, Whole };
Found ReadDownload(const std::vector<Entry>& folder, Download& d) {
    auto meta = std::find_if(folder.begin(), folder.end(), [](const Entry& e) { return e.name == kMeta; });
    if (meta == folder.end() || !meta->read(d.meta.b) || !d.meta.Parse()) return Found::Nothing;
    for (const Entry& e : folder) {
        Bytes b;
        if (!d.meta.files.count(e.name) || !PlainName(e.name) || !e.read(b) || !d.meta.Lists(e.name, b)) continue;
        d.files[e.name] = std::move(b);
    }
    return d.files.size() == d.meta.files.size() ? Found::Whole : Found::Damaged;
}

std::string UpdateList() {
    std::string s;
    for (const char* const* p = kTitleUpdateList; *p; p++) s += *p;
    return s;
}

bool SaveDownload(const fs::path& dir, Download& d) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return false;
    fs::remove(dir / kMeta, ec);  // last again: a folder without it is not used
    for (auto& [name, data] : d.files)
        if (!WriteFile(dir / name, data)) return false;
    d.meta.Sign();
    return WriteFile(dir / kMeta, d.meta.b);
}

bool HasPack(const Pack& p) {
    std::error_code ec;
    return fs::is_regular_file(Store() / "c" / Hex(p.id) / kMeta, ec);
}
bool HasUpdate() {
    std::error_code ec;
    return fs::is_regular_file(Store() / "u" / kMeta, ec) && fs::is_regular_file(Store() / "u" / kUpdateProgram, ec);
}

// a .zip the player put in the dlc folder, else the folder itself
fs::path InDlcFolder() {
    fs::path dir = app::ExeDir() / "dlc";
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (Lower(Utf8(e.path().extension())) == ".zip") return e.path();
    return dir;
}

// a contentmeta.xbx stands for all the downloads beside its own: <folder>\$c\<pack>\contentmeta.xbx, <folder>\$u\...,
// <folder>\<pack>\..., or any folder beside a $c; anywhere else only for its own folder
fs::path DownloadsAround(const fs::path& meta) {
    const fs::path folder = meta.parent_path();
    auto called = [](const fs::path& p, std::string_view a, std::string_view b) {
        const std::string name = Lower(Utf8(p.filename()));
        return name == a || name == b;
    };
    const std::string pack = Lower(Utf8(folder.filename()));
    const bool id = pack.size() == 16 && pack.find_first_not_of("0123456789abcdef") == pack.npos;
    std::error_code ec;
    if (!id) {
        const fs::path around = folder.parent_path();
        const bool beside = fs::is_directory(around / "$c", ec) || fs::is_directory(around / "c", ec);
        return beside || called(folder, "$u", "u") ? around : folder;
    }
    return called(folder.parent_path(), "$c", "c") ? folder.parent_path().parent_path() : folder.parent_path();
}

// ---- the emulated hard disk

bool SameFile(const fs::path& a, const fs::path& b) {
    Bytes x, y;
    return ReadFile(a, x) && ReadFile(b, y) && x == y;
}

// is the file there still the stored one: a second name of it, or a copy with its size and time
bool Placed(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (fs::equivalent(from, to, ec) && !ec) return true;
    const uintmax_t size = fs::file_size(to, ec);
    return !ec && size == fs::file_size(from, ec) && fs::last_write_time(to, ec) == fs::last_write_time(from, ec) && !ec;
}

// each file as a second name of the stored one where the drive can do that, else a copy; the program is not for the game
void Place(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    std::vector<fs::path> names;
    for (auto& e : fs::directory_iterator(from, ec)) {
        std::string name = Lower(Utf8(e.path().filename()));
        if (name == kMeta || name == kCopyDone || name.ends_with(".tmp") || name.ends_with(".xbe")) continue;
        names.push_back(e.path().filename());
    }
    if (SameFile(from / kMeta, to / kMeta) &&
        std::all_of(names.begin(), names.end(), [&](const fs::path& name) { return Placed(from / name, to / name); }))
        return;
    fs::create_directories(to, ec);
    fs::remove(to / kMeta, ec);
    names.push_back(kMeta);  // last: the game skips a pack without it
    for (const fs::path& name : names) {
        std::error_code failed;
        fs::remove(to / name, failed);
        fs::create_hard_link(from / name, to / name, failed);
        if (failed) fs::copy_file(from / name, to / name, fs::copy_options::overwrite_existing, failed);
        if (failed) {  // without its contentmeta.xbx, so the next start tries again
            LOGE("dlc: %s could not be written: %s", Utf8(to / name).c_str(), failed.message().c_str());
            return;
        }
    }
}

// a pack that Place put there: its contentmeta.xbx, the files that lists, and the folder when that leaves it empty
void TakeAway(const fs::path& to) {
    Meta meta;
    if (!ReadFile(to / kMeta, meta.b) || !meta.Parse()) return;
    std::error_code ec;
    for (auto& [name, sha1] : meta.files)
        if (PlainName(name)) fs::remove(to / name, ec);
    fs::remove(to / kMeta, ec);
    fs::remove(to, ec);
}

std::string FileSha1(const fs::path& path) {
    Bytes b;
    return ReadFile(path, b) ? app::Sha1(b) : std::string();
}

// ---- the title update's data on the hard disk: as imported, or g_update_copy. The copy may be built again while an older
// one is on the hard disk, and the player may delete the dlc folder, so the contentmeta.xbx put there is noted by its SHA-1

fs::path UpdateNote() { return HddFolder() / "dlc-update.txt"; }

// done.txt, three lines: the imported contentmeta.xbx the copy was made from, and the copy's two files
bool CopyFits(const fs::path& copy) {
    if (copy.empty()) return false;
    Bytes done;
    if (!ReadFile(copy / kCopyDone, done)) {
        LOGR("dlc: no finished copy of the title update's data in %s, the imported one is used", Utf8(copy).c_str());
        return false;
    }
    std::string want = "update " + FileSha1(Store() / "u" / kMeta) + "\n" + kMeta + " " + FileSha1(copy / kMeta) + "\n" +
                       kUpdateData + " " + FileSha1(copy / kUpdateData) + "\n";
    if (std::string(done.begin(), done.end()) == want && Signed(copy / kMeta)) return true;
    LOGR("dlc: the copy of the title update's data in %s does not match, the imported one is used", Utf8(copy).c_str());
    return false;
}

// ours to remove or replace: as imported, or what the note says was put there
bool UpdateIsOurs() {
    std::string there = FileSha1(HardDisk() / "$u" / kMeta);
    if (there.empty()) return false;
    Bytes note;
    if (ReadFile(UpdateNote(), note) && std::string(note.begin(), note.end()) == there) return true;
    return there == FileSha1(Store() / "u" / kMeta);
}

void TakeUpdateAway() {
    std::error_code ec;
    fs::path to = HardDisk() / "$u";
    if (UpdateIsOurs()) {
        fs::remove(to / kMeta, ec);
        fs::remove(to / kUpdateData, ec);
        fs::remove(to, ec);  // when empty
    }
    fs::remove(UpdateNote(), ec);
}

void PlaceUpdate() {
    const fs::path from = CopyFits(g_update_copy) ? g_update_copy : Store() / "u", to = HardDisk() / "$u";
    std::string sha1 = FileSha1(from / kMeta);
    if (sha1 != FileSha1(to / kMeta) && UpdateIsOurs()) TakeUpdateAway();
    // before the files: a run stopped in between leaves nothing that is not known as ours
    std::error_code ec;
    fs::create_directories(HddFolder(), ec);
    WriteFile(UpdateNote(), Bytes(sha1.begin(), sha1.end()));
    Place(from, to);
    LOGR("dlc: the title update's data is %s", from == g_update_copy ? "the changed copy" : "as imported");
}

// The packs that Place put on the hard disk, a line for each: the id and its contentmeta.xbx's SHA-1. They can be taken away
// with it after the dlc folder was deleted, and one that the player put there by hand is left alone
fs::path PacksNote() { return HddFolder() / "dlc-packs.txt"; }

void PlacePacks(bool on) {
    Bytes old;
    ReadFile(PacksNote(), old);
    const std::string before(old.begin(), old.end());
    std::string note;
    if (on)
        for (const Pack& p : kPacks)
            if (HasPack(p)) note += Hex(p.id) + " " + FileSha1(Store() / "c" / Hex(p.id) / kMeta) + "\n";
    // before the files, as with the update. The lines of the packs that go now stay until they are gone
    std::error_code ec;
    if (on && note != before) {
        const std::string both = note + before;
        fs::create_directories(HddFolder(), ec);
        WriteFile(PacksNote(), Bytes(both.begin(), both.end()));
    }
    for (const Pack& p : kPacks) {
        const fs::path from = Store() / "c" / Hex(p.id), to = HardDisk() / "$C" / Hex(p.id);
        if (on && HasPack(p)) {
            Place(from, to);
            continue;
        }
        const std::string there = FileSha1(to / kMeta);
        if (there.empty()) continue;
        if (before.find(Hex(p.id) + " " + there + "\n") != before.npos || there == FileSha1(from / kMeta)) TakeAway(to);
    }
    if (note.empty()) fs::remove(PacksNote(), ec);
    else if (note != before) WriteFile(PacksNote(), Bytes(note.begin(), note.end()));
}

// a whole argument, not a piece of a path; its value after '='
std::optional<fs::path> Argument(const wchar_t* flag) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::optional<fs::path> found;
    for (int i = 1; argv && i < argc; i++) {
        std::wstring a = argv[i], f = flag;
        if (a == f) found = i + 1 < argc && std::wstring_view(argv[i + 1]).substr(0, 2) != L"--" ? fs::path(argv[i + 1]) : fs::path();
        else if (a.rfind(f + L"=", 0) == 0) found = fs::path(a.substr(f.size() + 1));
    }
    if (argv) LocalFree(argv);
    return found;
}

std::mutex g_mu;  // g_result
std::optional<Result> g_result;
std::atomic<bool> g_running{false};
std::thread g_thread;

std::string Count(int n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

}  // namespace

// as the runtime names it (sdk runtime/app/main.cpp)
fs::path HddFolder() {
    int n = app::Instance();
    return app::ExeDir() / (n > 1 ? L"hdd" + std::to_wstring(n) : std::wstring(L"hdd"));
}

std::string Installed::Text() const {
    std::string s;
    auto add = [&](const std::string& t) { s += (s.empty() ? "" : ", ") + t; };
    if (planes) add(Count(planes, "plane"));
    if (maps) add(Count(maps, "map"));
    if (modes) add("2 modes");
    if (!update && s.size()) add("no title update");
    return s;
}

Installed Check() {
    Installed r;
    for (const Pack& p : kPacks) {
        if (!HasPack(p)) continue;
        if (p.kind == Kind::Plane) r.planes++;
        else if (p.kind == Kind::Map) r.maps++;
        else r.modes = true;
    }
    r.update = HasUpdate();
    return r;
}

Result Import(const fs::path& given) {
    std::error_code ec;
    fs::path source = given;
    if (fs::is_regular_file(source, ec) && Lower(Utf8(source.filename())) == kMeta) source = DownloadsAround(source);
    Folders folders;
    Zip zip;
    bool listed = fs::is_directory(source, ec) ? ListFolder(source, folders) : zip.Open(source) && ListZip(zip, folders);
    if (!listed) return {false, "That is not a folder or .zip this can read (or it holds too many files)."};

    const std::string update_sha1 = xbe_merge::UpdateSha1(UpdateList());
    int saved = 0;
    bool update = false, other_update = false;
    std::string damaged;
    for (auto& [dir, files] : folders) {
        Download d;
        Found found = ReadDownload(files, d);
        if (found == Found::Nothing) continue;
        const Pack* pack = nullptr;
        for (const Pack& p : kPacks)
            if (p.id == d.meta.id) pack = &p;
        const bool is_update = !pack && d.meta.files.count(kUpdateProgram) && d.meta.files.count(kUpdateData);
        if (!pack && !is_update) continue;
        LOGR("dlc: %s in %s: %s", pack ? pack->name : "title update", dir.c_str(), found == Found::Whole ? "whole" : "damaged");
        if (found == Found::Damaged) {
            damaged += (damaged.empty() ? "" : ", ") + std::string(pack ? pack->name : "the title update");
            continue;
        }
        if (is_update && app::Sha1(d.files[kUpdateProgram]) != update_sha1) {
            other_update = true;  // the PAL one: the same data with a program made for the European disc
            continue;
        }
        if (is_update) d.files.erase("downloader.xbe");  // the console's update screen
        if (!SaveDownload(pack ? Store() / "c" / Hex(pack->id) : Store() / "u", d))
            return {false, "The DLC could not be saved in the dlc folder: check the free space and that the folder can be written to."};
        saved += pack != nullptr;
        update |= is_update;
    }
    LOGR("dlc: %d packs and %s title update from %s", saved, update ? "the" : "no", Utf8(source).c_str());
    if (!saved && !update) {
        if (!damaged.empty()) return {false, "The files are damaged or incomplete: " + damaged + "."};
        return {false, other_update ? "Only the European title update was found. The USA (NTSC) one is needed."
                                    : "No Crimson Skies DLC was found there."};
    }
    Installed now = Check();
    std::string text = "Imported: " + now.Text() + ".";
    if (!damaged.empty()) text += " Damaged and left out: " + damaged + ".";
    if (!now.update) text += " Without the USA title update only the maps can be played.";
    return {true, text};
}

Result ImportGiven() {
    fs::path source = Argument(L"--import-dlc").value_or(fs::path());
    if (source.empty()) source = Argument(L"--dlc-files").value_or(fs::path());
    if (source.empty()) source = InDlcFolder();
    if (std::error_code ec; !fs::exists(source, ec))
        return {false, "No downloaded content was found. Choose its .zip, or put it in the folder dlc beside the game."};
    return Import(source);
}

Plane ReadPlane(const char* plane, Bytes& zip) {
    for (const Pack& p : kPacks) {
        if (p.kind != Kind::Plane || std::strcmp(p.name, plane) || !HasPack(p)) continue;
        Meta meta;
        fs::path dir = Store() / "c" / Hex(p.id);
        const std::string name = "content_pf_" + Lower(plane) + ".zip";
        bool whole = ReadFile(dir / kMeta, meta.b) && meta.Parse() && ReadFile(dir / name, zip) && meta.Lists(name, zip);
        if (!whole) zip.clear();
        return whole ? Plane::Whole : Plane::Damaged;
    }
    return Plane::Missing;
}

bool ReadUpdate(Bytes& zip, Bytes& meta) {
    Meta m;
    if (!HasUpdate() || !ReadFile(Store() / "u" / kMeta, m.b) || !m.Parse() || !ReadFile(Store() / "u" / kUpdateData, zip) ||
        !m.Lists(kUpdateData, zip))
        return false;
    meta = m.b;
    return true;
}

bool Relist(Bytes& meta, const Bytes& old_file, const Bytes& new_file) {
    Meta m;
    m.b = meta;
    if (!m.Parse()) return false;
    uint8_t was[20], now[20];
    Meta::Digest(old_file.data(), old_file.size(), was);
    Meta::Digest(new_file.data(), new_file.size(), now);
    uint32_t at = U32(m.b, kFileList), size = U32(m.b, kFileList + 4);
    auto from = m.b.begin() + at, to = from + size;
    auto digest = std::search(from, to, std::begin(was), std::end(was));
    if (digest == to) return false;
    std::copy(std::begin(now), std::end(now), digest);
    const uint32_t was_size = uint32_t(old_file.size()), now_size = uint32_t(new_file.size());
    for (uint32_t i = at; i + 4 <= at + size; i++)  // the size, listed twice
        if (U32(m.b, i) == was_size) std::memcpy(&m.b[i], &now_size, 4), i += 3;
    Meta::Digest(m.b.data() + at, size, &m.b[kFileList + 8]);
    m.Sign();
    meta = m.b;
    return true;
}

bool On() {
    static const bool on = Argument(L"--no-dlc") ? false : Argument(L"--dlc") ? true : g_on;
    return on;
}

bool HasArgument(const wchar_t* flag) { return Argument(flag).has_value(); }

bool Wanted() { return HasArgument(L"--import-dlc"); }

int Run() {
    std::freopen("NUL", "w", stderr);  // the log also writes to stderr: the output is only our own lines
    std::printf("progress 0.000 Importing the DLC\n");
    std::fflush(stdout);
    Result r;
    try {
        r = ImportGiven();
    } catch (const std::exception& e) {
        r.message = std::string("The import stopped unexpectedly: ") + e.what();
    }
    if (r.ok) {
        g_on = true;
        app::Save();
    }
    std::printf("progress 1.000 %s%s\n", r.ok ? "" : "Failed: ", r.message.c_str());
    return r.ok ? 0 : 1;
}

void Prepare() {
    try {
        const bool on = On();
        // without the update's program its data must go too, also when the dlc folder was deleted by hand
        on && HasUpdate() ? PlaceUpdate() : TakeUpdateAway();
        PlacePacks(on);
        if (std::error_code ec; fs::is_directory(Store(), ec)) LOGR("dlc: %s (%s)", on ? "on" : "off", Check().Text().c_str());
    } catch (const std::exception& e) {
        LOGE("dlc: %s", e.what());
    }
}

void Program(Bytes& xbe) {
    if (!On() || !HasUpdate()) return;
    Bytes update, merged;
    if (!ReadFile(Store() / "u" / kUpdateProgram, update)) {
        LOGE("dlc: the title update's program could not be read");
        TakeUpdateAway();
        return;
    }
    std::string sha1;  // of the last one asked for, the result
    std::string error = xbe_merge::Apply(UpdateList(), xbe, update, [&](const Bytes& b) { return sha1 = app::Sha1(b); }, merged);
    if (error.empty()) {
        xbe = std::move(merged);
        LOGR("dlc: the title update is merged into the game's program, sha1 %s", sha1.c_str());
        return;
    }
    LOGE("dlc: %s", error.c_str());
    // the update's data asks for its program
    TakeUpdateAway();
}

bool Start(const fs::path& source) {
    if (g_running.exchange(true)) return false;
    if (g_thread.joinable()) g_thread.join();
    try {
        g_thread = std::thread([source] {
            Result r;
            try {
                r = Import(source);
            } catch (const std::exception& e) {
                r.message = std::string("The import stopped unexpectedly: ") + e.what();
            }
            {
                std::lock_guard<std::mutex> lock(g_mu);
                g_result = r;
            }
            g_running = false;
        });
    } catch (const std::exception&) {
        g_running = false;
        return false;
    }
    return true;
}

bool Running() { return g_running; }

bool TakeDone(Result& result) {
    if (g_running) return false;
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_result) return false;
    result = *g_result;
    g_result.reset();
    return true;
}

void Shutdown() {
    if (g_thread.joinable()) g_thread.join();
}

}  // namespace dlc
