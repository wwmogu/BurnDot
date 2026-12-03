#include "burndot/skin_store.hpp"

#include "burndot/i18n.hpp"
#include "burndot/skin.hpp"
#include "burndot/skin_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace burndot {
namespace {

constexpr std::string_view kSkinsFolder = "skins";
constexpr std::string_view kSkinFileName = "skin.json";

SkinLoadResult store_failure(SkinStoreError error, std::string path) {
    SkinLoadResult result;
    result.error.store = error;
    result.error.path = std::move(path);
    return result;
}

#if defined(_WIN32)

// Owns a Win32 handle.
class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE handle) : handle_(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }
    HANDLE get() const { return handle_; }
    void reset(HANDLE handle) {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = handle;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

// An absolute path with the \\?\ prefix, so that no MAX_PATH limit applies and no part of it is read
// as a DOS device name.
std::wstring api_path(const std::filesystem::path& path) {
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    if (error) return {};
    std::wstring text = absolute.lexically_normal().make_preferred().native();
    while (text.size() > 3 && text.back() == L'\\') text.pop_back();
    if (text.rfind(L"\\\\?\\", 0) == 0) return text;
    if (text.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + text.substr(2);
    return L"\\\\?\\" + text;
}

std::wstring widen_ascii(std::string_view text) { return std::wstring(text.begin(), text.end()); }

// The object's path as the file system resolved it, without a trailing backslash. NT volume names
// work for every volume, mounted with a drive letter or not.
bool final_path(HANDLE handle, std::wstring& out) {
    constexpr DWORD kFlags = FILE_NAME_NORMALIZED | VOLUME_NAME_NT;
    const DWORD size = GetFinalPathNameByHandleW(handle, nullptr, 0, kFlags);
    if (size == 0) return false;
    std::wstring text(size, L'\0');
    const DWORD got = GetFinalPathNameByHandleW(handle, text.data(), size, kFlags);
    if (got == 0 || got >= size) return false;
    text.resize(got);
    while (!text.empty() && text.back() == L'\\') text.pop_back();
    out = std::move(text);
    return true;
}

bool same_ignoring_case(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                                        static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// Whether `child` is `parent` + '\' + `name`. The skin id must match exactly (ids are lower case, and a
// folder "Coal" is not the skin "coal"); "skins" and "skin.json" match in any case, as Windows opens them.
bool is_child(std::wstring_view parent, std::wstring_view child, std::wstring_view name, bool exact_name) {
    if (child.size() != parent.size() + 1 + name.size() || child[parent.size()] != L'\\') return false;
    if (!same_ignoring_case(child.substr(0, parent.size()), parent)) return false;
    const auto tail = child.substr(parent.size() + 1);
    return exact_name ? tail == name : same_ignoring_case(tail, name);
}

enum class Kind { Directory, File };

// Opens one path component. `follow` is only for the data folder itself. Without it the open does not
// follow a reparse point at the last component (FILE_FLAG_OPEN_REPARSE_POINT), and the attributes read
// from the handle refuse one. No FILE_SHARE_DELETE: while the handle is open, the object cannot be
// renamed, moved or deleted, so a path through it keeps naming the same objects.
SkinStoreError open_component(const std::wstring& path, Kind kind, bool follow, Handle& out) {
    const DWORD access =
        kind == Kind::Directory ? FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | SYNCHRONIZE : GENERIC_READ;
    // Backup semantics lets a directory be opened at all, so that a skin.json that is a directory is
    // reported as such. It grants nothing unless the process has enabled the backup privilege.
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
    if (!follow) flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    HANDLE handle =
        CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, flags, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND || code == ERROR_INVALID_NAME)
            return SkinStoreError::NotFound;
        if (code == ERROR_DIRECTORY) return SkinStoreError::NotADirectory;
        return SkinStoreError::ReadFailed;
    }
    out.reset(handle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) return SkinStoreError::ReadFailed;
    if (!follow && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return SkinStoreError::Link;
    const bool directory = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (kind == Kind::Directory && !directory) return SkinStoreError::NotADirectory;
    if (kind == Kind::File) {
        if (directory || GetFileType(handle) != FILE_TYPE_DISK) return SkinStoreError::NotARegularFile;
        if (info.nNumberOfLinks != 1) return SkinStoreError::HardLinked;
    }
    return SkinStoreError::None;
}

// The data folder and its skins folder, open and checked. `skins_path` is the \\?\ path of skins.
struct SkinsFolder {
    Handle data;
    Handle skins;
    std::wstring skins_path;
    std::wstring skins_final;
};

SkinStoreError open_skins(const std::filesystem::path& data_dir, SkinsFolder& folder) {
    const std::wstring data_path = api_path(data_dir);
    if (data_path.empty()) return SkinStoreError::NotFound;
    if (const auto error = open_component(data_path, Kind::Directory, true, folder.data); error != SkinStoreError::None)
        return error == SkinStoreError::ReadFailed ? error : SkinStoreError::NotFound;
    folder.skins_path = data_path + L"\\" + widen_ascii(kSkinsFolder);
    if (const auto error = open_component(folder.skins_path, Kind::Directory, false, folder.skins);
        error != SkinStoreError::None)
        return error;
    std::wstring data_final;
    if (!final_path(folder.data.get(), data_final) || !final_path(folder.skins.get(), folder.skins_final))
        return SkinStoreError::ReadFailed;
    if (!is_child(data_final, folder.skins_final, widen_ascii(kSkinsFolder), false))
        return SkinStoreError::OutsideDataFolder;
    return SkinStoreError::None;
}

#else

// Owns a file descriptor.
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : fd_(fd) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() {
        if (fd_ >= 0) ::close(fd_);
    }
    int get() const { return fd_; }
    int release() { return std::exchange(fd_, -1); }
    void reset(int fd) {
        if (fd_ >= 0) ::close(fd_);
        fd_ = fd;
    }

private:
    int fd_ = -1;
};

// Classifies a failed openat of `name` in `parent` without following a link.
SkinStoreError open_error(int parent, const char* name, int code) {
    if (code == ENOENT) return SkinStoreError::NotFound;
    if (code == ELOOP) return SkinStoreError::Link;
    struct stat info{};
    if (fstatat(parent, name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(info.st_mode)) return SkinStoreError::Link;
    if (code == ENOTDIR) return SkinStoreError::NotADirectory;
    return SkinStoreError::ReadFailed;
}

// Opens the directory `name` in `parent`, refusing a symlink at that name (O_NOFOLLOW) and anything
// that is not a directory.
SkinStoreError open_directory_at(int parent, const char* name, Fd& out) {
    const int fd = ::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return open_error(parent, name, errno);
    out.reset(fd);
    struct stat info{};
    if (::fstat(fd, &info) != 0) return SkinStoreError::ReadFailed;
    if (!S_ISDIR(info.st_mode)) return SkinStoreError::NotADirectory;
    return SkinStoreError::None;
}

SkinStoreError open_skins(const std::filesystem::path& data_dir, Fd& data, Fd& skins) {
    const int fd = ::open(data_dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return errno == EACCES ? SkinStoreError::ReadFailed : SkinStoreError::NotFound;
    data.reset(fd);
    const std::string name(kSkinsFolder);
    return open_directory_at(data.get(), name.c_str(), skins);
}

#endif

std::string replace_all(std::string text, std::string_view key, std::string_view value) {
    for (std::size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + value.size()))
        text.replace(at, key.size(), value);
    return text;
}

// A ratio as "4.5" or "3": at most two decimals, no trailing zeros. `cut` drops the third decimal on,
// so 4.499 reads 4.49, never 4.5.
std::string ratio_text(double value, bool cut) {
    const double shown = cut ? std::floor(value * 100.0 + 1e-9) / 100.0 : value;
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.2f", shown);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

const char* parse_error_string_id(const SkinParseError& error) {
    switch (error.code) {
        case SkinErrorCode::TooLarge:
            return "skinErrTooLarge";
        case SkinErrorCode::InvalidUtf8:
            return error.field.empty() ? "skinErrUtf8" : "skinErrUtf8Field";
        case SkinErrorCode::Syntax:
            return "skinErrSyntax";
        case SkinErrorCode::TrailingContent:
            return "skinErrTrailing";
        case SkinErrorCode::Comment:
            return "skinErrComment";
        case SkinErrorCode::NonFiniteNumber:
            return "skinErrNumber";
        case SkinErrorCode::NotAnObject:
            return "skinErrNotObject";
        case SkinErrorCode::TooDeep:
            return "skinErrTooDeep";
        case SkinErrorCode::DuplicateKey:
            return "skinErrDuplicate";
        case SkinErrorCode::WrongType:
            return "skinErrType";
        case SkinErrorCode::MissingFormat:
            return "skinErrNoFormat";
        case SkinErrorCode::UnknownFormat:
            return "skinErrFormat";
        case SkinErrorCode::UnknownStyle:
            return "skinErrStyle";
        case SkinErrorCode::BadColor:
            return "skinErrColor";
        case SkinErrorCode::OutOfRange:
            return "skinErrRange";
        case SkinErrorCode::BadMaskSize:
            return "skinErrMaskSize";
        case SkinErrorCode::BadMaskCell:
            return "skinErrMaskCell";
        case SkinErrorCode::MaskLineBreak:
            return "skinErrMaskBreak";
        case SkinErrorCode::EmptyMask:
            return "skinErrMaskEmpty";
        case SkinErrorCode::BadName:
            return "skinErrName";
        case SkinErrorCode::LowContrast:
            return "skinErrContrast";
    }
    return "skinErrSyntax";
}

const char* store_error_string_id(SkinStoreError error) {
    switch (error) {
        case SkinStoreError::NoDataFolder:
            return "skinErrNoFolder";
        case SkinStoreError::BadId:
            return "skinErrBadId";
        case SkinStoreError::NotFound:
            return "skinErrNotFound";
        case SkinStoreError::NotADirectory:
            return "skinErrNotFolder";
        case SkinStoreError::NotARegularFile:
            return "skinErrNotFile";
        case SkinStoreError::Link:
            return "skinErrLink";
        case SkinStoreError::HardLinked:
            return "skinErrHardLink";
        case SkinStoreError::TooLarge:
            return "skinErrTooLarge";
        case SkinStoreError::OutsideDataFolder:
            return "skinErrOutside";
        case SkinStoreError::None:
        case SkinStoreError::ReadFailed:
        case SkinStoreError::Parse:
            break;
    }
    return "skinErrRead";
}

}  // namespace

std::vector<std::string> list_local_skins(const std::filesystem::path& data_dir) {
    std::vector<std::string> ids;
    if (data_dir.empty()) return ids;
    std::size_t seen = 0;
    const auto consider = [&](std::string_view name, bool directory) {
        if (directory && valid_local_skin_id(name)) ids.emplace_back(name);
    };
#if defined(_WIN32)
    SkinsFolder folder;
    if (open_skins(data_dir, folder) != SkinStoreError::None) return ids;
    // Lists the directory through the handle that was checked, not through its path again.
    std::vector<std::uint64_t> buffer(8192);  // 64 KiB, 8-byte aligned
    const DWORD bytes = static_cast<DWORD>(buffer.size() * sizeof(std::uint64_t));
    FILE_INFO_BY_HANDLE_CLASS info_class = FileFullDirectoryRestartInfo;
    bool more = true;
    while (more && GetFileInformationByHandleEx(folder.skins.get(), info_class, buffer.data(), bytes)) {
        info_class = FileFullDirectoryInfo;
        const auto* at = reinterpret_cast<const unsigned char*>(buffer.data());
        for (;;) {
            const auto* entry = reinterpret_cast<const FILE_FULL_DIR_INFO*>(at);
            const std::wstring_view wide(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
            if (wide != L"." && wide != L"..") {
                if (++seen > kLocalSkinMaxEntries) {
                    more = false;
                    break;
                }
                // Ids are ASCII; a name with any other character is skipped.
                std::string name;
                bool ascii = true;
                for (const wchar_t c : wide) {
                    if (c > 0x7F) ascii = false;
                    name.push_back(static_cast<char>(c & 0x7F));
                }
                const DWORD attributes = entry->FileAttributes;
                const bool directory =
                    (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
                if (ascii) consider(name, directory);
            }
            if (entry->NextEntryOffset == 0) break;
            at += entry->NextEntryOffset;
        }
    }
#else
    Fd data, skins;
    if (open_skins(data_dir, data, skins) != SkinStoreError::None) return ids;
    DIR* directory = ::fdopendir(skins.get());
    if (!directory) return ids;
    skins.release();  // closedir closes it
    while (const dirent* entry = ::readdir(directory)) {
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") continue;
        if (++seen > kLocalSkinMaxEntries) break;
        struct stat info{};
        const bool is_directory =
            ::fstatat(::dirfd(directory), entry->d_name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(info.st_mode);
        consider(name, is_directory);
    }
    ::closedir(directory);
#endif
    std::sort(ids.begin(), ids.end());
    return ids;
}

SkinLoadResult load_local_skin(const std::filesystem::path& data_dir, std::string_view id) {
    if (!valid_local_skin_id(id)) return store_failure(SkinStoreError::BadId, {});
    if (data_dir.empty()) return store_failure(SkinStoreError::NoDataFolder, {});
    const std::string skins_rel(kSkinsFolder);
    const std::string folder_rel = skins_rel + "/" + std::string(id);
    const std::string file_rel = folder_rel + "/" + std::string(kSkinFileName);
    std::string text;
#if defined(_WIN32)
    SkinsFolder skins;
    if (const auto error = open_skins(data_dir, skins); error != SkinStoreError::None)
        return store_failure(error, skins_rel);
    const std::wstring wide_id = widen_ascii(id);
    const std::wstring folder_path = skins.skins_path + L"\\" + wide_id;
    Handle folder;
    if (const auto error = open_component(folder_path, Kind::Directory, false, folder); error != SkinStoreError::None)
        return store_failure(error, folder_rel);
    std::wstring folder_final;
    if (!final_path(folder.get(), folder_final)) return store_failure(SkinStoreError::ReadFailed, folder_rel);
    if (!is_child(skins.skins_final, folder_final, wide_id, true))
        return store_failure(SkinStoreError::OutsideDataFolder, folder_rel);
    const std::wstring file_name = widen_ascii(kSkinFileName);
    Handle file;
    if (const auto error = open_component(folder_path + L"\\" + file_name, Kind::File, false, file);
        error != SkinStoreError::None)
        return store_failure(error, file_rel);
    std::wstring file_final;
    if (!final_path(file.get(), file_final)) return store_failure(SkinStoreError::ReadFailed, file_rel);
    if (!is_child(folder_final, file_final, file_name, false))
        return store_failure(SkinStoreError::OutsideDataFolder, file_rel);
    text.resize(kSkinFileMaxBytes + 1);
    std::size_t got = 0;
    while (got < text.size()) {
        DWORD count = 0;
        if (!ReadFile(file.get(), text.data() + got, static_cast<DWORD>(text.size() - got), &count, nullptr))
            return store_failure(SkinStoreError::ReadFailed, file_rel);
        if (count == 0) break;
        got += count;
    }
    text.resize(got);
#else
    Fd data, skins;
    if (const auto error = open_skins(data_dir, data, skins); error != SkinStoreError::None)
        return store_failure(error, skins_rel);
    const std::string id_text(id);
    Fd folder;
    if (const auto error = open_directory_at(skins.get(), id_text.c_str(), folder); error != SkinStoreError::None)
        return store_failure(error, folder_rel);
    const std::string file_name(kSkinFileName);
    // O_NONBLOCK: opening a FIFO must not wait for a writer; it is refused below as not a regular file.
    const int fd = ::openat(folder.get(), file_name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) return store_failure(open_error(folder.get(), file_name.c_str(), errno), file_rel);
    Fd file(fd);
    struct stat info{};
    if (::fstat(fd, &info) != 0) return store_failure(SkinStoreError::ReadFailed, file_rel);
    if (!S_ISREG(info.st_mode)) return store_failure(SkinStoreError::NotARegularFile, file_rel);
    if (info.st_nlink != 1) return store_failure(SkinStoreError::HardLinked, file_rel);
    text.resize(kSkinFileMaxBytes + 1);
    std::size_t got = 0;
    while (got < text.size()) {
        const ssize_t count = ::read(fd, text.data() + got, text.size() - got);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return store_failure(SkinStoreError::ReadFailed, file_rel);
        if (count == 0) break;
        got += static_cast<std::size_t>(count);
    }
    text.resize(got);
#endif
    if (text.size() > kSkinFileMaxBytes) return store_failure(SkinStoreError::TooLarge, file_rel);
    auto parsed = parse_skin_json(text);
    SkinLoadResult result;
    if (parsed.ok()) {
        result.skin = std::move(parsed.skin);
        return result;
    }
    result.error.store = SkinStoreError::Parse;
    result.error.path = file_rel;
    result.error.parse = std::move(parsed.error);
    return result;
}

std::string skin_load_error_text(std::string_view language, std::string_view id, const SkinLoadError& error) {
    const bool parse = error.store == SkinStoreError::Parse;
    const auto& p = error.parse;
    std::string reason = tr(language, parse ? parse_error_string_id(p) : store_error_string_id(error.store));
    reason = replace_all(std::move(reason), "{path}", error.path);
    reason = replace_all(std::move(reason), "{offset}", std::to_string(p.offset));
    reason = replace_all(std::move(reason), "{min}", std::to_string(p.min));
    reason = replace_all(std::move(reason), "{max}", std::to_string(p.max));
    reason = replace_all(std::move(reason), "{other}", p.other_field);
    reason = replace_all(std::move(reason), "{required}", ratio_text(p.required, false));
    reason = replace_all(std::move(reason), "{measured}", ratio_text(p.measured, true));
    reason = replace_all(std::move(reason), "{depth}", std::to_string(kSkinFileMaxDepth));
    reason = replace_all(std::move(reason), "{kib}", std::to_string(kSkinFileMaxBytes / 1024));
    // The field last: it comes from the file and may hold text such as "{path}".
    reason = replace_all(std::move(reason), "{field}", p.field);
    std::string line = replace_all(tr(language, "skinNotLoaded"), "{id}", id);
    return replace_all(std::move(line), "{reason}", reason);
}

}  // namespace burndot
