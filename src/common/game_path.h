// Where the game is, for the port's own tools that read its files (AI cutscenes and textures, the campaign planes).
#pragma once

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <vector>

#include "app/app.h"

// The same order as GameSources and FindGame in the SDK's game_files.cpp: the settings' path, or the assets folder when
// that is gone. In a folder: the extracted game, then the first disc image that the port can run.
inline std::filesystem::path GamePath() {
    namespace fs = std::filesystem;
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
