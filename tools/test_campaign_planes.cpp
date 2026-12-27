// Runs src/common/campaign_build.cpp without the game's window or the SDK (tools\test_campaign_planes.ps1 builds it). The
// files are the player's own and never part of this repository.
//   test_campaign_planes <folder with the game's files> <folder with the packs' zips> <output folder>
// The three files and the plain larger paints, 1024 x 1024 pixels of red, green, blue and alpha.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "campaign_build.h"
#include "campaign_paint.h"

using campaign::Bytes;

static Bytes Load(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}

static void Save(const std::filesystem::path& path, const Bytes& data) {
    std::ofstream f;
    f.exceptions(std::ios::failbit | std::ios::badbit);
    f.open(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    f.flush();
}

int main(int argc, char** argv) {
    if (argc != 4) return std::printf("usage: test_campaign_planes <game folder> <packs folder> <output folder>\n"), 2;
    std::filesystem::path game = argv[1], packs = argv[2], out = argv[3];
    std::error_code ec;
    for (const char* name : {"PandoraBridge.bin", "airplanes.zip", "data.zip"})
        if (std::filesystem::equivalent(game / name, out / name, ec) || std::filesystem::equivalent(game, out, ec))
            return std::printf("the output folder has the game's own files: choose another\n"), 2;
    campaign::Inputs in{Load(game / "ConfigNames.bin"), Load(game / "PandoraBridge.bin"), Load(game / "airplanes.zip"), Load(game / "data.zip"), {}};
    for (int i = 0; i < campaign::kPlanes; i++) in.packs[i] = Load(packs / ("content_pf_" + campaign::Lower(campaign::kPlaneNames[i]) + ".zip"));
    try {
        campaign::Outputs made = campaign::Build(in, [](double done, const char* what) { std::printf("%3.0f%% %s\n", done * 100, what); });
        std::filesystem::create_directories(out);
        Save(out / "PandoraBridge.bin", made.bridge);
        Save(out / "airplanes.zip", made.airplanes);
        Save(out / "data.zip", made.data);
        campaign::Paints p = campaign::FindPaints(in.airplanes, made.airplanes);
        const campaign::Picture cards = campaign::Enlarge(p.cards);
        std::vector<campaign::Picture> pictures;
        for (const campaign::Paint& paint : p.paints) {
            const bool wreck = &p.paints[size_t(paint.skin)] != &paint;
            pictures.push_back(wreck ? campaign::WreckPaint(paint, pictures[size_t(paint.skin)])
                                     : campaign::FinishPaint(paint, campaign::Enlarge(campaign::Decode(paint.texture)), p.cards, cards));
            Save(out / (paint.name + ".rgba"), pictures.back().px);
        }
    } catch (const std::exception& e) {
        return std::printf("failed: %s\n", e.what()), 1;
    }
    return 0;
}
