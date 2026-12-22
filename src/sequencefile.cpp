/**
 * @file sequencefile.cpp
 * @brief Umsetzung der Dateiformate.
 */
#include "sequencefile.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <malloc.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

constexpr size_t descriptionOffset = 256;
constexpr size_t block = DirectFile::alignment;

uint64_t roundUp(uint64_t n) { return (n + block - 1) / block * block; }

std::string show(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

/// @brief Speicher an einer Blockgrenze.
struct Aligned {
    explicit Aligned(size_t n) : size(n) {
#ifdef _WIN32
        data = static_cast<uint8_t*>(_aligned_malloc(n, block));
#else
        data = static_cast<uint8_t*>(std::aligned_alloc(block, n));
#endif
        if (!data) throw std::bad_alloc();
    }
    ~Aligned() {
#ifdef _WIN32
        _aligned_free(data);
#else
        std::free(data);
#endif
    }
    Aligned(const Aligned&) = delete;
    Aligned& operator=(const Aligned&) = delete;
    uint8_t* data;
    size_t size;
};

}

#ifdef _WIN32

struct DirectFile::Impl {
    static constexpr size_t chunk = size_t{4} << 20;
    static constexpr size_t depth = 8;  // so viele Teile gleichzeitig, sonst schöpft eine schnelle SSD ihre Rate nicht aus

    HANDLE file = INVALID_HANDLE_VALUE;
    std::array<OVERLAPPED, depth> slots{};
    std::array<DWORD, depth> expected{};
    std::array<bool, depth> busy{};
    std::unique_ptr<Aligned> copy;  // für Daten, die nicht an einer Blockgrenze liegen
    std::string name;

    [[noreturn]] void fail(DWORD code) const {
        if (code == ERROR_FILE_TOO_LARGE || code == ERROR_INVALID_PARAMETER) throw FileError(name + ": file too large for this drive (FAT32 allows 4 GB)");
        throw FileError(name + ": " + std::system_category().message(static_cast<int>(code)));
    }
    void wait(size_t i) {
        if (!busy[i]) return;
        busy[i] = false;
        DWORD done = 0;
        if (!GetOverlappedResult(file, &slots[i], &done, TRUE)) fail(GetLastError());
        if (done != expected[i]) throw FileError(name + ": disk full");
    }
    void waitAll() {
        for (size_t i = 0; i < depth; ++i) wait(i);
    }
};

DirectFile::DirectFile(const std::filesystem::path& path) : impl(std::make_unique<Impl>()) {
    impl->name = show(path);
    impl->file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (impl->file == INVALID_HANDLE_VALUE) impl->fail(GetLastError());
    for (OVERLAPPED& o : impl->slots) o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

DirectFile::~DirectFile() {
    // Nach einem Fehler können noch Teile unterwegs sein, ihr Speicher darf vorher nicht verschwinden.
    CancelIoEx(impl->file, nullptr);
    for (size_t i = 0; i < Impl::depth; ++i) {
        DWORD done = 0;
        if (impl->busy[i]) GetOverlappedResult(impl->file, &impl->slots[i], &done, TRUE);
        CloseHandle(impl->slots[i].hEvent);
    }
    CloseHandle(impl->file);
}

void DirectFile::write(uint64_t offset, const uint8_t* data, size_t size) {
    const bool direct = reinterpret_cast<uintptr_t>(data) % block == 0;
    if (!direct && !impl->copy) impl->copy = std::make_unique<Aligned>(Impl::chunk * Impl::depth);
    try {
        size_t slot = 0;
        for (size_t done = 0; done < size; done += Impl::chunk, slot = (slot + 1) % Impl::depth) {
            impl->wait(slot);
            const size_t n = std::min(Impl::chunk, size - done);
            const uint8_t* from = data + done;
            if (!direct) {
                uint8_t* const to = impl->copy->data + slot * Impl::chunk;
                std::memcpy(to, from, n);
                from = to;
            }
            OVERLAPPED& o = impl->slots[slot];
            const uint64_t at = offset + done;
            o.Offset = static_cast<DWORD>(at);
            o.OffsetHigh = static_cast<DWORD>(at >> 32);
            impl->expected[slot] = static_cast<DWORD>(n);
            if (!WriteFile(impl->file, from, static_cast<DWORD>(n), nullptr, &o)) {
                const DWORD code = GetLastError();
                if (code != ERROR_IO_PENDING) impl->fail(code);
            }
            impl->busy[slot] = true;
        }
        impl->waitAll();
    } catch (...) {
        // data gehört dem Aufrufer und ist nach der Ausnahme vielleicht weg.
        CancelIoEx(impl->file, nullptr);
        for (size_t i = 0; i < Impl::depth; ++i) {
            DWORD done = 0;
            if (std::exchange(impl->busy[i], false)) GetOverlappedResult(impl->file, &impl->slots[i], &done, TRUE);
        }
        throw;
    }
}

#else

struct DirectFile::Impl {
    int file = -1;
    std::unique_ptr<Aligned> copy;
    std::string name;
};

DirectFile::DirectFile(const std::filesystem::path& path) : impl(std::make_unique<Impl>()) {
    impl->name = show(path);
    impl->file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_DIRECT, 0644);
    if (impl->file < 0) impl->file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);  // zum Beispiel tmpfs kennt O_DIRECT nicht
    if (impl->file < 0) throw FileError(impl->name + ": " + std::strerror(errno));
}

DirectFile::~DirectFile() { ::close(impl->file); }

void DirectFile::write(uint64_t offset, const uint8_t* data, size_t size) {
    constexpr size_t chunk = size_t{16} << 20;
    const bool direct = reinterpret_cast<uintptr_t>(data) % block == 0;
    if (!direct && !impl->copy) impl->copy = std::make_unique<Aligned>(chunk);
    for (size_t done = 0; done < size;) {
        const size_t n = std::min(chunk, size - done);
        const uint8_t* from = data + done;
        if (!direct) {
            std::memcpy(impl->copy->data, from, n);
            from = impl->copy->data;
        }
        const ssize_t written = ::pwrite(impl->file, from, n, static_cast<off_t>(offset + done));
        if (written <= 0) throw FileError(impl->name + ": " + std::strerror(errno));
        done += static_cast<size_t>(written);
    }
}

#endif

SequenceWriter::SequenceWriter(const std::filesystem::path& path, const Frame& first, const std::string& d) : file(path), description(d), tail(block) {
    header.headerSize = static_cast<uint32_t>(roundUp(descriptionOffset + description.size()));
    header.frameSize = first.size;
    header.slotSize = roundUp(first.size);
    header.width = static_cast<uint32_t>(first.width);
    header.height = static_cast<uint32_t>(first.height);
    header.pixelFormat = first.format ? first.format->code : first.code;
    header.stride = first.stride;
    header.descriptionSize = static_cast<uint32_t>(description.size());
    writeHeader();
}

SequenceWriter::~SequenceWriter() {
    try {
        finish();
    } catch (const std::exception&) {  // die Bilder bleiben auch ohne Verzeichnis lesbar
    }
}

void SequenceWriter::writeHeader() {
    std::vector<uint8_t> data(header.headerSize);
    std::memcpy(data.data(), &header, sizeof header);
    std::memcpy(data.data() + descriptionOffset, description.data(), description.size());
    file.write(0, data.data(), data.size());
}

bool SequenceWriter::fits(const Frame& f) const {
    return f.size == header.frameSize && f.width == static_cast<int>(header.width) && f.height == static_cast<int>(header.height) && f.stride == header.stride &&
           (f.format ? f.format->code : f.code) == header.pixelFormat;
}

void SequenceWriter::write(const Frame& f, const SequenceEntry& entry) {
    const uint64_t at = bytes();
    const size_t whole = f.size / block * block;
    if (whole) file.write(at, f.data, whole);
    if (f.size > whole) {
        std::memcpy(tail.data(), f.data + whole, f.size - whole);
        std::memset(tail.data() + (f.size - whole), 0, block - (f.size - whole));
        file.write(at + whole, tail.data(), block);
    }
    entries.push_back(entry);
}

void SequenceWriter::finish() {
    if (finished) return;
    finished = true;
    if (!entries.empty()) {
        std::vector<uint8_t> index(roundUp(entries.size() * sizeof(SequenceEntry)));
        std::memcpy(index.data(), entries.data(), entries.size() * sizeof(SequenceEntry));
        file.write(bytes(), index.data(), index.size());
    }
    header.indexOffset = bytes();
    header.frameCount = entries.size();
    writeHeader();
}

SequenceReader::SequenceReader(const std::filesystem::path& path) {
#ifdef _WIN32
    file.reset(_wfopen(path.c_str(), L"rb"));
#else
    file.reset(std::fopen(path.c_str(), "rb"));
#endif
    if (!file) throw FileError(show(path) + ": cannot be opened");
    const uint64_t length = std::filesystem::file_size(path);
    const auto bad = [&](const char* why) { return FileError(show(path) + ": " + why); };
    const SequenceHeader expected;
    if (length < block) throw bad("not a gtw_viewer sequence");
    readAt(0, &header, sizeof header);
    if (std::memcmp(header.magic, expected.magic, sizeof header.magic) != 0) throw bad("not a gtw_viewer sequence");
    if (header.version != expected.version) throw bad("written by a newer version of gtw_viewer");
    // Die Datei kann beschädigt sein, jede Angabe vor dem Verwenden prüfen.
    constexpr uint32_t maxSide = 1u << 20;
    if (header.headerSize < descriptionOffset || header.headerSize > length || header.descriptionSize > header.headerSize - descriptionOffset || header.frameSize == 0 ||
        header.slotSize < header.frameSize || header.slotSize > (uint64_t{1} << 40) || header.width == 0 || header.height == 0 || header.width > maxSide || header.height > maxSide)
        throw bad("damaged header");
    text.resize(header.descriptionSize);
    if (!text.empty()) readAt(descriptionOffset, text.data(), text.size());
    const uint64_t possible = (length - header.headerSize) / header.slotSize;
    complete = header.indexOffset != 0 && header.frameCount <= possible && header.indexOffset <= length && header.frameCount <= (length - header.indexOffset) / sizeof(SequenceEntry);
    entries.resize(static_cast<size_t>(complete ? header.frameCount : possible));
    if (complete && !entries.empty()) readAt(header.indexOffset, entries.data(), entries.size() * sizeof(SequenceEntry));
    if (!complete)
        for (size_t i = 0; i < entries.size(); ++i) entries[i].id = i;
}

void SequenceReader::readAt(uint64_t offset, void* data, size_t size) {
#ifdef _WIN32
    const bool found = _fseeki64(file.get(), static_cast<long long>(offset), SEEK_SET) == 0;
#else
    const bool found = fseeko(file.get(), static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
    if (!found || std::fread(data, 1, size, file.get()) != size) throw FileError("Sequence file cannot be read");
}

FramePtr SequenceReader::read(size_t index) {
    struct Held {
        Frame frame;
        std::unique_ptr<uint8_t[]> data;
    };
    auto held = std::make_shared<Held>();
    const auto size = static_cast<size_t>(header.frameSize);
    held->data = std::make_unique_for_overwrite<uint8_t[]>(size);
    readAt(header.headerSize + header.slotSize * index, held->data.get(), size);
    const SequenceEntry& e = entries.at(index);
    Frame& f = held->frame;
    f.data = held->data.get();
    f.size = size;
    f.width = static_cast<int>(header.width);
    f.height = static_cast<int>(header.height);
    f.stride = static_cast<size_t>(header.stride);
    f.code = header.pixelFormat;
    f.format = findPixelFormat(header.pixelFormat);
    f.id = e.id;
    f.timestamp = e.timestamp;
    f.lost = e.missing;
    f.incomplete = e.flags & 1;
    return FramePtr(held, &held->frame);
}

void writeTiff(const std::filesystem::path& path, const uint16_t* values, int width, int height, int channels, int bits, const std::string& description) {
    const int bytesPerValue = bits > 8 ? 2 : 1;
    const size_t count = static_cast<size_t>(width) * height * channels;
    const uint64_t dataSize = static_cast<uint64_t>(count) * bytesPerValue;
    if (dataSize > 0xF0000000u) throw FileError(show(path) + ": image too large for TIFF");

    std::vector<uint8_t> head;
    const auto put16 = [&](uint32_t v) {
        head.push_back(static_cast<uint8_t>(v));
        head.push_back(static_cast<uint8_t>(v >> 8));
    };
    const auto put32 = [&](uint32_t v) {
        put16(v & 0xFFFF);
        put16(v >> 16);
    };
    constexpr uint32_t entryCount = 12;
    constexpr uint32_t directory = 8;
    constexpr uint32_t extra = directory + 2 + entryCount * 12 + 4;  // Werte, die nicht in das Verzeichnis passen
    const uint32_t bitsAt = extra;
    const uint32_t maxAt = bitsAt + 6;
    const uint32_t textAt = maxAt + 6;
    const auto textSize = static_cast<uint32_t>(std::max<size_t>(4, description.size() + 1));
    const uint32_t dataAt = (textAt + textSize + 15) / 16 * 16;
    const uint32_t stored = bytesPerValue * 8;
    const uint32_t highest = (1u << bits) - 1;

    head.insert(head.end(), {'I', 'I', 42, 0});
    put32(directory);
    put16(entryCount);
    enum : uint32_t { ascii = 2, short16 = 3, long32 = 4 };
    const auto entry = [&](uint32_t tag, uint32_t type, uint32_t n, uint32_t value) {
        put16(tag);
        put16(type);
        put32(n);
        put32(value);
    };
    const auto c = static_cast<uint32_t>(channels);
    entry(256, long32, 1, static_cast<uint32_t>(width));
    entry(257, long32, 1, static_cast<uint32_t>(height));
    entry(258, short16, c, c == 1 ? stored : bitsAt);
    entry(259, short16, 1, 1);              // unkomprimiert
    entry(262, short16, 1, c == 1 ? 1 : 2); // 0 ist schwarz, oder RGB
    entry(270, ascii, textSize, textAt);
    entry(273, long32, 1, dataAt);
    entry(277, short16, 1, c);
    entry(278, long32, 1, static_cast<uint32_t>(height));
    entry(279, long32, 1, static_cast<uint32_t>(dataSize));
    entry(281, short16, c, c == 1 ? highest : maxAt);  // größter möglicher Wert
    entry(284, short16, 1, 1);
    put32(0);
    for (int i = 0; i < 3; ++i) put16(stored);
    for (int i = 0; i < 3; ++i) put16(highest);
    head.insert(head.end(), description.begin(), description.end());
    head.resize(dataAt, 0);

#ifdef _WIN32
    std::FILE* raw = _wfopen(path.c_str(), L"wb");
#else
    std::FILE* raw = std::fopen(path.c_str(), "wb");
#endif
    if (!raw) throw FileError(show(path) + ": cannot be created");
    bool ok = std::fwrite(head.data(), 1, head.size(), raw) == head.size();
    if (bytesPerValue == 2) {
        ok = ok && std::fwrite(values, 2, count, raw) == count;
    } else {
        std::vector<uint8_t> part(size_t{1} << 20);
        for (size_t done = 0; ok && done < count; done += part.size()) {
            const size_t n = std::min(part.size(), count - done);
            for (size_t i = 0; i < n; ++i) part[i] = static_cast<uint8_t>(values[done + i]);
            ok = std::fwrite(part.data(), 1, n, raw) == n;
        }
    }
    ok = std::fclose(raw) == 0 && ok;
    if (!ok) throw FileError(show(path) + ": cannot be written, disk full?");
}
