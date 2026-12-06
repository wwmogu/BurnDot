#include "hidden_process.hpp"

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

#include <windows.h>

namespace ui {

namespace {

constexpr std::size_t kMaxOutput = 512 * 1024;

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE value) : h(value) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset(HANDLE value = nullptr) {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = value;
    }
};

void drain(HANDLE pipe, std::string& into, std::mutex& lock) {
    char buffer[4096];
    DWORD read = 0;
    while (ReadFile(pipe, buffer, sizeof buffer, &read, nullptr) && read > 0) {
        std::lock_guard<std::mutex> guard(lock);
        if (into.size() < kMaxOutput) into.append(buffer, std::min<std::size_t>(read, kMaxOutput - into.size()));
    }
}

bool same_name(const std::wstring& entry, const std::wstring& variable) {
    const auto equals = variable.find(L'=');
    if (equals == std::wstring::npos) return false;
    return entry.size() > equals && entry[equals] == L'=' && _wcsnicmp(entry.c_str(), variable.c_str(), equals) == 0;
}

// The current environment with `extra` set over it.
std::wstring environment_block(const std::vector<std::wstring>& extra) {
    std::wstring block;
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = env; *entry; entry += std::wcslen(entry) + 1) {
            const std::wstring text(entry);
            if (std::any_of(extra.begin(), extra.end(), [&](const std::wstring& v) { return same_name(text, v); }))
                continue;
            block.append(text);
            block.push_back(L'\0');
        }
        FreeEnvironmentStringsW(env);
    }
    for (const auto& variable : extra) {
        block.append(variable);
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

bool is_cmd(const std::wstring& program) {
    return program.size() > 4 && _wcsicmp(program.c_str() + program.size() - 4, L".cmd") == 0;
}

}  // namespace

std::wstring find_on_path(const wchar_t* name) {
    // Only the folders on PATH, like `where`: with no search path SearchPathW would also look in
    // BurnDot's own folder and the current folder first, where a stray copy could stand in.
    std::wstring folders(32768, L'\0');
    const DWORD size = GetEnvironmentVariableW(L"PATH", folders.data(), static_cast<DWORD>(folders.size()));
    if (size == 0 || size >= folders.size()) return {};
    folders.resize(size);
    wchar_t path[MAX_PATH * 4];
    const DWORD length =
        SearchPathW(folders.c_str(), name, nullptr, static_cast<DWORD>(std::size(path)), path, nullptr);
    if (length == 0 || length >= std::size(path)) return {};
    return path;
}

HiddenRun run_hidden(const HiddenRunOptions& options) {
    HiddenRun result;
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE in_read = nullptr, in_write = nullptr, out_read = nullptr, out_write = nullptr, err_read = nullptr,
           err_write = nullptr;
    if (!CreatePipe(&in_read, &in_write, &inherit, 64 * 1024)) return result;
    Handle in_r(in_read), in_w(in_write);
    if (!CreatePipe(&out_read, &out_write, &inherit, 0)) return result;
    Handle out_r(out_read), out_w(out_write);
    if (!CreatePipe(&err_read, &err_write, &inherit, 0)) return result;
    Handle err_r(err_read), err_w(err_write);
    SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);

    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.h) return result;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits)) return result;

    // Only the three pipe ends are inherited, nothing else BurnDot has open.
    HANDLE inherited[3] = {in_read, out_write, err_write};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<unsigned char> attribute_memory(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_memory.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) return result;
    struct AttributeGuard {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~AttributeGuard() { DeleteProcThreadAttributeList(list); }
    } attribute_guard{attributes};
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof inherited,
                                   nullptr, nullptr))
        return result;

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = in_read;
    startup.StartupInfo.hStdOutput = out_write;
    startup.StartupInfo.hStdError = err_write;
    startup.lpAttributeList = attributes;
    // An npm-installed tool is a .cmd shim, which only cmd.exe can start. The command line is fixed text
    // and the path BurnDot found; nothing typed by anyone goes into it.
    std::wstring application = options.program;
    std::wstring command = L"\"" + options.program + L"\" " + options.arguments;
    if (is_cmd(options.program)) {
        wchar_t system[MAX_PATH];
        const UINT length = GetSystemDirectoryW(system, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return result;
        application = std::wstring(system) + L"\\cmd.exe";
        command = L"cmd.exe /d /s /c \"" + command + L"\"";
    }
    std::wstring environment = environment_block(options.environment);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(application.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT |
                            EXTENDED_STARTUPINFO_PRESENT,
                        environment.data(), options.directory.empty() ? nullptr : options.directory.c_str(),
                        &startup.StartupInfo, &process))
        return result;
    Handle process_handle(process.hProcess), thread_handle(process.hThread);
    if (!AssignProcessToJobObject(job.h, process.hProcess)) {
        TerminateProcess(process.hProcess, 1);
        return result;
    }
    ResumeThread(process.hThread);
    result.started = true;
    // The child has its own copies of these ends; closing ours lets the readers see the end of output.
    in_r.reset();
    out_w.reset();
    err_w.reset();
    if (!options.input.empty()) {
        DWORD written = 0;
        WriteFile(in_write, options.input.data(), static_cast<DWORD>(options.input.size()), &written, nullptr);
    }
    if (!options.keep_stdin_open) in_w.reset();
    std::mutex lock;
    std::thread err_reader([&] { drain(err_read, result.err, lock); });
    std::thread out_reader([&] { drain(out_read, result.out, lock); });
    const ULONGLONG deadline = GetTickCount64() + options.timeout_ms;
    for (;;) {
        if (WaitForSingleObject(process.hProcess, 100) == WAIT_OBJECT_0) {
            result.finished = true;
            break;
        }
        if (options.done) {
            std::string so_far;
            {
                std::lock_guard<std::mutex> guard(lock);
                so_far = result.out;
            }
            if (options.done(so_far)) {
                result.finished = true;
                break;
            }
        }
        if ((options.stop && options.stop->load()) || GetTickCount64() >= deadline) break;
    }
    // Ends the program if it still runs, and anything it started, so the pipes close.
    TerminateJobObject(job.h, 1);
    in_w.reset();
    out_reader.join();
    err_reader.join();
    return result;
}

}  // namespace ui
