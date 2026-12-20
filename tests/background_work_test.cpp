// SPDX-License-Identifier: GPL-3.0-only
#include "background_work.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <latch>
#include <optional>

using neweden::BackgroundWork;

namespace {

void waitFor(const BackgroundWork &work)
{
    while (!work.isFinished())
        std::this_thread::yield();
}

} // namespace

TEST_CASE("Every piece of work is done once")
{
    for (const std::size_t threads : {0, 1, 3, 50}) {
        CAPTURE(threads);
        std::vector<int> times(40);
        BackgroundWork work(times.size(), [&times](std::size_t i) { ++times[i]; }, threads);
        waitFor(work);
        CHECK(work.done() == times.size());
        CHECK(std::ranges::all_of(times, [](int count) { return count == 1; }));
    }
}

TEST_CASE("No work is finished at once")
{
    const BackgroundWork work(0, [](std::size_t) { FAIL(); });
    CHECK(work.isFinished());
}

TEST_CASE("Pieces are worked on at the same time")
{
    // Each piece waits for the other, so this would never end if they ran one after another.
    std::latch both(2);
    BackgroundWork work(2, [&both](std::size_t) { both.arrive_and_wait(); }, 2);
    waitFor(work);
    CHECK(work.done() == 2);
}

TEST_CASE("Stopping early waits for what has begun and skips the rest")
{
    std::latch begun(1);
    std::latch mayEnd(1);
    std::atomic<int> ended = 0;
    std::optional<BackgroundWork> work;
    work.emplace(100, [&](std::size_t i) {
        if (i == 0) {
            begun.count_down();
            mayEnd.wait();
        }
        ++ended;
    }, 1);
    begun.wait();
    CHECK(work->done() == 0);
    CHECK_FALSE(work->isFinished());

    std::thread release([&mayEnd] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        mayEnd.count_down();
    });
    work.reset();
    CHECK(ended == 1);
    release.join();
}
