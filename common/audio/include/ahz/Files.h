// Small file helpers for engines and desktop tools (no std::filesystem: not in every SSP toolchain;
// the SSP-side UI may keep using JUCE's File). Never on the audio thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ahz {

// mkdir -p; true when dir exists (as a folder) afterwards.
bool makeDirs(const std::string& dir);

// Copies a file's bytes (overwrites to).
bool copyFile(const std::string& from, const std::string& to);

// The names in dir, sorted, without hidden ones (".", "..", ".DS_Store", macOS "._" files).
std::vector<std::string> listDir(const std::string& dir);

bool isDirectory(const std::string& path);
bool isFile(const std::string& path);
int64_t fileSize(const std::string& path);  // -1 when missing

// "a/b/c.wav" -> "c.wav"; trailing slashes ignored
std::string baseName(const std::string& path);

}  // namespace ahz
