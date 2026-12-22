# gtw_viewer

Viewer für eine Kamera über GenTL-Producer (.cti), mit Qt 6 und [gentl_wrapper](https://github.com/grei88/gentl_wrapper). Ausgelegt auf große Bilder bis 150 MP.

**Status:** Version 0.6.2. Kameras suchen, Producer einzeln abschalten, Livebild mit Zoom, Verschieben und Pixelwert unter der Maus, Neuverbindung nach Verbindungsverlust. Dazu der Schnellzugriff: Belichtung, Bildrate, Gain, Trigger mit Softwaretrigger, Pixelformat und der Bildausschnitt, auch grafisch. Alle übrigen Features stehen in einem Baum mit Suche. Dazu Histogramm, Profile, Kontrast und Falschfarben. Speichern von Einzelbildern, Aufzeichnen als Sequenz, TIFF-Serie oder Video, Abspielen und Exportieren von Sequenzen. Oberfläche und Meldungen sind englisch.

## Bauen

Nötig sind Visual Studio 2022 (oder die Build Tools), CMake ab 3.21, Qt 6.11.1 „MSVC 2022 64-bit“ unter `C:/Qt` mit „Qt Shader Tools“ und „Qt Multimedia“ und Git. gentl_wrapper wird aus dem Nachbarordner `../gentl_wrapper` genommen. Fehlt er, lädt CMake die passende Version (`GTW_TAG` in [CMakeLists.txt](CMakeLists.txt)) von GitHub.

```
cmake --preset windows
cmake --build --preset windows --parallel
ctest --preset windows
```

Liegt Qt woanders: `cmake --preset windows -DCMAKE_PREFIX_PATH=<Qt>/msvc2022_64`. Das Programm liegt danach mit allen Qt-DLLs in `build/Release`.

## Weitergeben

```
cmake -DDEST=E:/gtw_viewer -P cmake/deploy.cmake
```

Das stellt aus dem Release-Build einen Ordner zusammen, der ohne Installation läuft, mit Qt, MSVC-Laufzeit, Lizenzen und Kurzanleitung. Auf dem Ziel-PC muss nur der GenTL-Producer der Kamera installiert sein.

## Verwenden

Ohne Optionen öffnet sich der Suchdialog. Er durchsucht alle Producer aus `GENICAM_GENTL64_PATH`, weitere lassen sich hinzufügen. Ein Producer ohne Häkchen wird nie geladen. Jeder Producer läuft bei der Suche in einem eigenen Prozess, ein Absturz oder Hänger trifft den Viewer also nicht. Beim Wechsel zu einer Kamera an einem anderen Producer startet sich der Viewer neu.

| Bedienung | |
|---|---|
| Mausrad | Zoom an der Mausposition |
| Ziehen | Verschieben |
| Doppelklick | Ganzes Bild |
| F5 | Start und Stop |
| Strg+O | Kamera suchen |
| F6 | Softwaretrigger |
| Strg+S | Bild speichern |
| F9 | Aufzeichnung starten und beenden |
| Leertaste, Komma, Punkt | Wiedergabe: Pause, Bild zurück, Bild vor |

**Bildausschnitt:** Rahmen auf der Miniatur ziehen oder Zahlen eingeben, dann „Apply“. „Drag in image“ zeigt den Rahmen im Livebild und dazu den ganzen Sensor, damit sich der Ausschnitt auch vergrößern lässt. Die Miniatur zeigt das letzte Bild des ganzen Sensors, der Teil im Ausschnitt wird jede Sekunde aus dem Livebild erneuert. „Refresh preview“ nimmt den ganzen Sensor neu auf: Die Kamera schaltet dafür kurz auf den ganzen Sensor und zurück, nicht während einer Aufzeichnung. Sperrt die Kamera eine Einstellung während der Aufnahme, hält der Viewer sie dafür kurz an.

**Alle Features (All features):** Neben dem Anzeigenamen steht der technische Name, wenn sie sich unterscheiden, ebenso bei den Einträgen von Auswahlen. Suche nach Name oder Kategorie, Stufe von Beginner bis All, dazu die Module des Producers auf der PC-Seite. Zahlen mit Grenzen haben einen Schieberegler, ein Klick auf den Wert öffnet die Eingabe. Zahlen gehen mit Komma, Punkt oder hexadezimal mit `0x`. Befehle, die Einstellungen verwerfen oder speichern, fragen vorher nach.

**Histogramm:** linear oder logarithmisch, ganzes Bild oder sichtbarer Bereich, bei Farbe je Kanal, mit Mittelwert, Streuung und Anteil gesättigter Pixel. Die orangen Griffe setzen Schwarz- und Weißpunkt der Anzeige. Bei großen Livebildern zählt es nur einen Teil der Zeilen und sagt das dazu. Kontrast, Gamma und Falschfarben ändern nur die Anzeige, nie die Bilddaten.

**Profile:** Knopf „Profiles“, ein Klick ins Bild setzt das Fadenkreuz. Gemittelt wird auf Wunsch über mehrere Zeilen und Spalten. Ab 32-facher Vergrößerung stehen die Werte in den Pixeln.

**Speichern (Recording):** Einzelbild als TIFF mit unveränderten Werten, TIFF in Farbe, PNG, Rohdaten mit JSON oder als Ansicht wie angezeigt. Aufzeichnen als Sequenz (`.gtwseq`, unverändert und am schnellsten), als TIFF-Serie oder als Video (MP4, H.264, 8 Bit wie angezeigt, höchstens 3840 Pixel breit). Länge von Hand, nach Bildzahl oder Sekunden, wahlweise nur jedes n-te Bild. „Buffer“ legt fest, wie viel Speicher Bilder puffert, wenn das Laufwerk langsamer ist als die Kamera, höchstens 64 Bilder. „Test drive“ misst das Laufwerk. Ausgelassene und verlorene Bilder werden gezählt und in der Sequenz vermerkt.

**Sequenzen abspielen:** „Open sequence“, `--play` oder Datei ins Fenster ziehen. Die Leiste unter dem Bild steuert die Wiedergabe. „Export sequence“ schreibt jedes Bild als TIFF oder Video. In Python liest [python/gtwseq.py](python/gtwseq.py) Sequenzen als NumPy-Arrays, das Format steht in [src/sequencefile.h](src/sequencefile.h).

**Nach einem Stromausfall** der Kamera setzt der Viewer beim Neuverbinden die letzten Werte des Schnellzugriffs und alle Änderungen aus dem Baum wieder. Geschrieben wird nur, was abweicht. Wer selbst `DeviceReset`, `UserSetLoad` oder `FactoryDefaults` ausführt, behält die neuen Werte.

| Option | |
|---|---|
| `--open "Producer\|Interface\|Kamera"` | Kamera suchen und öffnen, Auswahl wie bei `gtw::open`, zum Beispiel `"sv_gev_tl\|\|"` |
| `--open-last` | Zuletzt verwendete Kamera |
| `--play datei.gtwseq` | Sequenz abspielen |
| `--synthetic BxH,Format,fps` | Testbilder ohne Kamera, Format nach PFNC, zum Beispiel `14192x10640,BayerRG12p,22` |
| `--screenshot datei.png` | Nach `--seconds` ein Bild des Fensters speichern und beenden |
| `--max-rate fps` | Obergrenze der Anzeige. Ohne Angabe 30 für Bilder ab 50 MP, sonst keine |
| `--bench datei.json` | Anzeige messen, dazu `--seconds`, `--maximized`, `--no-vsync` |

Das Programmsymbol erzeugt `python tools/make_icon.py` (Pillow) in `resources/`.

## Lizenz

MIT, siehe [LICENSE](LICENSE). Qt steht unter der LGPL und wird dynamisch gelinkt.

Fertige Pakete für Windows gibt es unter [Releases](https://github.com/grei88/gtw_viewer/releases).
