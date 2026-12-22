/**
 * @file check.h
 * @brief Prüfungen für die Tests mit Qt.
 */
#pragma once

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>

#include <cstdio>

inline int failures = 0;  ///< Zahl der Fehler

/// @brief Meldet einen Fehler mit Zeile, wenn die Bedingung nicht gilt. @param ok Die Bedingung @param text Ihr Text @param file Datei @param line Zeile
inline void check(bool ok, const char* text, const char* file, int line) {
    if (ok) return;
    ++failures;
    std::printf("FEHLER %s:%d: %s\n", file, line, text);
    std::fflush(stdout);
}

/// @brief check() mit Text und Zeile.
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)

/// @brief Verarbeitet Ereignisse, bis die Bedingung gilt. @param condition Die Bedingung @param ms Zeitlimit @return false bei Zeitüberschreitung
template <class F>
bool waitFor(F&& condition, int ms = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(2);
    }
    return true;
}
