// SPDX-License-Identifier: GPL-3.0-only
// Converts the original game's textures into DDS files. Runs while the client is being installed.
#include "background_work.h"
#include "original_texture.h"
#include "playfield_ground.h"
#include "resource_database.h"
#include "texture_cache.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using neweden::BackgroundWork;
using neweden::ResourceDatabase;
using neweden::TextureCache;

volatile std::sig_atomic_t stopRequested = 0;

void requestStop(int)
{
    stopRequested = 1;
}

// What went wrong in the threads.
struct Problems
{
    std::mutex mutex;
    std::vector<std::string> unusable;
    std::string notSaved; // stops everything, because the next one won't be saved either
};

bool isInside(const std::filesystem::path &path, const std::filesystem::path &folder)
{
    std::error_code problem;
    const auto inner = std::filesystem::weakly_canonical(path, problem);
    const auto outer = std::filesystem::weakly_canonical(folder, problem);
    return std::ranges::mismatch(outer, inner).in1 == outer.end();
}

void showProgress(std::size_t done, std::size_t count)
{
    std::cout << "\rConverting textures: " << done << " of " << count << " ("
              << (count > 0 ? done * 100 / count : 100) << "%)" << std::flush;
}

// Returns the program's exit code.
int convert(const ResourceDatabase &database, const TextureCache &target)
{
    std::vector<ResourceDatabase::Entry> textures;
    for (const std::uint32_t type :
         {neweden::RecordType::GroundTexture, neweden::RecordType::ObjectTexture}) {
        const auto entries = database.entries(type);
        textures.insert(textures.end(), entries.begin(), entries.end());
    }
    if (textures.empty()) {
        std::cerr << "The game's database has no textures\n";
        return 1;
    }

    Problems problems;
    bool stopped = false;
    {
        BackgroundWork work(textures.size(), [&](std::size_t i) {
            const auto &[type, id, position] = textures[i];
            std::string error;
            const bool usable =
                    !neweden::loadOriginalTexture(database, target, type, id, error).empty();
            if (error.empty())
                return;
            const std::lock_guard lock(problems.mutex);
            const std::string message =
                    "Texture " + std::to_string(type) + ':' + std::to_string(id) + ": " + error;
            if (usable)
                problems.notSaved = message;
            else
                problems.unusable.push_back(message);
        });
        while (!work.isFinished() && !stopped) {
            showProgress(work.done(), work.count());
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const std::lock_guard lock(problems.mutex);
            stopped = stopRequested || !problems.notSaved.empty();
        }
        showProgress(work.done(), work.count());
        std::cout << std::endl;
    } // waits for the textures that are being converted

    for (const std::string &message : problems.unusable)
        std::cerr << message << '\n';
    if (!problems.notSaved.empty()) {
        std::cerr << problems.notSaved << "\nIs the disk full, or the folder protected?\n";
        return 1;
    }
    if (stopped) {
        std::cout << "Stopped. Start it again to carry on.\n";
        return 1;
    }
    std::cout << "Done, " << problems.unusable.size() << " textures can't be used\n";
    return problems.unusable.empty() ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 3) {
        std::cerr << "Usage: neweden-textures <folder of your Anarchy Online installation> "
                     "<folder for the converted textures>\n";
        return 2;
    }
    const std::filesystem::path game = argv[1];
    const std::filesystem::path target = argv[2];
    if (isInside(target, game)) {
        std::cerr << "The converted textures can't go into the game's own folder\n";
        return 2;
    }

    std::string error;
    const auto database = ResourceDatabase::open(game / "cd_image" / "data" / "db", error);
    if (!database) {
        std::cerr << "Can't read the game's database: " << error << '\n';
        return 1;
    }

    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    const TextureCache cache(target);
    cache.removeLeftovers();
    return convert(*database, cache);
}
