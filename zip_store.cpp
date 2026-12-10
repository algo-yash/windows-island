// zip_store.cpp — see zip_store.h. Format reference: PKWARE APPNOTE.TXT 6.3.
#include "zip_store.h"

#include <windows.h>

#include <cstdint>

#include "file_util.h"

namespace ZipStore {
namespace {

constexpr uint32_t kLocalSig = 0x04034b50;
constexpr uint32_t kCentralSig = 0x02014b50;
constexpr uint32_t kEndSig = 0x06054b50;
constexpr uint16_t kFlagUtf8 = 0x0800;
constexpr uint16_t kVersion = 20;
constexpr size_t kMaxEntries = 4096;

void Put16(std::string& s, uint16_t v) {
    s.push_back((char)(v & 0xff));
    s.push_back((char)(v >> 8));
}
void Put32(std::string& s, uint32_t v) {
    Put16(s, (uint16_t)(v & 0xffff));
    Put16(s, (uint16_t)(v >> 16));
}
uint16_t Get16(const std::string& s, size_t at) {
    return (uint16_t)((uint8_t)s[at] | ((uint8_t)s[at + 1] << 8));
}
uint32_t Get32(const std::string& s, size_t at) {
    return (uint32_t)Get16(s, at) | ((uint32_t)Get16(s, at + 2) << 16);
}

void DosTime(uint16_t* time, uint16_t* date) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    *time = (uint16_t)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    *date = (uint16_t)(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
}

}  // namespace

unsigned long Crc32(const std::string& data) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char ch : data) crc = table[(crc ^ ch) & 0xff] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

bool IsSafeEntryName(const std::string& name) {
    if (name.empty() || name.size() > 512) return false;
    if (name[0] == '/' || name.find('\\') != std::string::npos || name.find(':') != std::string::npos)
        return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    // Reject any ".." or "." path component and empty components ("a//b").
    size_t start = 0;
    while (start <= name.size()) {
        size_t slash = name.find('/', start);
        std::string part = name.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return true;
}

std::string Build(const std::vector<Entry>& entries) {
    std::string out, central;
    uint16_t t = 0, d = 0;
    DosTime(&t, &d);
    for (const Entry& e : entries) {
        const uint32_t crc = (uint32_t)Crc32(e.data);
        const uint32_t offset = (uint32_t)out.size();
        Put32(out, kLocalSig);
        Put16(out, kVersion);
        Put16(out, kFlagUtf8);
        Put16(out, 0);  // stored
        Put16(out, t);
        Put16(out, d);
        Put32(out, crc);
        Put32(out, (uint32_t)e.data.size());
        Put32(out, (uint32_t)e.data.size());
        Put16(out, (uint16_t)e.name.size());
        Put16(out, 0);
        out += e.name;
        out += e.data;

        Put32(central, kCentralSig);
        Put16(central, kVersion);
        Put16(central, kVersion);
        Put16(central, kFlagUtf8);
        Put16(central, 0);
        Put16(central, t);
        Put16(central, d);
        Put32(central, crc);
        Put32(central, (uint32_t)e.data.size());
        Put32(central, (uint32_t)e.data.size());
        Put16(central, (uint16_t)e.name.size());
        Put16(central, 0);  // extra
        Put16(central, 0);  // comment
        Put16(central, 0);  // disk
        Put16(central, 0);  // internal attrs
        Put32(central, 0);  // external attrs
        Put32(central, offset);
        central += e.name;
    }
    const uint32_t cdOffset = (uint32_t)out.size();
    out += central;
    Put32(out, kEndSig);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, (uint16_t)entries.size());
    Put16(out, (uint16_t)entries.size());
    Put32(out, (uint32_t)central.size());
    Put32(out, cdOffset);
    Put16(out, 0);
    return out;
}

bool Write(const std::wstring& path, const std::vector<Entry>& entries, std::wstring* err) {
    if (entries.size() > kMaxEntries) {
        if (err) *err = L"Too many archive entries.";
        return false;
    }
    for (const Entry& e : entries) {
        if (!IsSafeEntryName(e.name)) {
            if (err) *err = L"Unsafe archive entry name: " + FileUtil::Utf8ToWide(e.name);
            return false;
        }
    }
    return FileUtil::WriteAtomic(path, Build(entries), err);
}

bool Parse(const std::string& z, std::vector<Entry>* entries, std::wstring* err, size_t maxTotalBytes) {
    entries->clear();
    auto fail = [&](const wchar_t* msg) {
        if (err) *err = msg;
        entries->clear();
        return false;
    };
    if (z.size() < 22) return fail(L"Not a ZIP archive (too small).");
    // EOCD is 22 bytes plus up to 65535 bytes of comment.
    size_t eocd = std::string::npos;
    const size_t lowest = z.size() > 22 + 65535 ? z.size() - 22 - 65535 : 0;
    for (size_t i = z.size() - 22 + 1; i-- > lowest;) {
        if (Get32(z, i) == kEndSig) { eocd = i; break; }
    }
    if (eocd == std::string::npos) return fail(L"Not a ZIP archive (no end record).");
    const uint16_t count = Get16(z, eocd + 10);
    const uint32_t cdSize = Get32(z, eocd + 12);
    const uint32_t cdOffset = Get32(z, eocd + 16);
    if (count == 0xFFFF || cdOffset == 0xFFFFFFFFu) return fail(L"ZIP64 archives are not supported.");
    if (count > kMaxEntries) return fail(L"Archive has too many entries.");
    if ((uint64_t)cdOffset + cdSize > eocd) return fail(L"Archive central directory is corrupt.");

    size_t p = cdOffset, total = 0;
    for (uint16_t i = 0; i < count; ++i) {
        if (p + 46 > eocd || Get32(z, p) != kCentralSig) return fail(L"Archive central directory is corrupt.");
        const uint16_t flags = Get16(z, p + 8);
        const uint16_t method = Get16(z, p + 10);
        const uint32_t crc = Get32(z, p + 16);
        const uint32_t csize = Get32(z, p + 20);
        const uint32_t usize = Get32(z, p + 24);
        const uint16_t nameLen = Get16(z, p + 28);
        const uint16_t extraLen = Get16(z, p + 30);
        const uint16_t commentLen = Get16(z, p + 32);
        const uint32_t localOff = Get32(z, p + 42);
        if (p + 46 + nameLen > eocd) return fail(L"Archive central directory is corrupt.");
        std::string name = z.substr(p + 46, nameLen);
        p += 46 + (size_t)nameLen + extraLen + commentLen;

        if (!name.empty() && name.back() == '/') continue;  // directory entry
        if (flags & 0x0001) return fail(L"Encrypted archives are not supported.");
        if (method != 0 || csize != usize)
            return fail(L"Archive entries are compressed. Only backups exported by Dynamic Island can be imported.");
        if (!IsSafeEntryName(name)) return fail(L"Archive contains an unsafe file name.");
        total += usize;
        if (total > maxTotalBytes) return fail(L"Archive content is too large.");
        if ((uint64_t)localOff + 30 > cdOffset || Get32(z, localOff) != kLocalSig)
            return fail(L"Archive local header is corrupt.");
        const size_t dataAt = (size_t)localOff + 30 + Get16(z, localOff + 26) + Get16(z, localOff + 28);
        if ((uint64_t)dataAt + usize > cdOffset) return fail(L"Archive entry data is truncated.");
        Entry e{std::move(name), z.substr(dataAt, usize)};
        if ((uint32_t)Crc32(e.data) != crc) return fail(L"Archive entry failed its CRC check (file is corrupt).");
        entries->push_back(std::move(e));
    }
    return true;
}

bool Read(const std::wstring& path, std::vector<Entry>* entries, std::wstring* err, size_t maxTotalBytes) {
    std::string bytes;
    if (!FileUtil::ReadAll(path, &bytes, maxTotalBytes + 1024 * 1024, err)) return false;
    return Parse(bytes, entries, err, maxTotalBytes);
}

}  // namespace ZipStore
