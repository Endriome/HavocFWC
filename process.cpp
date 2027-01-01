#include "process.hpp"

#include <Geode/Geode.hpp>
#include <asp/fs/std.hpp>
#include <Windows.h>

#include <atomic>
#include <fstream>
#include <iterator>
#include <vector>

using namespace geode::prelude;

namespace hfw {

namespace {
struct Closer {
    void operator()(HANDLE h) const { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Closer>;

// Quotes an argument the way Windows programs take their command line apart.
void quote(std::wstring& line, std::wstring const& arg) {
    line += L" \"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') { ++slashes; continue; }
        line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += c;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}
}

struct Process::Handles {
    Handle process, in, out;
};

Process::Process() : m(std::make_unique<Handles>()) {}
Process::~Process() = default;

bool Process::start(std::filesystem::path const& program, Args const& args, Pipes pipes, std::filesystem::path const& log) {
    std::wstring line = L"\"" + program.wstring() + L"\"";
    for (auto const& a : args) quote(line, string::utf8ToWide(a));
    if (line.size() > 32000) return false; // more than Windows accepts

    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    auto nothing = [&](DWORD access) { return Handle(CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr)); };
    Handle childIn, childOut, childLog;
    HANDLE a = nullptr, b = nullptr;
    if (pipes.in) {
        if (!CreatePipe(&a, &b, &inherit, 1 << 22)) return false;
        childIn.reset(a);
        m->in.reset(b);
        SetHandleInformation(b, HANDLE_FLAG_INHERIT, 0);
    } else childIn = nothing(GENERIC_READ);
    if (pipes.out) {
        if (!CreatePipe(&a, &b, &inherit, 1 << 21)) return false;
        m->out.reset(a);
        childOut.reset(b);
        SetHandleInformation(a, HANDLE_FLAG_INHERIT, 0);
    } else childOut = nothing(GENERIC_WRITE);
    if (!log.empty()) childLog.reset(CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!childLog || childLog.get() == INVALID_HANDLE_VALUE) childLog = nothing(GENERIC_WRITE);

    // Hand over these three and nothing else. Several of these can run at once, and a pipe that leaks
    // into the wrong one would never report its end.
    std::vector<HANDLE> shared{childIn.get(), childOut.get(), childLog.get()};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<uint8_t> space(size);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(space.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return false;
    bool ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, shared.data(), shared.size() * sizeof(HANDLE), nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childIn.get();
    startup.StartupInfo.hStdOutput = childOut.get();
    startup.StartupInfo.hStdError = childLog.get();
    startup.lpAttributeList = list;
    PROCESS_INFORMATION process{};
    ok = ok && CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
        &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(list);
    if (!ok) {
        m->in.reset();
        m->out.reset();
        return false;
    }
    CloseHandle(process.hThread);
    m->process.reset(process.hProcess);
    return true;
}

bool Process::write(void const* data, size_t size) {
    auto const* bytes = static_cast<uint8_t const*>(data);
    for (size_t at = 0; at < size;) {
        DWORD n = 0;
        auto chunk = static_cast<DWORD>(std::min<size_t>(size - at, 1u << 30));
        if (!WriteFile(m->in.get(), bytes + at, chunk, &n, nullptr) || n == 0) return false;
        at += n;
    }
    return true;
}

size_t Process::read(void* data, size_t size) {
    DWORD n = 0;
    if (!m->out || !ReadFile(m->out.get(), data, static_cast<DWORD>(std::min<size_t>(size, 1u << 30)), &n, nullptr)) return 0;
    return n;
}

bool Process::readAll(void* data, size_t size) {
    for (size_t at = 0; at < size;) {
        size_t n = this->read(static_cast<uint8_t*>(data) + at, size - at);
        if (n == 0) return false;
        at += n;
    }
    return true;
}

void Process::closeInput() { m->in.reset(); }

int Process::wait() {
    if (!m->process) return -1;
    WaitForSingleObject(m->process.get(), INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(m->process.get(), &code);
    return static_cast<int>(code);
}

void Process::kill() {
    if (m->process) TerminateProcess(m->process.get(), 1);
}

std::string utf8(std::filesystem::path const& path) { return string::wideToUtf8(path.wstring()); }
std::filesystem::path fromUtf8(std::string const& path) { return std::filesystem::path(string::utf8ToWide(path)); }

std::string readText(std::filesystem::path const& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

std::filesystem::path saveFolder() { return Mod::get()->getSaveDir().toStdPath().unwrapOrDefault(); }

std::filesystem::path scratchFile(char const* name, char const* extension) {
    static std::atomic<int> count = 0;
    return saveFolder() / "temp" / fmt::format("{}-{}-{}{}", name, GetCurrentProcessId(), ++count, extension);
}

std::filesystem::path freeName(std::filesystem::path const& folder, std::string const& name, char const* extension) {
    std::string safe = name;
    for (auto& c : safe) if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").contains(c)) c = '_';
    while (!safe.empty() && (safe.back() == ' ' || safe.back() == '.')) safe.pop_back();
    if (safe.empty()) safe = "replay";
    std::error_code ec;
    auto path = folder / fromUtf8(safe + extension);
    for (int i = 2; std::filesystem::exists(path, ec); ++i) path = folder / fromUtf8(fmt::format("{} ({}){}", safe, i, extension));
    return path;
}

} // namespace hfw
