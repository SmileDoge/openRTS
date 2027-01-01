// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The trainer's own server (local_server.hpp).

#include "local_server.hpp"

#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace openrts::arm {

namespace fs = std::filesystem;
using ui::tr;
using ui::trf;

void PipedOutput::take(const std::string_view bytes) {
    for (const char c : bytes) {
        if (c == '\n') line(std::exchange(rest_, {}));
        else if (c != '\r') rest_ += c;
    }
}

void PipedOutput::line(const std::string& text) {
    if (text.starts_with("port: ") && !port_) {
        std::uint16_t number = 0;
        if (std::from_chars(text.data() + 6, text.data() + text.size(), number).ec == std::errc()) port_ = number;
    } else if (text.starts_with("> ") && !answer_) {
        answer_.emplace();
    } else if (text == "<" && answer_) {
        answers_.push_back(*std::exchange(answer_, std::nullopt));
    } else if (answer_) {
        *answer_ += (answer_->empty() ? "" : "\n") + text;
    } else if (!port_ && !text.empty()) {
        // It speaks this program's language: both read it from the same settings.
        if (const std::string_view mark = tr("error: "); text.starts_with(mark)) error_ = text.substr(mark.size());
        last_ = text;
    }
}

std::string command_line(const std::vector<std::string>& arguments) {
    std::string out;
    for (const auto& a : arguments) {
        if (!out.empty()) out += ' ';
        out += '"';
        std::size_t slashes = 0; // right before this place: a quote after them makes each of them count twice
        for (const char c : a) {
            if (c == '"') out.append(slashes + 1, '\\');
            slashes = c == '\\' ? slashes + 1 : 0;
            out += c;
        }
        out.append(slashes, '\\');
        out += '"';
    }
    return out;
}

fs::path server_program(const fs::path& beside) {
    std::error_code none;
    for (const auto& file : {beside / "openrts-server.exe", beside.parent_path().parent_path() / "server" / beside.filename() / "openrts-server.exe"})
        if (fs::is_regular_file(file, none)) return file;
    return {};
}

#ifdef _WIN32

namespace {

std::wstring wide(const std::string& text) {
    std::wstring out(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), static_cast<int>(out.size()));
    return out;
}

std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(const HANDLE h) : value(h) {}
    ~Handle() { close(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void close() {
        if (value) CloseHandle(std::exchange(value, nullptr));
    }
};

constexpr DWORD stop_wait = 3000; // ms: a server told to stop closes its files and sockets in well under one
constexpr std::size_t logs_kept = 10;

void drop_old_logs(const fs::path& folder) {
    std::error_code ignored;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (const auto& file : fs::directory_iterator(folder, ignored)) files.emplace_back(file.last_write_time(ignored), file.path());
    std::sort(files.begin(), files.end(), std::greater<>());
    for (std::size_t i = logs_kept; i < files.size(); ++i) fs::remove(files[i].second, ignored);
}

} // namespace

struct LocalServer::Impl {
    Handle folder;  // the data folder's lock: no other server of a console has it
    Handle job, process, input, output;
    DWORD id = 0;
    std::thread reader;
    std::mutex mutex;
    PipedOutput said;  // under the mutex
    bool ended = false; // its output has: it is gone

    void read() {
        std::array<char, 4096> bytes{};
        DWORD got = 0;
        while (ReadFile(output.value, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) && got > 0) {
            const std::lock_guard lock(mutex);
            said.take({bytes.data(), got});
        }
        const std::lock_guard lock(mutex);
        ended = true;
    }

    bool start(const std::vector<std::string>& arguments) {
        SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
        Handle its_input, its_output;
        if (!CreatePipe(&its_input.value, &input.value, &inherited, 0) || !CreatePipe(&output.value, &its_output.value, &inherited, 0)) return false;
        SetHandleInformation(input.value, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(output.value, HANDLE_FLAG_INHERIT, 0);
        job.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof limits)) return false;
        // Its own ends of the pipes and no other handle of this program go to it.
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> room(size);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof startup;
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = its_input.value;
        startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = its_output.value;
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
        std::array<HANDLE, 2> handles{its_input.value, its_output.value};
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) ||
            !UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof handles, nullptr, nullptr))
            return false;
        auto line = wide(command_line(arguments));
        PROCESS_INFORMATION info{};
        // Begun only once it is in the job: this program killed meanwhile leaves nothing behind but that.
        const BOOL made = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &info);
        const auto error = GetLastError();
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        SetLastError(error);
        if (!made) return false;
        process.value = info.hProcess;
        id = info.dwProcessId;
        const Handle first(info.hThread);
        if (!AssignProcessToJobObject(job.value, process.value)) {
            const auto why = GetLastError();
            TerminateProcess(process.value, 1);
            SetLastError(why);
            return false;
        }
        ResumeThread(first.value);
        reader = std::thread([this] { read(); });
        return true;
    }

    ~Impl() {
        job.close(); // what still runs ends here
        if (reader.joinable()) reader.join();
    }
};

LocalServer::LocalServer(const fs::path& program, const fs::path& root, const std::string& route, const fs::path& data) : impl_(std::make_unique<Impl>()) {
    const auto fail = [&](std::string why) {
        state_ = State::failed;
        error_ = std::move(why);
    };
    if (program.empty()) {
        fail(tr("there is no openrts-server.exe beside this program: the hump needs it"));
        return;
    }
    fs::path folder;
    std::error_code ignored;
    for (int n = 1; n <= 64 && !impl_->folder.value; ++n) {
        folder = data;
        if (n > 1) folder += "-" + std::to_string(n);
        fs::create_directories(folder, ignored);
        const auto lock = CreateFileW((folder / "in-use").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (lock != INVALID_HANDLE_VALUE) impl_->folder.value = lock;
    }
    if (!impl_->folder.value) {
        fail(trf("cannot write into %s", utf8(data).c_str()));
        return;
    }
    drop_old_logs(folder / "server_logs");
    const auto whole = [&](const fs::path& path) { return utf8(fs::absolute(path, ignored)); };
    if (!impl_->start({whole(program), "--piped", "--local", "--port", "0", "--root", whole(root), "--route", route, "--data", whole(folder), "--signalling-route", "--no-voice", "--no-tapes",
                       "--autosave", "0"}))
        fail(trf("openrts-server.exe did not start (error %lu)", static_cast<unsigned long>(GetLastError())));
}

LocalServer::~LocalServer() {
    // One that is up closes its files itself; one still loading has none that matter.
    if (state_ != State::up) return;
    command("quit");
    impl_->input.close();
    WaitForSingleObject(impl_->process.value, stop_wait);
}

dispatch::LocalServer::State LocalServer::state() {
    if (state_ == State::failed) return state_;
    const std::lock_guard lock(impl_->mutex);
    if (impl_->ended) {
        const auto why = impl_->said.why();
        error_ = state_ == State::up ? tr("the server of the hump has stopped by itself") : why.empty() ? tr("the server ended at once") : why.c_str();
        state_ = State::failed;
    } else if (const auto port = impl_->said.port(); port && state_ == State::loading) {
        address_ = "127.0.0.1:" + std::to_string(*port);
        state_ = State::up;
    }
    return state_;
}

void LocalServer::command(const std::string& line) {
    if (!impl_->input.value) return;
    const auto text = line + "\n";
    DWORD written = 0;
    (void)WriteFile(impl_->input.value, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

std::vector<std::string> LocalServer::take_answers() {
    const std::lock_guard lock(impl_->mutex);
    return impl_->said.take_answers();
}

std::uint32_t LocalServer::process() const { return impl_->id; }

#else

struct LocalServer::Impl {};
LocalServer::LocalServer(const fs::path&, const fs::path&, const std::string&, const fs::path&) : state_(State::failed), error_(tr("the hump's server is only started on Windows yet")) {}
LocalServer::~LocalServer() = default;
dispatch::LocalServer::State LocalServer::state() { return state_; }
void LocalServer::command(const std::string&) {}
std::vector<std::string> LocalServer::take_answers() { return {}; }
std::uint32_t LocalServer::process() const { return 0; }

#endif

} // namespace openrts::arm
