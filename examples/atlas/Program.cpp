#include "Program.hpp"
#include <wil/resource.h>
#include <wil/result.h>

namespace atlas {
namespace {
// As CommandLineToArgvW takes it apart again.
std::wstring quoted(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\"") == argument.npos) { return argument; }
    std::wstring result = L"\"";
    std::size_t slashes{};
    for (const auto c : argument) {
        if (c == L'"') { result.append(slashes + 1, L'\\'); }
        slashes = c == L'\\' ? slashes + 1 : 0;
        result += c;
    }
    return result.append(slashes, L'\\') + L'"';
}
}

Program::Result Program::run(const std::stop_token& stop, const std::function<void(std::string_view)>& piece) const {
    Result result;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    wil::unique_hfile read, write, nothing{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr)};
    if (!CreatePipe(read.put(), write.put(), &inherit, 0) || !SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0) || !nothing) { return result; }

    // Everything it starts belongs to a job that ends with this handle, however Atlas ends.
    const wil::unique_handle job{CreateJobObjectW(nullptr, nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    if (patient) {
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        GlobalMemoryStatusEx(&memory);
        limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PRIORITY_CLASS | JOB_OBJECT_LIMIT_JOB_MEMORY;
        limits.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
        limits.JobMemoryLimit = static_cast<SIZE_T>(memory.ullTotalPhys / 4 * 3);
    }
    if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) { return result; }

    // Only these two handles go to the program.
    HANDLE handles[]{write.get(), nothing.get()};
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> room(size);
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = nothing.get();
    start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = write.get();
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size)) { return result; }
    const auto release = wil::scope_exit([&] { DeleteProcThreadAttributeList(start.lpAttributeList); });
    if (!UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr)) { return result; }

    std::wstring line = quoted(file.wstring());
    for (const auto& argument : arguments) { line += L' ' + quoted(argument); }
    wil::unique_process_information process;
    if (!CreateProcessW(file.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
            nullptr, folder.c_str(), &start.StartupInfo, &process)) { return result; }
    write.reset();
    if (!AssignProcessToJobObject(job.get(), process.hProcess)) { TerminateProcess(process.hProcess, 1); return result; }
    const std::stop_callback end{stop, [&] { TerminateJobObject(job.get(), 1); }};
    ResumeThread(process.hThread);
    result.started = true;

    // The pipe closes when the program ends.
    char buffer[16384];
    for (DWORD count{}; ReadFile(read.get(), buffer, sizeof(buffer), &count, nullptr) && count;) {
        if (piece) { piece({buffer, count}); }
        if (result.output.size() < 16 << 20) { result.output.append(buffer, count); }
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &result.code);
    return result;
}
}
