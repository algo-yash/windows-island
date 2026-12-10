// zip_store.h — minimal ZIP reader/writer for settings backups and diagnostics.
//
// Writes "stored" (uncompressed) entries only, which every unzip tool and
// Windows Explorer can open. The reader accepts stored entries only and
// rejects anything else (compressed, encrypted, ZIP64, unsafe names), so a
// tampered or re-compressed archive fails with a clear message instead of
// being half-read. No external dependency.
#pragma once

#include <string>
#include <vector>

namespace ZipStore {

struct Entry {
    std::string name;  // UTF-8, forward slashes, relative ("settings.ini", "filetray/x/items.dat")
    std::string data;
};

bool IsSafeEntryName(const std::string& name);
unsigned long Crc32(const std::string& data);

// Builds the archive in memory and writes it atomically.
bool Write(const std::wstring& path, const std::vector<Entry>& entries, std::wstring* err);

// Parses an archive already in memory / on disk. maxTotalBytes caps the sum of entry sizes.
bool Parse(const std::string& archive, std::vector<Entry>* entries, std::wstring* err,
           size_t maxTotalBytes = 16u * 1024 * 1024);
bool Read(const std::wstring& path, std::vector<Entry>* entries, std::wstring* err,
          size_t maxTotalBytes = 16u * 1024 * 1024);

std::string Build(const std::vector<Entry>& entries);  // exposed for tests

}  // namespace ZipStore
