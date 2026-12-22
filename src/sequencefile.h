/**
 * @file sequencefile.h
 * @brief Bildsequenzen in einer Datei (.gtwseq) und einzelne TIFF-Dateien.
 *
 * Aufbau einer Sequenz, alles Little Endian:
 * - Kopf (SequenceHeader) am Anfang, ab Byte 256 eine Beschreibung als JSON. Zusammen headerSize Byte.
 * - Bilder unverändert wie von der Kamera, jedes beginnt an einem Vielfachen von slotSize hinter dem Kopf.
 * - Verzeichnis mit einem SequenceEntry je Bild ab indexOffset.
 *
 * Fehlt das Verzeichnis, etwa nach einem Absturz, sind die Bilder trotzdem lesbar.
 */
#pragma once

#include "frame.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

/// @brief Kopf der Datei.
struct SequenceHeader {
    char magic[8] = {'G', 'T', 'W', 'S', 'E', 'Q', '1', 0};  ///< Kennung
    uint32_t version = 1;       ///< Version des Formats
    uint32_t headerSize = 0;    ///< Abstand der Bilder vom Dateianfang
    uint64_t slotSize = 0;      ///< Abstand zweier Bilder
    uint64_t frameSize = 0;     ///< Byte je Bild
    uint32_t width = 0;         ///< Breite
    uint32_t height = 0;        ///< Höhe
    uint32_t pixelFormat = 0;   ///< Pixelformat nach PFNC
    uint32_t descriptionSize = 0;  ///< Länge der Beschreibung ab Byte 256
    uint64_t stride = 0;        ///< Byte von Zeile zu Zeile, 0 wenn Zeilen nicht an Bytegrenzen beginnen
    uint64_t frameCount = 0;    ///< Zahl der Bilder, 0 solange die Datei nicht abgeschlossen ist
    uint64_t indexOffset = 0;   ///< Lage des Verzeichnisses, 0 solange die Datei nicht abgeschlossen ist
};
static_assert(sizeof(SequenceHeader) == 72);

/// @brief Angaben zu einem Bild.
struct SequenceEntry {
    uint64_t id = 0;         ///< Bildnummer der Kamera
    uint64_t timestamp = 0;  ///< Zeitstempel der Kamera
    uint64_t hostTime = 0;   ///< Empfang in Nanosekunden seit Beginn der Aufzeichnung
    uint64_t missing = 0;    ///< Fehlende Bilder vor diesem, nicht empfangen oder nicht geschrieben
    uint32_t flags = 0;      ///< Bit 0: Teile des Bilds fehlen
    uint32_t reserved = 0;   ///< Immer 0
};
static_assert(sizeof(SequenceEntry) == 40);

/// @brief Fehler beim Lesen oder Schreiben einer Datei.
class FileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// @brief Datei, die am Zwischenspeicher des Betriebssystems vorbei geschrieben wird. Das spart eine Kopie im RAM.
class DirectFile {
public:
    static constexpr size_t alignment = 4096;  ///< Lage und Länge müssen Vielfache davon sein

    /// @brief Legt die Datei an, eine vorhandene wird überschrieben. @param path Name @throws FileError
    explicit DirectFile(const std::filesystem::path& path);
    ~DirectFile();
    DirectFile(const DirectFile&) = delete;
    DirectFile& operator=(const DirectFile&) = delete;

    /// @brief Schreibt einen Block und wartet darauf. @param offset Lage in der Datei @param data Daten, beliebig ausgerichtet
    /// @param size Länge @throws FileError
    void write(uint64_t offset, const uint8_t* data, size_t size);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;  ///< Betriebssystem
};

/// @brief Schreibt eine Sequenz. Alle Bilder müssen gleich groß sein und dasselbe Format haben.
class SequenceWriter {
public:
    /// @brief Legt die Datei an. @param path Name @param first Bild, das Größe und Format vorgibt @param description Beschreibung als JSON
    /// @throws FileError
    SequenceWriter(const std::filesystem::path& path, const Frame& first, const std::string& description);
    /// @brief Schließt die Datei ab, Fehler dabei gehen verloren. Besser vorher finish() aufrufen.
    ~SequenceWriter();

    /// @brief Ob ein Bild zur Sequenz passt. @param frame Das Bild @return false bei anderer Größe oder anderem Format
    bool fits(const Frame& frame) const;
    /// @brief Hängt ein Bild an. @param frame Das Bild, muss passen @param entry Angaben dazu @throws FileError
    void write(const Frame& frame, const SequenceEntry& entry);
    /// @brief Schreibt Verzeichnis und Kopf. @throws FileError
    void finish();
    /// @brief Bisherige Dateigröße. @return Byte
    uint64_t bytes() const { return header.headerSize + header.slotSize * entries.size(); }

private:
    void writeHeader();

    DirectFile file;                     ///< Die Datei
    SequenceHeader header;               ///< Kopf
    std::string description;             ///< Beschreibung
    std::vector<SequenceEntry> entries;  ///< Verzeichnis
    std::vector<uint8_t> tail;           ///< Letzter, nicht voller Block eines Bilds
    bool finished = false;               ///< finish() ist fertig
};

/// @brief Liest eine Sequenz. Nur aus einem Thread verwenden.
class SequenceReader {
public:
    /// @brief Öffnet die Datei und prüft alle Angaben. @param path Name @throws FileError
    explicit SequenceReader(const std::filesystem::path& path);

    /// @brief Zahl der Bilder. @return Anzahl
    size_t size() const { return entries.size(); }
    /// @brief Kopf. @return Der Kopf
    const SequenceHeader& info() const { return header; }
    /// @brief Beschreibung. @return JSON
    const std::string& description() const { return text; }
    /// @brief Angaben zu einem Bild. @param index Nummer @return Die Angaben, ohne Verzeichnis nur die Nummer
    const SequenceEntry& entry(size_t index) const { return entries[index]; }
    /// @brief Ob die Aufzeichnung ordentlich beendet wurde. @return false ohne Verzeichnis
    bool isComplete() const { return complete; }
    /// @brief Liest ein Bild. @param index Nummer @return Das Bild, unabhängig vom Leser @throws FileError
    FramePtr read(size_t index);

private:
    struct Closer {
        void operator()(std::FILE* f) const { std::fclose(f); }
    };
    void readAt(uint64_t offset, void* data, size_t size);

    std::unique_ptr<std::FILE, Closer> file;  ///< Die Datei
    SequenceHeader header;                    ///< Kopf
    std::string text;                         ///< Beschreibung
    std::vector<SequenceEntry> entries;       ///< Verzeichnis
    bool complete = false;                    ///< Verzeichnis war vorhanden
};

/**
 * @brief Schreibt ein unkomprimiertes TIFF. Die Werte bleiben unverändert, 12 Bit also 0 bis 4095.
 * @param path        Name
 * @param values      Werte, Zeile für Zeile, bei 3 Kanälen R, G, B
 * @param width       Breite
 * @param height      Höhe
 * @param channels    1 oder 3
 * @param bits        Gültige Bits je Wert. Bis 8 wird mit 8 Bit gespeichert, sonst mit 16
 * @param description Text für das Feld ImageDescription
 * @throws FileError
 */
void writeTiff(const std::filesystem::path& path, const uint16_t* values, int width, int height, int channels, int bits, const std::string& description);
