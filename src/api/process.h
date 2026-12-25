#pragma once

DWORD PIDProcessRunning(const char* processName) {
    DWORD pid = 0;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return pid;
    PROCESSENTRY32 pe = { sizeof(PROCESSENTRY32) };
    if (Process32First(hSnap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, processName) == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32Next(hSnap, &pe));
    }
    CloseHandle(hSnap);
    return pid;
}

// Returns the full image path of a running process, or empty on failure
// (e.g. no permission to query it, fine here, since anything we can't
// query isn't something IBKR spawned under the install folder anyway).
static std::string GetProcessFullPath(DWORD pid) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return "";
    char path[MAX_PATH] = {};
    DWORD size = sizeof(path);
    std::string result;
    if (QueryFullProcessImageNameA(hProc, 0, path, &size))
        result.assign(path, size);
    CloseHandle(hProc);
    return result;
}

// Returns true if any currently running process's image lives under rootDir
// (case-insensitive prefix match). Catches TWS/IB Gateway's self-update
// helper process(es) regardless of what IBKR names them for a given build,
// PIDProcessRunning() alone only matches the fixed names we already know.
static std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

static bool IsAnyProcessRunningUnder(const std::string& rootDir) {
    if (rootDir.empty()) return false;

    std::string rootLower = ToLowerAscii(rootDir);
    if (rootLower.back() != '\\') rootLower += '\\';

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32 pe = { sizeof(PROCESSENTRY32) };
    bool found = false;
    if (Process32First(hSnap, &pe)) {
        do {
            std::string imgPath = ToLowerAscii(GetProcessFullPath(pe.th32ProcessID));
            if (imgPath.empty()) continue;
            if (imgPath.rfind(rootLower, 0) == 0) { found = true; break; }
        } while (Process32Next(hSnap, &pe));
    }
    CloseHandle(hSnap);
    return found;
}

// Structure to pass data to our EnumWindows callback
struct WindowFinderData {
    DWORD targetPID;
    int swState;
    std::vector<HWND> foundWindows; // Now using a vector to store multiple handles
};

static std::wstring GetWindowTitleSafeW(HWND hwnd) {
    DWORD_PTR len = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &len))
        return {};
    if (len == 0 || len > 4096) return {};
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(hwnd, WM_GETTEXT, buf.size(), reinterpret_cast<LPARAM>(buf.data()),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &copied))
        return {};
    buf.resize(std::min<size_t>(static_cast<size_t>(copied), static_cast<size_t>(len)));
    return buf;
}

static std::string GetWindowTitleSafeA(HWND hwnd) {
    char title[256] = {};
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutA(hwnd, WM_GETTEXT, sizeof(title), reinterpret_cast<LPARAM>(title),
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &copied))
        return {};
    title[sizeof(title) - 1] = '\0';
    return std::string(title);
}

// Callback function to evaluate each window
BOOL CALLBACK EnumAnyWindowsCallback(HWND hwnd, LPARAM lParam) {
    WindowFinderData* data = reinterpret_cast<WindowFinderData*>(lParam);
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);

    if (data->targetPID == processId) {
        std::wstring windowTitle = GetWindowTitleSafeW(hwnd);
        if (!windowTitle.empty()) {
            bool containsToolkit       = (windowTitle.find(L"ToolkitWindow") != std::wstring::npos);
            bool containsPortfolio     = (windowTitle.find(L"Portfolio") != std::wstring::npos);
            bool containsLoading       = (windowTitle.find(L"Loading") != std::wstring::npos);
            bool containsLoginMessages = (windowTitle.find(L"Login Messages") != std::wstring::npos);

            if (data->swState == SW_HIDE || (!containsToolkit && !containsLoading && !containsPortfolio && !containsLoginMessages)) {
                data->foundWindows.push_back(hwnd);
            }
        }
    }
    
    return TRUE;
}

std::string GetGatewayPath() {
    return RegGetString(SETTINGS_CLASS_NAME, "Gateway_Path", "");
}

void SaveGatewayPath(const std::string& path) {
    RegSetString(SETTINGS_CLASS_NAME, "Gateway_Path", path);
}

std::string AskGatewayPath(HWND hWnd) {
    OPENFILENAMEA ofn = {};
    char path[MAX_PATH] = "";
    char folder[MAX_PATH] = "C:\\";
    
    if (!pathGateway.empty()) {
        auto systemPath = std::filesystem::path(pathGateway);
        std::string filename = systemPath.filename().string();
        std::string pathname = systemPath.remove_filename().string();
        if (!filename.empty()) {
            strncpy(path, filename.c_str(), sizeof(path) - 1);
            path[sizeof(path) - 1] = '\0';
        }
        if (!pathname.empty()) {
            strncpy(folder, pathname.c_str(), sizeof(folder) - 1);
            folder[sizeof(folder) - 1] = '\0';
        }
    }
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = hWnd;
    ofn.lpstrFilter     = "Executable\0*.exe\0All Files\0*.*\0";
    ofn.lpstrFile       = path;
    ofn.nMaxFile        = sizeof(path);
    ofn.lpstrTitle      = "Locate ibgateway.exe or tws.exe";
    ofn.lpstrInitialDir = folder;
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return std::string(path);
    return "";
}

bool alreadyEnsureGatewayRunning = false;

bool ensureGatewayLoggedInOnce = false;

bool EnsureGatewayRunning(HWND hWnd) {
    if (!autoGateway) return false;
    if (alreadyEnsureGatewayRunning) return true;

    std::string installRoot = pathGateway.empty() ? "" : std::filesystem::path(pathGateway).parent_path().string();

    if (PIDProcessRunning("ibgateway.exe") > 0 || PIDProcessRunning("tws.exe") > 0 || (!installRoot.empty() && IsAnyProcessRunningUnder(installRoot)))
        return true;

    DWORD attrs = pathGateway.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(pathGateway.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        MessageBoxA(hWnd, "TWS or IB Gateway not found.\nPlease locate tws.exe or ibgateway.exe.", "TWS or IB Gateway Not Found", MB_OK | MB_ICONINFORMATION);
        std::string chosen = AskGatewayPath(hWnd);
        if (chosen.empty()) return false;
        pathGateway = std::move(chosen);
        SaveGatewayPath(pathGateway);
    }
    DWORD execAttrs = GetFileAttributesA(pathGateway.c_str());
    if (execAttrs == INVALID_FILE_ATTRIBUTES || (execAttrs & FILE_ATTRIBUTE_DIRECTORY))
        return false;

    ensureGatewayLoggedInOnce = false;
    HINSTANCE res = ShellExecuteA(NULL, "open", pathGateway.c_str(), NULL, NULL, SW_SHOW);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        LogDebug("Failed to launch " + std::filesystem::path(pathGateway).filename().string());
        return false;
    }
    alreadyEnsureGatewayRunning = true;
    LogDebug("Running " + std::filesystem::path(pathGateway).filename().string() + ", please login..");
    return true;
}

// Helper function to send a string as keyboard input
void SendString(const std::string& text) {
    std::wstring wideText;
    try {
        wideText = StringToWide(text);
    } catch (...) {
        return;
    }
    std::vector<INPUT> inputs;
    inputs.reserve(wideText.size() * 2);
    for (wchar_t c : wideText) {
        INPUT input = {0};
        input.type = INPUT_KEYBOARD;
        input.ki.wScan = static_cast<WORD>(c);
        input.ki.dwFlags = KEYEVENTF_UNICODE;
        inputs.push_back(input);
        
        input.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        inputs.push_back(input);
    }
    if (!inputs.empty())
        SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
    if (!wideText.empty())
        SecureZeroMemory(wideText.data(), wideText.size() * sizeof(wchar_t));
    if (!inputs.empty())
        SecureZeroMemory(inputs.data(), inputs.size() * sizeof(INPUT));
}

// Helper function to simulate a specific virtual key (like VK_TAB or VK_RETURN)
void SendKey(WORD vKey) {
    INPUT inputs[2] = {0};
    
    // Key down
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vKey;
    
    // Key up
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vKey;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    
    SendInput(2, inputs, sizeof(INPUT));
}

void EnsureGatewayLoggedIn(HWND hWnd) {
    (void)hWnd;
    if (ensureGatewayLoggedInOnce || !autoGateway || pathGateway.empty()) return;

    std::string filename = std::filesystem::path(pathGateway).filename().string();
    std::string filenameLower = ToLowerAscii(filename);
    if (filenameLower != "ibgateway.exe" && filenameLower != "tws.exe") return;

    std::string username, password;
    if (!Credentials_Load(username, password) || username.empty() || password.empty()) {
        if (!username.empty()) SecureZeroMemory(username.data(), username.size());
        if (!password.empty()) SecureZeroMemory(password.data(), password.size());
        LogDebug("EnsureGatewayLoggedIn: no saved credentials, skipping auto-login.");
        return;
    }

    DWORD pid = PIDProcessRunning(filename.c_str());
    if (pid != 0) {
        WindowFinderData data;
        data.targetPID = pid;
        data.swState = SW_SHOW;
        
        EnumWindows(EnumAnyWindowsCallback, reinterpret_cast<LPARAM>(&data));

        for (HWND hwnd : data.foundWindows) {
            std::string titleStr = GetWindowTitleSafeA(hwnd);
            if (titleStr.find("Login") != std::string::npos) {
                LogDebug("Found login window: " + titleStr);
                ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
                Sleep(100);
                if (GetForegroundWindow() == hwnd) {
                    SendString(username);
                    Sleep(50);
                    if (GetForegroundWindow() == hwnd) {
                        SendKey(VK_TAB);
                        Sleep(50);
                        if (GetForegroundWindow() == hwnd) {
                            SendString(password);
                            Sleep(50);
                            if (GetForegroundWindow() == hwnd) {
                                SendKey(VK_RETURN);
                                ensureGatewayLoggedInOnce = true;
                            }
                        }
                    }
                }
                break;
            }
        }
    }

    SecureZeroMemory(username.data(), username.size());
    SecureZeroMemory(password.data(), password.size());
}

struct EnumData {
    DWORD dwProcessId;
    HWND hMainWindow;
};

BOOL CALLBACK EnumTWSMainWindowProc(HWND hWnd, LPARAM lParam) {
    EnumData& data = *reinterpret_cast<EnumData*>(lParam);
    DWORD dwProcessId = 0;
    GetWindowThreadProcessId(hWnd, &dwProcessId);

    if (dwProcessId == data.dwProcessId) {
        if (!IsWindowVisible(hWnd)) {
            return TRUE;
        }

        if (GetWindow(hWnd, GW_OWNER) != NULL) {
            return TRUE; 
        }

        std::string title = GetWindowTitleSafeA(hWnd);

        if (title.empty()) {
            return TRUE;
        }

        // Check if the title matches the core application frame
        // TWS main windows typically include "Interactive Brokers"
        if (title.find("Interactive Brokers") != std::string::npos) {
            data.hMainWindow = hWnd;
            return FALSE; // Stop enumeration: main window found
        }
    }
    return TRUE;
}
void KillGateway() {
    if (!killGatewayOnExit || pathGateway.empty()) return;

    std::string targetExe = std::filesystem::path(pathGateway).filename().string();

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32 pe = { sizeof(PROCESSENTRY32) };
    if (Process32First(hSnap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, targetExe.c_str()) == 0) {
                EnumData data = { pe.th32ProcessID, NULL };
                
                EnumWindows(EnumTWSMainWindowProc, reinterpret_cast<LPARAM>(&data));

                if (data.hMainWindow) {
                    PostMessage(data.hMainWindow, WM_CLOSE, 0, 0);
                    break;
                }
            }
        } while (Process32Next(hSnap, &pe));
    }
    CloseHandle(hSnap);
}

static void ToggleTWS(int swState) {
    if (pathGateway.empty()) return;
    DWORD pid = PIDProcessRunning(std::filesystem::path(pathGateway).filename().string().c_str());
    if (pid == 0) return;

    WindowFinderData data;
    data.targetPID = pid;
    data.swState = swState;
    
    EnumWindows(EnumAnyWindowsCallback, reinterpret_cast<LPARAM>(&data));

    if (!data.foundWindows.empty()) {
        for (HWND hwnd : data.foundWindows) {
            ShowWindow(hwnd, data.swState);
            if (data.swState == SW_SHOW) {
                ShowWindow(hwnd, SW_MINIMIZE);
                ShowWindow(hwnd, SW_RESTORE);
            }
        }
    }
}

LONG WINAPI WindowsCrashHandler(EXCEPTION_POINTERS* exceptionInfo) {
    DWORD code = 0;
    PVOID addr = nullptr;
    if (exceptionInfo && exceptionInfo->ExceptionRecord) {
        code = exceptionInfo->ExceptionRecord->ExceptionCode;
        addr = exceptionInfo->ExceptionRecord->ExceptionAddress;
    }

    const char* errorType = "UNKNOWN CRITICAL EXCEPTION";
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
            errorType = "EXCEPTION_ACCESS_VIOLATION (Null pointer dereference or invalid memory access)";
            break;
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
            errorType = "EXCEPTION_ARRAY_BOUNDS_EXCEEDED (Out of bounds array access)";
            break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            errorType = "EXCEPTION_INT_DIVIDE_BY_ZERO (Division by zero)";
            break;
        case EXCEPTION_STACK_OVERFLOW:
            errorType = "EXCEPTION_STACK_OVERFLOW (Infinite recursion or exhausted stack space)";
            break;
        case 0xE06D7363:
            errorType = "Unhandled C++ Exception";
            break;
    }

    char buf[512] = {};
    std::snprintf(buf, sizeof(buf),
                  "!!! CRITICAL APPLICATION CRASH !!!\n\n"
                  "Exception Code: 0x%08lX\n"
                  "Description: %s\n"
                  "Fault Address: %p\n\n",
                  static_cast<unsigned long>(code), errorType, addr);
    MessageBoxA(NULL, buf, "Gateway Fatal Error", MB_ICONERROR | MB_OK);
    return EXCEPTION_EXECUTE_HANDLER;
}