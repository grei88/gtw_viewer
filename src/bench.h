/**
 * @file bench.h
 * @brief Misst die Anzeige.
 */
#pragma once

#include <QString>

class MainWindow;

/**
 * @brief Zeigt nacheinander mehrere Ansichten, misst dabei und beendet danach das Programm.
 *
 * Neben das Ergebnis kommt je Ansicht ein Bildschirmfoto der Anzeige.
 *
 * @param window  Fenster mit laufender Quelle
 * @param path    Ergebnisdatei (JSON)
 * @param seconds Dauer je Ansicht
 */
void runBench(MainWindow& window, const QString& path, double seconds);
