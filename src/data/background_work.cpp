// SPDX-License-Identifier: GPL-3.0-only
#include "background_work.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace neweden {

namespace {

constexpr std::size_t FreeCores = 2;

} // namespace

BackgroundWork::BackgroundWork(std::size_t count, std::function<void(std::size_t)> work,
                               std::size_t threads)
    : m_count(count), m_work(std::move(work))
{
    if (threads == 0) {
        const std::size_t cores = std::thread::hardware_concurrency(); // 0 if unknown
        threads = cores > FreeCores ? cores - FreeCores : 1;
    }
    threads = std::min(threads, count);
    m_threads.reserve(threads);
    try {
        for (std::size_t i = 0; i < threads; ++i)
            m_threads.emplace_back(&BackgroundWork::run, this);
    } catch (const std::system_error &) {
        // The system has no threads left, so make do with those we got.
        if (m_threads.empty())
            run();
    }
}

BackgroundWork::~BackgroundWork()
{
    m_stopped = true;
    for (std::thread &thread : m_threads)
        thread.join();
}

void BackgroundWork::run()
{
    while (!m_stopped) {
        const std::size_t piece = m_next++;
        if (piece >= m_count)
            return;
        m_work(piece);
        ++m_done;
    }
}

} // namespace neweden
