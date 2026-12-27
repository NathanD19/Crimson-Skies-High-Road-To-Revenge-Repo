#include "campaign_planes.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

#include "app/app.h"
#include "campaign_build.h"
#include "campaign_hooks.h"
#include "campaign_scenes.h"
#include "campaign_paint.h"
#include "core/log.h"
#include "dlc.h"
#include "gpu/texturedumper.h"
#include "kernel/disc.h"
#include "kernel/kernel.h"

namespace fs = std::filesystem;

namespace campaign_planes {

bool g_on = false;

namespace {

using campaign::Bytes;

constexpr char kRecipe[] = "campaign planes 1";  // another value makes the files again

struct GameFile {
    const char* name;
    const char* sha1;  // the same in every edition of the game this was made for
    uintmax_t size;
    Bytes campaign::Inputs::*in;
};
constexpr GameFile kInputs[] = {{"ConfigNames.bin", "742e052ec426c9cbf2767f49207d4d349f61e629", 150892, &campaign::Inputs::names},
                                {"PandoraBridge.bin", "7d76ba7a1fe435d312ac1c5e03fb1c2e3110f969", 19529163, &campaign::Inputs::bridge},
                                {"airplanes.zip", "56b6c37f4a9800d0aef312ad438e51b24329aa10", 70614336, &campaign::Inputs::airplanes},
                                {"data.zip", "23a066ee200d91c9697ddb80214d75c7dac381ad", 15113257, &campaign::Inputs::data}};
struct MadeFile {
    const char* name;
    Bytes campaign::Outputs::*out;
};
constexpr MadeFile kOutputs[] = {{"PandoraBridge.bin", &campaign::Outputs::bridge},
                                 {"airplanes.zip", &campaign::Outputs::airplanes},
                                 {"data.zip", &campaign::Outputs::data}};

fs::path Folder() { return app::ExeDir() / "mods" / "campaign-planes"; }
// as the runtime names it (sdk runtime/app/main.cpp)
fs::path HardDisk() {
    int n = app::Instance();
    return app::ExeDir() / (n > 1 ? L"hdd" + std::to_wstring(n) : std::wstring(L"hdd"));
}

bool ReadFile(const fs::path& path, Bytes& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff size = f.tellg();
    if (size < 0) return false;
    out.resize(size_t(size));
    f.seekg(0);
    return size == 0 || !f.read(reinterpret_cast<char*>(out.data()), size).fail();
}

bool WriteFile(const fs::path& path, const void* data, size_t size) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), std::streamsize(size));
    return bool(f.flush());
}

std::string ReadText(const fs::path& path) {
    Bytes b;
    return ReadFile(path, b) ? std::string(b.begin(), b.end()) : std::string();
}

// ---- the packs

struct Packs {
    Bytes zip[campaign::kPlanes];
    uint32_t have = 0, damaged = 0;  // one bit for each plane
};
Packs ReadPacks() {
    Packs p;
    for (int i = 0; i < campaign::kPlanes; i++) {
        switch (dlc::ReadPlane(campaign::kPlaneNames[i], p.zip[i])) {
            case dlc::Plane::Whole: p.have |= 1u << i; break;
            case dlc::Plane::Damaged: p.damaged |= 1u << i; break;
            case dlc::Plane::Missing: break;
        }
    }
    return p;
}

constexpr uint32_t kAll = (1u << campaign::kPlanes) - 1;

std::string Names(uint32_t planes, const char* none) {
    std::string s;
    for (int i = 0; i < campaign::kPlanes; i++)
        if (planes >> i & 1) s += (s.empty() ? "" : ", ") + std::string(campaign::kPlaneNames[i]);
    return s.empty() ? none : s;
}

std::string LacksText(const Packs& p) {
    std::string s;
    if (uint32_t missing = kAll & ~p.have & ~p.damaged) s = "Not imported: " + Names(missing, "") + ".";
    if (p.damaged) s += (s.empty() ? "" : " ") + std::string("Damaged, import the DLC again: ") + Names(p.damaged, "") + ".";
    return s;
}

// ---- the made files: done.txt is the recipe and the packs, then a line for each file with its size

std::string Recipe(const Packs& packs) {
    std::string s = kRecipe;
    for (int i = 0; i < campaign::kPlanes; i++)
        if (packs.have >> i & 1) s += "\n" + std::string(campaign::kPlaneNames[i]) + " " + app::Sha1(packs.zip[i]);
    return s + "\n";
}

// where the game was found at this start, after the launcher, and the settings' path then: each look reads and hashes the
// game's program. Not kept where none was found, as the player may be asked for one yet
std::optional<std::pair<std::string, fs::path>> g_game;

fs::path GamePath() {
    if (g_game && g_game->first == app::Get().game_path) return g_game->second;
    // as the port itself looks for the game (GameSources and FindGame in the SDK's game_files.cpp): the settings' path, the
    // assets folder where that is gone; in a folder the extracted game, then the first disc image that the port runs
    fs::path path = fs::path(reinterpret_cast<const char8_t*>(app::Get().game_path.c_str()));
    std::error_code ec;
    if (path.empty() || !fs::exists(path, ec)) path = app::DefaultGamePath();
    if (!fs::is_directory(path, ec) || app::ProbeGame(path / "default.xbe") == app::GameProbe::Match) return path;
    std::vector<fs::path> images;
    for (auto& e : fs::directory_iterator(path, ec)) {
        // wide: a name outside the system's code page would throw as a narrow one
        if (_wcsicmp(e.path().extension().c_str(), L".iso") == 0 && e.is_regular_file(ec)) images.push_back(e.path());
    }
    std::sort(images.begin(), images.end());
    for (const fs::path& image : images)
        if (app::ProbeGame(image) == app::GameProbe::Match) return image;
    return images.empty() || fs::exists(path / "default.xbe", ec) ? path : images.front();
}

// an extracted game may have been changed by hand since the files were made, and they would hide that. The sizes tell
// without reading 100 MB at each start; with another one Make looks closer and says what is wrong
bool SameGame() {
    fs::path path = GamePath();
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) {
        if (path.extension() != L".xbe") return true;  // a disc image
        path = path.parent_path();
    }
    for (const GameFile& f : kInputs) {
        uintmax_t size = fs::file_size(path / f.name, ec);
        if (!ec && size != f.size) return false;
    }
    return true;
}

bool Ready(const std::string& recipe) {
    std::string done = recipe;
    for (const MadeFile& f : kOutputs) {
        std::error_code ec;
        uintmax_t size = fs::file_size(Folder() / f.name, ec);
        if (ec) return false;
        done += std::string(f.name) + " " + std::to_string(size) + "\n";
    }
    return SameGame() && ReadText(Folder() / "done.txt") == done;
}

// a folder's files, and done.txt saying they are whole; beside it first, so a run that stops leaves no half set. The files of
// an earlier one are never written to: the emulated hard disk may hold them under a second name
void PutInPlace(const fs::path& folder, const std::vector<std::pair<std::string, const Bytes*>>& files, const std::string& done,
                const std::function<void(const fs::path&)>& more = {}) {
    fs::path temp = folder;
    temp += "-" + std::to_string(GetCurrentProcessId()) + ".tmp";
    struct Clean {
        const fs::path& path;
        ~Clean() {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    } clean{temp};
    std::error_code ec;
    fs::remove_all(temp, ec);
    // what runs that were ended halfway left; an hour, as another copy of the game may be at it
    for (const auto& e : fs::directory_iterator(folder.parent_path(), ec)) {
        const std::wstring name = e.path().filename().wstring(), own = folder.filename().wstring() + L"-";
        std::error_code gone;
        if (name.starts_with(own) && name.find(L".tmp") != name.npos &&
            fs::file_time_type::clock::now() - fs::last_write_time(e.path(), gone) > std::chrono::hours(1) && !gone)
            fs::remove_all(e.path(), gone);
    }
    fs::create_directories(temp, ec);
    bool good = !ec;
    if (good && more) more(temp);
    for (const auto& [name, data] : files) good = good && WriteFile(temp / name, data->data(), data->size());
    if (!good || !WriteFile(temp / "done.txt", done.data(), done.size()))
        throw std::runtime_error("the files could not be written: check the free space (120 MB) beside the game");
    fs::path old = temp;
    old += ".old";
    if (fs::exists(folder, ec)) fs::rename(folder, old, ec);
    if (!ec) fs::rename(temp, folder, ec);
    if (ec) throw std::runtime_error("the files could not be put in place: is another copy of the game running?");
    fs::remove_all(old, ec);
}

// the game's file from the disc image that is open, or from the folder of the extracted game
bool ReadGame(const kernel::Disc* disc, const char* name, Bytes& out) {
    if (disc) return disc->Load(name, out);
    fs::path path = GamePath();
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) path = path.parent_path();
    return ReadFile(path / name, out);
}

// the disc image of the settings, null for an extracted game; why: it could not be opened
std::unique_ptr<kernel::Disc> OpenGame(std::string& why) {
    fs::path path = GamePath();
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || path.extension() == L".xbe") return nullptr;
    auto disc = std::make_unique<kernel::Disc>();
    if (!disc->Open(path, why)) disc.reset();
    return disc;
}

// ---- finer paint: pictures for the renderer's texture list, named by the texture each stands in for

constexpr char kPaint[] = "paint";
constexpr char kPaintRecipe[] = "paint 1, realesrgan-x4plus x4\n";

struct Com {  // WIC writes the pictures
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

std::vector<uint8_t> Bgra(campaign::Picture p) {
    for (size_t i = 0; i < p.px.size(); i += 4) std::swap(p.px[i], p.px[i + 2]);
    return std::move(p.px);
}

bool WritePaints(const campaign::Paints& paints, const fs::path& folder, const std::function<campaign::Picture(const campaign::Paint&)>& enlarge,
                 const campaign::Picture& cards) {
    namespace td = gpu::texturedumper;
    Com com;
    std::vector<campaign::Picture> done(paints.paints.size());
    for (size_t i = 0; i < done.size(); i++) {
        const campaign::Paint& p = paints.paints[i];
        done[i] = size_t(p.skin) == i ? campaign::FinishPaint(p, enlarge(p), paints.cards, cards) : campaign::WreckPaint(p, done[size_t(p.skin)]);
        gpu::TextureDesc desc;  // the game's 1 and 5 are the console's DXT1 and DXT5
        desc.format = p.texture.at(7) == 1 ? 0x0C : 0x0F;
        desc.width = uint32_t(p.texture[0] | p.texture[1] << 8);
        desc.height = uint32_t(p.texture[2] | p.texture[3] << 8);
        const uint64_t key = td::KeyOf(desc, campaign::Levels(p.texture).at(0).data());
        if (!td::WriteBgra(folder / (p.name + "_" + td::NameOf(key, desc)), Bgra(done[i]), uint32_t(done[i].w), uint32_t(done[i].h))) return false;
    }
    return true;
}

fs::path AiPaintMark() { return app::ExeDir() / "textures" / "ai" / "campaign-planes.txt"; }

// throws with the reason
void Make(Packs& packs, const std::string& recipe, const kernel::Disc* disc, const campaign::Progress& progress) {
    campaign::Inputs in;
    for (const GameFile& f : kInputs) {
        progress(0, "Reading the game");
        if (!ReadGame(disc, f.name, in.*f.in)) throw std::runtime_error(std::string("the game has no ") + f.name);
        if (app::Sha1(in.*f.in) != f.sha1)
            throw std::runtime_error(std::string(f.name) + " is not as on the USA disc or in the Australian Store version, the two this works with");
    }
    for (int i = 0; i < campaign::kPlanes; i++) in.packs[i] = std::move(packs.zip[i]);
    campaign::Outputs made = campaign::Build(in, progress);

    std::vector<std::pair<std::string, const Bytes*>> files;
    std::string done = recipe;
    for (const MadeFile& f : kOutputs) {
        files.emplace_back(f.name, &(made.*f.out));
        done += std::string(f.name) + " " + std::to_string((made.*f.out).size()) + "\n";
    }
    PutInPlace(Folder(), files, done, [&](const fs::path& folder) {
        progress(.9, "Making finer paint");
        const campaign::Paints paints = campaign::FindPaints(in.airplanes, made.airplanes);
        std::error_code ec;
        fs::create_directories(folder / kPaint, ec);
        if (!WritePaints(paints, folder / kPaint, [](const campaign::Paint& p) { return campaign::Enlarge(campaign::Decode(p.texture)); },
                         campaign::Enlarge(paints.cards)))
            LOGW("campaign planes: the finer paint could not be written, the planes wear the download's");
    });
}

// ---- the game keeps copies of the disc's files on its cache drive and may use them again. Whenever other files are in
// use than at the last start they go; with them goes the state of a mission left in the middle, which was made with them.
// No save is there

bool Switch(const std::string& now) {
    fs::path stamp = HardDisk() / "campaign-planes.txt";
    std::error_code ec;
    if (ReadText(stamp) == now) return true;
    bool gone = true;
    for (const char* name : {"data.zip", "Pandorabridge.bin", "cache_good.txt", "dvdcontent.bin", "checkpoint.dat"}) {
        fs::remove(HardDisk() / "Z" / name, ec);
        gone = gone && !ec;
    }
    if (!gone) {
        LOGE("campaign planes: the game's cache could not be cleared");
        return false;
    }
    if (now.empty()) {
        fs::remove(stamp, ec);
    } else {
        fs::create_directories(HardDisk(), ec);
        if (!WriteFile(stamp, now.data(), now.size())) return false;
    }
    LOGR("campaign planes: other files than at the last start, the game's cache is cleared");
    return true;
}

bool On() {
    const wchar_t* cmd = GetCommandLineW();
    return std::wcsstr(cmd, L"--no-campaign-planes") ? false : std::wcsstr(cmd, L"--campaign-planes") ? true : g_on;
}

// why the planes stay out, on screen and in the log; the game goes on without them
void Without(const std::string& why) {
    LOGE("campaign planes: off, %s", why.c_str());
    app::PostNote("The campaign planes mod is off: " + why);
}

}  // namespace

std::string Lacks() { return LacksText(ReadPacks()); }

bool PaintReady() {
    if (!On()) return true;
    const Packs packs = ReadPacks();
    return !packs.have || ReadText(AiPaintMark()) == kPaintRecipe + Recipe(packs);
}

bool MakePaint(const std::function<bool(const fs::path&, const fs::path&)>& upscale, std::string& why) {
    namespace td = gpu::texturedumper;
    try {
        Packs packs = ReadPacks();
        const std::string recipe = Recipe(packs);
        std::unique_ptr<kernel::Disc> disc = OpenGame(why);
        if (!why.empty()) return false;
        if (!Ready(recipe)) Make(packs, recipe, disc.get(), [](double, const char*) { return true; });
        Bytes game, made;
        if (!ReadGame(disc.get(), "airplanes.zip", game) || !ReadFile(Folder() / "airplanes.zip", made)) throw std::runtime_error("airplanes.zip could not be read");
        const campaign::Paints paints = campaign::FindPaints(game, made);

        const fs::path ai = AiPaintMark().parent_path(), work = ai.parent_path() / ("planes-work-" + std::to_string(GetCurrentProcessId()));
        struct Clean {
            const fs::path& path;
            ~Clean() {
                std::error_code ec;
                fs::remove_all(path, ec);
            }
        } clean{work};
        std::error_code ec;
        for (const fs::path& dir : {ai, work / "in", work / "up"}) fs::create_directories(dir, ec);
        Com com;
        auto give = [&](const std::string& name, campaign::Picture p) {
            for (size_t i = 3; i < p.px.size(); i += 4) p.px[i] = 255;
            const uint32_t w = uint32_t(p.w), h = uint32_t(p.h);
            if (!td::WriteBgra(work / "in" / (name + ".png"), Bgra(std::move(p)), w, h)) throw std::runtime_error("a picture could not be written");
        };
        auto take = [&](const std::string& name) {
            std::vector<uint8_t> bgra;
            uint32_t w = 0, h = 0;
            if (!td::ReadBgra(work / "up" / (name + ".png"), bgra, w, h)) throw std::runtime_error("an upscaled picture is missing");
            campaign::Picture p{int(w), int(h)};
            p.px = std::move(bgra);
            p.px = Bgra(std::move(p));
            p.w = int(w), p.h = int(h);
            return p;
        };
        for (size_t i = 0; i < paints.paints.size(); i++)
            if (size_t(paints.paints[i].skin) == i) give(paints.paints[i].name, campaign::Decode(paints.paints[i].texture));
        give("cards", paints.cards);
        if (!upscale(work / "in", work / "up")) throw std::runtime_error("Real-ESRGAN failed (a Vulkan graphics driver is needed)");
        const std::string done = kPaintRecipe + recipe;
        if (!WritePaints(paints, ai, [&](const campaign::Paint& p) { return take(p.name); }, take("cards")) ||
            !WriteFile(AiPaintMark(), done.data(), done.size()))
            throw std::runtime_error("the paint could not be written (disk full?)");
        return true;
    } catch (const std::exception& e) {
        why = e.what();
        return false;
    }
}

// With the DLC on the game reads the title update's archive after its own, and that has a list of starting values too: a
// new game would own none of the planes. So the update's archive is made again as well. dlc::Prepare puts this folder on the
// emulated hard disk in place of the imported one, which stays as it is; done.txt has the form it asks for. The folder
// is kept with the option off, as that is how dlc::Prepare knows its files again. The game starts again at each mission, so
// a copy that is whole and was made from the same files is not made again: UpdateMark has what it was made from, then done.txt
constexpr char kUpdateRecipe[] = "update 1\n";  // another value makes the copy again

// beside the three files: dlc::Prepare puts what is in the copy's own folder on the emulated hard disk
fs::path UpdateMark() { return Folder() / "update.txt"; }

std::string UpdateDone(const Bytes& imported, const Bytes& meta, const Bytes& zip) {
    return "update " + app::Sha1(imported) + "\ncontentmeta.xbx " + app::Sha1(meta) + "\nautoupdate.zip " + app::Sha1(zip) + "\n";
}

// the two files are read and hashed: one that was changed or damaged fits neither text
bool UpdateReady(const fs::path& folder, const std::string& recipe, const Bytes& imported) {
    Bytes zip, meta;
    if (!ReadFile(folder / "autoupdate.zip", zip) || !ReadFile(folder / "contentmeta.xbx", meta)) return false;
    const std::string done = UpdateDone(imported, meta, zip);
    return ReadText(folder / "done.txt") == done && ReadText(UpdateMark()) == kUpdateRecipe + recipe + done;
}

void PrepareUpdate() {
    if (!On()) return;
    try {
        const fs::path game = GamePath();
        std::error_code ec;
        const bool folder_of_game = fs::is_directory(game, ec);
        if (app::ProbeGame(folder_of_game ? game / "default.xbe" : game) == app::GameProbe::Match) g_game.emplace(app::Get().game_path, game);
        if (!dlc::On()) return;
        Bytes zip, meta, names;
        Packs packs = ReadPacks();
        const uint32_t have = packs.have;
        if (!have || !dlc::ReadUpdate(zip, meta)) return;
        std::string why;
        std::unique_ptr<kernel::Disc> disc = OpenGame(why);
        // without the game's names nothing can be made; Prepare tells the player why
        if (!why.empty() || !ReadGame(disc.get(), kInputs[0].name, names) || app::Sha1(names) != kInputs[0].sha1) return;
        // the three files first: where they can't be made the planes stay out, and the update must be the plain one then
        const std::string recipe = Recipe(packs);
        if (!Ready(recipe)) Make(packs, recipe, disc.get(), [](double, const char*) { return true; });
        const fs::path folder = app::ExeDir() / "mods" / "campaign-planes-update";
        if (!UpdateReady(folder, recipe, meta)) {
            const Bytes imported = meta, made = campaign::BuildUpdate(names, zip, have);
            if (!dlc::Relist(meta, zip, made)) throw std::runtime_error("its list of files is not as expected");
            const std::string done = UpdateDone(imported, meta, made), mark = kUpdateRecipe + recipe + done;
            PutInPlace(folder, {{"autoupdate.zip", &made}, {"contentmeta.xbx", &meta}}, done);
            WriteFile(UpdateMark(), mark.data(), mark.size());  // without it the copy is made again at the next start
            LOGR("campaign planes: the changed copy of the title update's data is made");
        }
        dlc::g_update_copy = folder;
    } catch (const std::exception& e) {
        LOGE("campaign planes: the title update stays as it is: %s", e.what());
    }
}

void Prepare(const Bytes& xbe) {
    try {
        std::string why, recipe;
        uint32_t planes = 0;
        if (On()) {
            Packs packs = ReadPacks();
            if (packs.damaged) {
                const std::string names = Names(packs.damaged, "");
                LOGE("campaign planes: damaged and left out: %s", names.c_str());
                if (packs.have) app::PostNote("Damaged, so not in the campaign: " + names + ". Import the DLC again.");
            }
            recipe = Recipe(packs);
            if (!packs.have) {
                why = packs.damaged ? "the imported planes are damaged. Import the DLC again." : "none of the four downloadable planes is imported.";
            } else if (!campaign_hooks::Fits(xbe)) {
                why = "this edition of the game is not one they work with.";
            } else {
                planes = packs.have;
                if (!Ready(recipe)) {
                    LOGR("campaign planes: making the files");
                    try {
                        Make(packs, recipe, kernel::MountedDisc(), [](double, const char*) { return true; });
                    } catch (const std::exception& e) {
                        why = std::string(e.what()) + ".";
                        planes = 0;
                    }
                }
            }
        }
        if (!Switch(planes ? recipe : std::string())) {
            if (planes) why = "the game's cache could not be cleared.";
            planes = 0;
        }
        if (planes) {
            for (const MadeFile& f : kOutputs) kernel::OverlayFile(f.name, (Folder() / f.name).string());
            gpu::texturedumper::AddFolder(Folder() / kPaint);
            LOGR("campaign planes: on (%s)", Names(planes, "").c_str());
        } else if (!why.empty()) {
            Without(why);
        }
        campaign_hooks::Set(planes);
        campaign_scenes::Set(planes && campaign_scenes::Fits(xbe) ? planes : 0);
    } catch (const std::exception& e) {
        Without(e.what());
        Switch({});  // the made files may be in the game's cache still
    }
}

bool Wanted() {
    const wchar_t* cmd = GetCommandLineW();
    return std::wcsstr(cmd, L"--prepare") && std::wcsstr(cmd, L"--campaign-planes");
}

int Run(const std::string& game) {
    std::freopen("NUL", "w", stderr);  // the log also writes to stderr: the output is only our own lines
    auto say = [](double done, const char* text) {
        std::printf("progress %.3f %s\n", done, text);
        std::fflush(stdout);
        return true;
    };
    std::string why;
    try {
        say(0, "Reading the downloadable planes");
        if (Packs p = ReadPacks(); !p.have || p.damaged) {  // damaged ones are replaced when the download is at hand
            dlc::Result r = dlc::ImportGiven();
            if (!r.ok && !p.have) why = r.message;
        }
        Packs packs = ReadPacks();
        const uint32_t have = packs.have;
        if (why.empty() && !have) why = "There is no plane among the imported DLC.";
        if (why.empty() && !Ready(Recipe(packs))) {
            std::unique_ptr<kernel::Disc> disc = OpenGame(why);
            if (why.empty()) Make(packs, Recipe(packs), disc.get(), say);
        }
        if (why.empty()) {
            g_on = true;
            std::string named = std::exchange(app::Get().game_path, game);
            app::Save();
            app::Get().game_path = named;
            std::string text = "Campaign planes: " + Names(have, "") + ".";
            if (std::string lacks = LacksText(packs); !lacks.empty()) text += " " + lacks;
            say(1, text.c_str());
            return 0;
        }
    } catch (const std::exception& e) {
        why = e.what();
    }
    std::printf("progress 1.000 Failed: %s\n", why.c_str());
    return 1;
}

}  // namespace campaign_planes
