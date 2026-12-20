#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <cstdarg>
#include <string>

namespace {

constexpr const wchar_t* reset = L"\x1b[0m";
void print(const wchar_t* color, const wchar_t* tag, const wchar_t* format, ...) {
    std::wprintf(L"%ls%ls%ls ", color, tag, reset);
    va_list args;
    va_start(args, format);
    std::vwprintf(format, args);
    va_end(args);
    std::wprintf(L"\n");
}

void enableColors() {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (out != INVALID_HANDLE_VALUE && GetConsoleMode(out, &mode))
        SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

constexpr const wchar_t* success = L"\x1b[92m";
constexpr const wchar_t* error = L"\x1b[91m";
constexpr const wchar_t* step = L"\x1b[96m";
constexpr const wchar_t* query = L"\x1b[93m";
constexpr const wchar_t* warn = L"\x1b[31;1m";
constexpr const wchar_t* info = L"\x1b[94m";
constexpr const wchar_t* process = L"\x1b[95m";

struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

DWORD findProcess(const wchar_t* exe) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.value || snapshot.value == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot.value, &entry)) return 0;
    do {
        if (_wcsicmp(entry.szExeFile, exe) == 0) return entry.th32ProcessID;
    } while (Process32NextW(snapshot.value, &entry));
    return 0;
}

struct WindowSearch {
    const wchar_t* title;
    DWORD pid;
};

BOOL CALLBACK findMinecraftWindow(HWND hwnd, LPARAM parameter) {
    auto* search = reinterpret_cast<WindowSearch*>(parameter);
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t title[512]{};
    int length = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    if (length > 0 && wcsstr(title, search->title)) {
        GetWindowThreadProcessId(hwnd, &search->pid);
        if (search->pid) return FALSE;
    }
    return TRUE;
}

DWORD findMinecraftWindowProcess() {
    WindowSearch search{L"Minecraft", 0};
    EnumWindows(findMinecraftWindow, reinterpret_cast<LPARAM>(&search));
    return search.pid;
}

bool fullPath(const wchar_t* input, std::wstring& output) {
    DWORD required = GetFullPathNameW(input, 0, nullptr, nullptr);
    if (!required) return false;
    std::wstring buffer(required, L'\0');
    DWORD written = GetFullPathNameW(input, required, buffer.data(), nullptr);
    if (!written || written >= required) return false;
    buffer.resize(written);
    output = std::move(buffer);
    return true;
}

bool targetIs64Bit(HANDLE process, bool& result) {
    BOOL wow64 = FALSE;
    if (!IsWow64Process(process, &wow64)) return false;
    result = !wow64;
    return true;
}

DWORD inject(HANDLE process, const std::wstring& dllPath, DWORD timeoutMs, bool& timedOut) {
    timedOut = false;
    const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) { print(error, L"[ - ]", L"VirtualAllocEx failed (Win32 %lu)", GetLastError()); return 0; }
    print(step, L"[ * ]", L"Allocated %llu bytes in target at %p", static_cast<unsigned long long>(bytes), remote);

    SIZE_T written = 0;
    if (!WriteProcessMemory(process, remote, dllPath.c_str(), bytes, &written) || written != bytes) {
        print(error, L"[ - ]", L"WriteProcessMemory failed (Win32 %lu; wrote %llu of %llu bytes)",
              GetLastError(), static_cast<unsigned long long>(written), static_cast<unsigned long long>(bytes));
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return 0;
    }

    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    auto loadLibrary = kernel ? reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(kernel, "LoadLibraryW")) : nullptr;
    if (!loadLibrary) {
        print(error, L"[ - ]", L"Could not locate LoadLibraryW (Win32 %lu)", GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return 0;
    }

    print(step, L"[ * ]", L"Starting remote LoadLibraryW thread at %p", reinterpret_cast<void*>(loadLibrary));
    Handle thread(CreateRemoteThread(process, nullptr, 0, loadLibrary, remote, 0, nullptr));
    if (!thread.value) {
        print(error, L"[ - ]", L"CreateRemoteThread failed (Win32 %lu)", GetLastError());
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
        return 0;
    }

    DWORD wait = WaitForSingleObject(thread.value, timeoutMs);
    DWORD module = 0;
    if (wait == WAIT_TIMEOUT) {
        timedOut = true;
        print(warn, L"[ ! ]", L"Remote load is still running after %lu ms", timeoutMs);
    } else if (wait == WAIT_OBJECT_0) {
        if (!GetExitCodeThread(thread.value, &module))
            print(error, L"[ - ]", L"GetExitCodeThread failed (Win32 %lu)", GetLastError());
    } else {
        print(error, L"[ - ]", L"Waiting for remote load failed (Win32 %lu)", GetLastError());
    }

    if (!timedOut) VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    return module;
}

}

int wmain(int argc, wchar_t** argv) {
    enableColors();
    print(info, L"[ i ]", L"injector starting * made by onetruetaters/taters");
    wchar_t self[MAX_PATH]{};
    DWORD selfLength = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (!selfLength || selfLength >= MAX_PATH) {
        print(error, L"[ - ]", L"Could not read injector path (Win32 %lu)", GetLastError());
        return 1;
    }

    std::wstring dll;
    if (argc >= 2) {
        if (!fullPath(argv[1], dll)) {
            print(error, L"[ - ]", L"Invalid DLL path (Win32 %lu)", GetLastError());
            return 1;
        }
    } else {
        dll.assign(self, selfLength);
        auto slash = dll.find_last_of(L"\\/");
        dll.resize(slash == std::wstring::npos ? 0 : slash + 1);
        dll += L"hvhclient.dll";
    }
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        print(error, L"[ - ]", L"DLL not found: %ls", dll.c_str());
        return 1;
    }
    print(success, L"[ + ]", L"DLL found: %ls", dll.c_str());

    DWORD pid = 0;
    if (argc >= 3) {
        wchar_t* end = nullptr;
        unsigned long numeric = wcstoul(argv[2], &end, 10);
        pid = end && *end == L'\0' ? static_cast<DWORD>(numeric) : findProcess(argv[2]);
    } else {
        pid = findMinecraftWindowProcess();
        if (pid) print(process, L"[ ~ ]", L"Found Minecraft window owner PID %lu", pid);
        if (!pid) {
            print(query, L"[ ? ]", L"No Minecraft window found; searching javaw.exe");
            pid = findProcess(L"javaw.exe");
        }
        if (!pid) {
            print(query, L"[ ? ]", L"No javaw.exe found; searching java.exe");
            pid = findProcess(L"java.exe");
        }
    }
    if (argc >= 3 && pid) {
        print(process, L"[ ~ ]", L"Using requested target PID %lu", pid);
    }
    if (!pid) { print(error, L"[ - ]", L"Java process not found; pass its PID as the second argument"); return 1; }

    print(step, L"[ * ]", L"Opening target process %lu", pid);
    Handle process(OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid));
    if (!process.value) { print(error, L"[ - ]", L"OpenProcess failed (Win32 %lu)", GetLastError()); return 1; }
    print(success, L"[ + ]", L"Target process handle acquired");

    bool is64 = false;
    if (!targetIs64Bit(process.value, is64)) {
        print(warn, L"[ ! ]", L"Could not detect target architecture (Win32 %lu)", GetLastError());
    } else if (!is64) {
        print(error, L"[ - ]", L"Target is 32-bit; this injector and DLL are 64-bit");
        return 1;
    } else {
        print(success, L"[ + ]", L"Target architecture is 64-bit");
    }

    print(step, L"[ * ]", L"Injecting DLL; wait limit is 15 seconds");
    bool timedOut = false;
    DWORD module = inject(process.value, dll, 15000, timedOut);
    if (module) {
        print(success, L"[ + ]", L"DLL load completed in PID %lu (thread result 0x%08lX)", pid, module);
        print(info, L"[ i ]", L"Closing in 5 seconds");
        Sleep(5000);
        print(info, L"[ i ]", L"Injector finished");
        return 0;
    }
    if (!timedOut) print(error, L"[ - ]", L"DLL load failed; check hvhclient.log beside the DLL");
    print(info, L"[ i ]", L"Injector finished with failure");
    return 1;
}
