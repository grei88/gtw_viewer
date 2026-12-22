/**
 * @file threadpool.h
 * @brief Verteilt Schleifen auf mehrere Threads.
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

/// @brief Feste Zahl von Threads für kurze, gleichartige Aufgaben.
class ThreadPool {
public:
    /// @brief Startet die Threads. @param threads Anzahl mit dem Aufrufer, 0: halbe Zahl der logischen Kerne
    explicit ThreadPool(int threads = 0);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    /**
     * @brief Ruft task(0) bis task(count - 1) verteilt auf und wartet auf alle. Der Aufrufer rechnet mit.
     *
     * Mehrere Aufrufer kommen nacheinander dran. task darf nicht selbst run aufrufen und keine Ausnahme werfen.
     *
     * @param count Zahl der Aufgaben
     * @param task  Die Aufgabe
     */
    void run(int count, const std::function<void(int)>& task);

private:
    void work();

    std::mutex callers;                                 ///< Nur ein run zur gleichen Zeit
    std::mutex mutex;                                   ///< Schützt die folgenden Felder
    std::condition_variable wake;                       ///< Neue Arbeit oder Ende
    std::condition_variable done;                       ///< Alle Threads sind fertig
    const std::function<void(int)>* current = nullptr;  ///< Aufgabe des laufenden run
    int total = 0;                                      ///< Zahl der Aufgaben
    std::atomic<int> next{0};                           ///< Nächste Aufgabe
    int active = 0;                                     ///< Threads, die noch rechnen
    unsigned generation = 0;                            ///< Zählt die Aufrufe von run
    bool quit = false;                                  ///< Threads beenden
    std::vector<std::thread> workers;                   ///< Die Threads
};
