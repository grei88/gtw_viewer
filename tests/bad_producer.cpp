/**
 * @file bad_producer.cpp
 * @brief Fehlerhafte Producer für die Tests: stürzt beim Laden ab oder kehrt nicht zurück.
 */
#include <chrono>
#include <thread>

#ifdef _MSC_VER
#include <intrin.h>
#endif

#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#else
#define EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

struct AtLoad {
    AtLoad() {
#ifdef BAD_CRASH
#ifdef _MSC_VER
        __fastfail(1);  // einen Zugriffsfehler würde LoadLibrary abfangen und nur als Ladefehler melden
#else
        __builtin_trap();
#endif
#else
        std::this_thread::sleep_for(std::chrono::minutes(5));
#endif
    }
} const atLoad;

}

/// @brief Damit die Datei wie ein Producer aussieht. @return Immer ein Fehler
EXPORT int GCInitLib() { return -1001; }
