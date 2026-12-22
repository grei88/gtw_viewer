/**
 * @file threadpool.cpp
 * @brief Umsetzung von ThreadPool.
 */
#include "threadpool.h"

#include <algorithm>

ThreadPool::ThreadPool(int threads) {
    if (threads <= 0) threads = std::max(2, static_cast<int>(std::thread::hardware_concurrency()) / 2);
    for (int i = 1; i < threads; ++i) workers.emplace_back([this] { work(); });
}

ThreadPool::~ThreadPool() {
    {
        const std::lock_guard lock(mutex);
        quit = true;
    }
    wake.notify_all();
    for (std::thread& t : workers) t.join();
}

void ThreadPool::run(int count, const std::function<void(int)>& task) {
    const std::lock_guard caller(callers);
    {
        const std::lock_guard lock(mutex);
        current = &task;
        total = count;
        next = 0;
        active = static_cast<int>(workers.size());
        ++generation;
    }
    wake.notify_all();
    for (int i = next++; i < count; i = next++) task(i);
    std::unique_lock lock(mutex);
    done.wait(lock, [this] { return active == 0; });
    current = nullptr;
}

void ThreadPool::work() {
    unsigned seen = 0;
    std::unique_lock lock(mutex);
    for (;;) {
        wake.wait(lock, [&] { return quit || generation != seen; });
        if (quit) return;
        seen = generation;
        const auto* task = current;
        const int count = total;
        lock.unlock();
        for (int i = next++; i < count; i = next++) (*task)(i);
        lock.lock();
        if (--active == 0) done.notify_all();
    }
}
