#pragma once

// Paths as UTF-8, atomic file writes, the program folder, and the data-folder pointer file.

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace burndot {

// UTF-8 text for a path and back. Use these wherever a path becomes or comes from a std::string:
// on Windows path::string() and path(std::string) use the ANSI code page and can throw.
// Neither function throws for any input.
std::string path_to_utf8(const std::filesystem::path& path);
std::filesystem::path path_from_utf8(std::string_view text);

// Replaces file with data: writes a temp file beside it (file + ".<pid>.<n>.tmp", unique per call so
// concurrent writers never share one), flushes it to disk, then renames it over file. A crash leaves
// the old or the new content, never a truncated file. On failure the old file is untouched, the temp
// file is removed, and error holds a short reason.
bool write_file_atomic(const std::filesystem::path& file, std::string_view data, std::string& error);

// Runs body while holding an exclusive lock on lock_file (created if missing, never deleted), so that
// read-modify-write cycles on one file from several processes or threads take turns. The operating
// system drops the lock when its holder exits, so a crash leaves no stale lock. If the lock cannot be
// opened or taken within about two seconds, body runs anyway. Returns what body returns.
bool with_file_lock(const std::filesystem::path& lock_file, const std::function<bool()>& body);

std::filesystem::path executable_path();
std::filesystem::path portable_data_dir();
// Name of the per-session mutex that keeps one burndot.exe running per program folder. Copies in
// different folders have their own burndot-home.txt and data folder, so they may run side by side.
// The folder is compared without regard to ASCII case, slash direction or a trailing slash.
std::string single_instance_name(const std::filesystem::path& program_dir);
// Reads the pointer file beside the executable. Missing file yields empty. Never creates it.
std::filesystem::path read_saved_data_dir();
// Writes the pointer file beside the executable. This is an explicit user choice.
bool write_saved_data_dir(const std::filesystem::path& dir, std::string& error);

}  // namespace burndot
