// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <thread>
#include <vector>

namespace neweden {

// Does many similar pieces of work on several threads, while the caller carries on.
//
// Work is called once for each number below count, in any order and several at once. It must not
// throw. Destroying this skips the pieces that haven't begun, and waits for those that have.
class BackgroundWork
{
public:
    // By default, it uses every processor core but two, which stay free for drawing and other
    // programs. It always uses at least one.
    BackgroundWork(std::size_t count, std::function<void(std::size_t)> work,
                   std::size_t threads = 0);
    ~BackgroundWork();

    BackgroundWork(const BackgroundWork &) = delete;
    BackgroundWork &operator=(const BackgroundWork &) = delete;

    std::size_t count() const { return m_count; }
    std::size_t done() const { return m_done; }

    // Once this is true, everything the work has written can be read.
    bool isFinished() const { return m_done == m_count; }

private:
    void run();

    const std::size_t m_count;
    const std::function<void(std::size_t)> m_work;
    std::atomic<std::size_t> m_next = 0;
    std::atomic<std::size_t> m_done = 0;
    std::atomic<bool> m_stopped = false;
    std::vector<std::thread> m_threads;
};

} // namespace neweden
