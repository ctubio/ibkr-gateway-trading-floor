#pragma once

constexpr const char* APP_REG_ROOT = "Software\\ibkr-gateway-trading-floor";
constexpr size_t ALERT_COMMENT_MAX_BYTES = 400;

// Dark mode colors
#define DM_BG        RGB(22,  22,  31)   // Slightly darker, flatter background
#define DM_BG2       RGB(34,  34,  43)   // Header/Alternate row background
#define DM_TEXT      RGB(230, 230, 230)  // Crisp, slightly off-white text
#define DM_BORDER    RGB(65,  65,  65)   // Outer borders

// Light mode colors  
#define LM_BG        GetSysColor(COLOR_BTNFACE)
#define LM_TEXT      GetSysColor(COLOR_WINDOWTEXT)

static bool darkMode           = false;
static bool tickerTape         = false;
static bool calcNetLiquidation = false;
static bool appShuttingDown    = false;
static bool playSounds         = false;
static bool autoGateway        = false;
static bool killGatewayOnExit  = false;
static bool fullScreenAlerts   = false;
static std::string pathGateway = "";
static std::string lockScreen  = "";
static std::string addressGateway  = "";
static std::string openclawHost = "";
static int clientIdGateway     = 0;
static int groupIdGateway      = 0;
static int qtyGateway          = 0;
static double stopGateway      = 0.0;
static double profitGateway    = 0.0;
static double riskGateway      = 0.0;
static double safetyGateway    = 0.0;
static int minImbalanceGateway = 0;

static unique_hbrush hDarkBrush;
static HBRUSH hLightBrush = NULL;
static unique_hbrush hDarkBrush2;
static unique_hbrush hBrushDarkGreen; // dark green background for BUY-side price inputs
static unique_hbrush hBrushDarkRed;   // dark red background for SELL-side price inputs
static unique_hbrush hBrushGreen;     // bright green background for BUY-side price inputs
static unique_hbrush hBrushRed;      // bright red background for SELL-side price inputs
static unique_hbrush hGrayBrush;     // gray background for scrollbars and other UI elements
static HBRUSH hLightBrushBg = NULL;
static unique_hbrush hLightBrushBg2;
static unique_hbrush hBorderBrush;

static unique_hpen hBorderPenLight;
static unique_hpen hBorderPen;

static HWND hDebugEdit = NULL;

static std::mutex alertsRegistryMutex; // synchronizes HTTP POST /alerts and UI alert edits
static std::mutex recentMarketsRegistryMutex; // synchronizes displayGroupUpdated (core thread) and StartMarket/menu (UI thread)
static std::mutex debugBufferMutex;                 // guards debugBuffer below
static std::deque<std::string> debugBuffer;          // stores messages when window is closed
void FlushDebugBuffer();

void LogDebug(const std::string& msg) {
    time_t now = time(0);
    char tstr[26] = {};
    std::string timestamp;
    if (ctime_s(tstr, sizeof(tstr), &now) == 0) {
        timestamp = tstr;
        while (!timestamp.empty() && (timestamp.back() == '\n' || timestamp.back() == '\r'))
            timestamp.pop_back();
    }

    std::string fullMsg = "[" + timestamp + "] " + msg + "\r\n";

    {
        std::lock_guard<std::mutex> lock(debugBufferMutex);
        debugBuffer.push_back(fullMsg);
        if (debugBuffer.size() > 50) {
            debugBuffer.pop_front();
        }
    }

    if (hDebugEdit)
        UiDispatcher::instance().post([] { FlushDebugBuffer(); });
}

// Generic registry helpers to reduce duplication
void RegSetString(const char* subPath, const char* valueName, const std::string& value) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subPath);
    if (RegCreateKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(hKey, valueName, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)value.size() + 1);
        RegCloseKey(hKey);
    }
}

std::string RegGetString(const char* subPath, const char* valueName, const std::string& defaultValue = "") {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subPath);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return defaultValue;

    std::string result = defaultValue;

    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExA(hKey, valueName, NULL, &type, NULL, &size) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && size > 0) {
        std::vector<char> buf;
        LSTATUS status = ERROR_MORE_DATA;
        for (int attempt = 0; attempt < 3 && status == ERROR_MORE_DATA; ++attempt) {
            buf.assign((size_t)size + 1, '\0');
            DWORD readSize = size;
            status = RegQueryValueExA(hKey, valueName, NULL, &type, (LPBYTE)buf.data(), &readSize);
            if (status == ERROR_MORE_DATA) size = readSize;
            else if (status == ERROR_SUCCESS) buf[readSize] = '\0';
        }

        if (status == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ))
            result.assign(buf.data());
    }

    RegCloseKey(hKey);
    return result;
}

void RegSetDword(const char* subPath, const char* valueName, DWORD value) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subPath);
    if (RegCreateKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(hKey, valueName, 0, REG_DWORD, (const BYTE*)&value, sizeof(DWORD));
        RegCloseKey(hKey);
    }
}

DWORD RegGetDword(const char* subPath, const char* valueName, DWORD defaultValue = 0) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subPath);
    DWORD value = defaultValue;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD type = 0;
        DWORD size = sizeof(DWORD);
        DWORD readVal = 0;
        if (RegQueryValueExA(hKey, valueName, NULL, &type, (LPBYTE)&readVal, &size) == ERROR_SUCCESS &&
            type == REG_DWORD && size == sizeof(DWORD)) {
            value = readVal;
        }
        RegCloseKey(hKey);
    }
    return value;
}

void RegDelete(const char* subPath, const char* valueName) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subPath);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        RegDeleteValueA(hKey, valueName);
        RegCloseKey(hKey);
    }
}

// ── Dividend cache (per-position, registry) ───────────────────────────────
// Caches the last known values from the low-frequency IB_DIVIDENDS (tick 456)
// fetch, annualDividends, dividendAmount, dividendDate, dividendDateSortable
//, keyed by SYMBOL_CONID (matching the pattern the Alerts subkey uses), under
// a dedicated "Dividends" subkey. This lets Diamonds show the dividend columns
// immediately at window creation even when there's no live market data
// connection at all (e.g. weekends). Populated by TradingAPI::Impl's one-shot
// dividend fetch (see queueDividendFetch / HandleDividendTick in ibkr.cpp),
// which fires once per position per connection and then drops its subscription.
void Settings_Dividends_Save(const std::string& symbol, int conId, double annualDividends, double dividendAmount,
                              const std::string& dividendDate, double dividendDateSortable) {
    // dividendDate is packed LAST and read as "everything remaining" on load,
    // since it's the only field whose content (format) we don't control and
    // it could contain a space.
    std::string packed = std::format("{} {} {} {}", annualDividends, dividendAmount, dividendDateSortable, dividendDate);
    std::string key = std::format("{}_{}", symbol, conId);
    RegSetString("Dividends", key.c_str(), packed);
}

bool Settings_Dividends_Load(const std::string& symbol, int conId, double& annualDividends, double& dividendAmount,
                              std::string& dividendDate, double& dividendDateSortable) {
    std::string key = std::format("{}_{}", symbol, conId);
    std::string packed = RegGetString("Dividends", key.c_str(), "");
    if (packed.empty()) return false;

    // Fields are packed as "annualDividends dividendAmount dividendDateSortable dividendDate".
    // Only the first 3 spaces are delimiters; everything after the 3rd is taken
    // verbatim as dividendDate, so a space inside the date can't shift/corrupt
    // the numeric fields.
    size_t pos1 = packed.find(' ');
    if (pos1 == std::string::npos) return false;
    size_t pos2 = packed.find(' ', pos1 + 1);
    if (pos2 == std::string::npos) return false;
    size_t pos3 = packed.find(' ', pos2 + 1);
    if (pos3 == std::string::npos) return false;

    try {
        double a = std::stod(packed.substr(0, pos1));
        double b = std::stod(packed.substr(pos1 + 1, pos2 - pos1 - 1));
        double c = std::stod(packed.substr(pos2 + 1, pos3 - pos2 - 1));
        if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c)) return false;
        annualDividends      = a;
        dividendAmount       = b;
        dividendDateSortable = c;
        dividendDate         = packed.substr(pos3 + 1);
    } catch (...) { return false; }
    return true;
}
// ── Alerts (per-symbol/conId Alert Up / Alert Down price registry) ───────────
// Stored under a dedicated "Alerts" subkey, one REG_SZ value per direction:
//   SYMBOL_CONID_UP, SYMBOL_CONID_DOWN
// A missing value means no alert is set for that direction. Values are saved
// as-typed and parsed by the API's live-price alert evaluator.

struct AlertEntry {
    std::string symbol;
    int conId = 0;
    std::string upStr;
    std::string downStr;
    std::string upComment;
    std::string downComment;
};

static void Settings_Alerts_SaveLocked(const std::string& symbol, int conId,
                                       const std::string& upStr, const std::string& downStr,
                                       const std::string& upComment, const std::string& downComment) {
    if (symbol.empty() || conId <= 0) return;
    std::string upKey   = std::format("{}_{}_UP",   symbol, conId);
    std::string downKey = std::format("{}_{}_DOWN", symbol, conId);
    std::string upCommentKey   = std::format("{}_{}_UP_COMMENT",   symbol, conId);
    std::string downCommentKey = std::format("{}_{}_DOWN_COMMENT", symbol, conId);
    if (upStr.empty())   RegDelete("Alerts", upKey.c_str());
    else                 RegSetString("Alerts", upKey.c_str(), upStr);
    if (downStr.empty()) RegDelete("Alerts", downKey.c_str());
    else                 RegSetString("Alerts", downKey.c_str(), downStr);
    if (upStr.empty() || upComment.empty()) RegDelete("Alerts", upCommentKey.c_str());
    else                                    RegSetString("Alerts", upCommentKey.c_str(), upComment);
    if (downStr.empty() || downComment.empty()) RegDelete("Alerts", downCommentKey.c_str());
    else                                        RegSetString("Alerts", downCommentKey.c_str(), downComment);
}

void Settings_Alerts_Save(const std::string& symbol, int conId,
                          const std::string& upStr, const std::string& downStr,
                          const std::string& upComment, const std::string& downComment) {
    std::lock_guard<std::mutex> lock(alertsRegistryMutex);
    Settings_Alerts_SaveLocked(symbol, conId, upStr, downStr, upComment, downComment);
}

static bool Settings_Alerts_LoadLocked(const std::string& symbol, int conId,
                                       std::string& outUp, std::string& outDown,
                                       std::string& outUpComment, std::string& outDownComment) {
    if (symbol.empty() || conId <= 0) {
        outUp.clear();
        outDown.clear();
        outUpComment.clear();
        outDownComment.clear();
        return false;
    }
    outUp   = RegGetString("Alerts", std::format("{}_{}_UP",   symbol, conId).c_str(), "");
    outDown = RegGetString("Alerts", std::format("{}_{}_DOWN", symbol, conId).c_str(), "");
    outUpComment   = outUp.empty()   ? "" : RegGetString("Alerts", std::format("{}_{}_UP_COMMENT", symbol, conId).c_str(), "");
    outDownComment = outDown.empty() ? "" : RegGetString("Alerts", std::format("{}_{}_DOWN_COMMENT", symbol, conId).c_str(), "");
    return !outUp.empty() || !outDown.empty();
}

// Loads the raw Alert Up / Alert Down strings for one symbol and conId. Returns true if
// at least one of them is set.
bool Settings_Alerts_Load(const std::string& symbol, int conId,
                          std::string& outUp, std::string& outDown,
                          std::string& outUpComment, std::string& outDownComment);

bool Settings_Alerts_Load(const std::string& symbol, int conId, std::string& outUp, std::string& outDown) {
    std::string outUpComment, outDownComment;
    return Settings_Alerts_Load(symbol, conId, outUp, outDown, outUpComment, outDownComment);
}

bool Settings_Alerts_Load(const std::string& symbol, int conId,
                          std::string& outUp, std::string& outDown,
                          std::string& outUpComment, std::string& outDownComment) {
    std::lock_guard<std::mutex> lock(alertsRegistryMutex);
    return Settings_Alerts_LoadLocked(symbol, conId, outUp, outDown, outUpComment, outDownComment);
}

// Enumerates every symbol/conId with at least one alert currently set, returning
// a list of AlertEntry records.
std::vector<AlertEntry> Settings_Alerts_LoadAll() {
    std::lock_guard<std::mutex> lock(alertsRegistryMutex);
    std::vector<AlertEntry> result;
    std::map<int, AlertEntry> entriesByConId;

    HKEY hKey;
    std::string fullPath = std::format("{}\\Alerts", APP_REG_ROOT);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return result;

    DWORD maxNameLen = 256;
    if (RegQueryInfoKeyA(hKey, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &maxNameLen, NULL, NULL, NULL) == ERROR_SUCCESS)
        maxNameLen += 1;
    if (maxNameLen < 256) maxNameLen = 256;

    std::vector<char> valueName(maxNameLen);
    DWORD index = 0;
    while (true) {
        DWORD nameSize = static_cast<DWORD>(valueName.size());
        LSTATUS enumStatus = RegEnumValueA(hKey, index++, valueName.data(), &nameSize, NULL, NULL, NULL, NULL);
        if (enumStatus == ERROR_MORE_DATA) continue;
        if (enumStatus != ERROR_SUCCESS) break;

        std::string name(valueName.data(), nameSize);
        bool isUpComment = name.size() > 11 && name.compare(name.size() - 11, 11, "_UP_COMMENT") == 0;
        bool isDownComment = name.size() > 13 && name.compare(name.size() - 13, 13, "_DOWN_COMMENT") == 0;
        bool isUp = name.size() > 3 && name.compare(name.size() - 3, 3, "_UP") == 0;
        bool isDown = name.size() > 5 && name.compare(name.size() - 5, 5, "_DOWN") == 0;
        if (!isUpComment && !isDownComment && !isUp && !isDown) continue;

        std::string stem;
        if (isUpComment) stem = name.substr(0, name.size() - 11);
        else if (isDownComment) stem = name.substr(0, name.size() - 13);
        else if (isUp) stem = name.substr(0, name.size() - 3);
        else stem = name.substr(0, name.size() - 5);
        size_t lastUnderscore = stem.rfind('_');
        if (lastUnderscore == std::string::npos || lastUnderscore == 0 || lastUnderscore == stem.size() - 1)
            continue;

        std::string symbol   = stem.substr(0, lastUnderscore);
        std::string conIdStr = stem.substr(lastUnderscore + 1);
        int conId = 0;
        auto [ptr, ec] = std::from_chars(conIdStr.data(), conIdStr.data() + conIdStr.size(), conId);
        if (ec != std::errc{} || ptr != conIdStr.data() + conIdStr.size() || conId <= 0 || symbol.empty())
            continue;

        std::string value = RegGetString("Alerts", name.c_str(), "");
        if (value.empty()) continue;

        auto& entry = entriesByConId[conId];
        entry.conId  = conId;
        entry.symbol = symbol;
        if (isUpComment) entry.upComment = value;
        else if (isDownComment) entry.downComment = value;
        else if (isUp) entry.upStr = value;
        else entry.downStr = value;
    }
    RegCloseKey(hKey);

    for (auto& [cid, entry] : entriesByConId) {
        if (!entry.upStr.empty() || !entry.downStr.empty()) {
            if (entry.upStr.empty()) entry.upComment.clear();
            if (entry.downStr.empty()) entry.downComment.clear();
            result.push_back(entry);
        }
    }
    return result;
}

void Settings_SaveMarket(const std::vector<std::string>& sessions) {
    std::string combined;
    for (size_t i = 0; i < sessions.size(); ++i) {
        if (i > 0) combined += " ";
        combined += sessions[i];
    }
    RegSetString(SETTINGS_CLASS_NAME, "OpenWindows_Market", combined);
}

// ── Recent Market instruments (last 10, unique, most recent first) ───────────
// Stored under SETTINGS_CLASS_NAME as "RecentMarkets" using '|' between
// "conId.SYMBOL" entries so symbols containing spaces or dots survive intact.
constexpr size_t MAX_RECENT_MARKETS = 10;

struct RecentMarketEntry {
    int conId = 0;
    std::string symbol;
};

static std::vector<RecentMarketEntry> Settings_Market_ParseRecent(const std::string& raw) {
    std::vector<RecentMarketEntry> result;
    size_t start = 0;
    while (start < raw.size() && result.size() < MAX_RECENT_MARKETS) {
        size_t end = raw.find('|', start);
        if (end == std::string::npos) end = raw.size();
        std::string token = raw.substr(start, end - start);
        auto dot = token.find('.');
        if (dot != std::string::npos) {
            int conId = 0;
            std::string idPart = token.substr(0, dot);
            auto [ptr, ec] = std::from_chars(idPart.data(), idPart.data() + idPart.size(), conId);
            if (ec == std::errc{} && ptr == idPart.data() + idPart.size() && conId > 0) {
                std::string sym = token.substr(dot + 1);
                if (!sym.empty()) {
                    bool dup = std::any_of(result.begin(), result.end(), [&](const RecentMarketEntry& e) {
                        return e.conId == conId || _stricmp(e.symbol.c_str(), sym.c_str()) == 0;
                    });
                    if (!dup) result.push_back({ conId, std::move(sym) });
                }
            }
        }
        start = end + 1;
    }
    return result;
}

std::vector<RecentMarketEntry> Settings_Market_GetRecent() {
    std::lock_guard<std::mutex> lock(recentMarketsRegistryMutex);
    return Settings_Market_ParseRecent(RegGetString(SETTINGS_CLASS_NAME, "RecentMarkets", ""));
}

void Settings_Market_AddRecent(const std::string& symbol, int conId) {
    if (symbol.empty() || conId <= 0) return;

    std::lock_guard<std::mutex> lock(recentMarketsRegistryMutex);
    auto list = Settings_Market_ParseRecent(RegGetString(SETTINGS_CLASS_NAME, "RecentMarkets", ""));

    // Deduplicate by conId or symbol (case-insensitive) and move to front.
    std::erase_if(list, [&](const RecentMarketEntry& e) {
        return e.conId == conId || _stricmp(e.symbol.c_str(), symbol.c_str()) == 0;
    });
    list.insert(list.begin(), RecentMarketEntry{ conId, symbol });
    if (list.size() > MAX_RECENT_MARKETS) list.resize(MAX_RECENT_MARKETS);

    std::string combined;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) combined += '|';
        combined += std::to_string(list[i].conId) + "." + list[i].symbol;
    }
    RegSetString(SETTINGS_CLASS_NAME, "RecentMarkets", combined);
}

// ─── Decimal helpers (stored as DWORD scaled by 10000, i.e. 4 decimal places) ────
void Settings_SaveFloat(const char* key, double value) {
    if (!std::isfinite(value)) return;
    double scaledD = std::round(value * 10000.0);
    if (scaledD < 0.0) scaledD = 0.0;
    if (scaledD >= static_cast<double>(0xFFFFFFFEu)) scaledD = static_cast<double>(0xFFFFFFFEu);
    DWORD scaled = static_cast<DWORD>(scaledD);
    RegSetDword(SETTINGS_CLASS_NAME, key, scaled);
}

double Settings_LoadFloat(const char* key, double defaultValue = 0.0) {
    DWORD scaled = RegGetDword(SETTINGS_CLASS_NAME, key, 0xFFFFFFFF);
    if (scaled == 0xFFFFFFFF) return defaultValue; // sentinel: never saved → use default
    return (double)scaled / 10000.0;
}

void SaveWinPositionRaw(const std::string& winKey, int x, int y, int w, int h) {
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, winKey);
    HKEY hKey;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL,
        REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS)
    {
        DWORD dx = (DWORD)x, dy = (DWORD)y, dw = (DWORD)w, dh = (DWORD)h;
        RegSetValueEx(hKey, "Window_X", 0, REG_DWORD, (const BYTE*)&dx, sizeof(DWORD));
        RegSetValueEx(hKey, "Window_Y", 0, REG_DWORD, (const BYTE*)&dy, sizeof(DWORD));
        RegSetValueEx(hKey, "Window_W", 0, REG_DWORD, (const BYTE*)&dw, sizeof(DWORD));
        RegSetValueEx(hKey, "Window_H", 0, REG_DWORD, (const BYTE*)&dh, sizeof(DWORD));
        RegCloseKey(hKey);
    }
}

std::string SaveWinPosition(HWND hWnd) {
    char className[256] = {};
    if (GetClassNameA(hWnd, className, sizeof(className)) == 0)
        return {};

    WINDOWPLACEMENT wp{};
    wp.length = sizeof(WINDOWPLACEMENT);
    if (!GetWindowPlacement(hWnd, &wp))
        return std::string(className);

    std::string winKey;
    if (strcmp(className, MARKET_CLASS_NAME) == 0) {
        TradingAPI::MarketInitData* data = (TradingAPI::MarketInitData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
        if (!data || data->winKey.empty())
            return std::string(className);
        winKey = data->winKey;
    } else {
        winKey = className;
    }

    SaveWinPositionRaw(winKey,
        wp.rcNormalPosition.left, wp.rcNormalPosition.top,
        wp.rcNormalPosition.right  - wp.rcNormalPosition.left,
        wp.rcNormalPosition.bottom - wp.rcNormalPosition.top);

    return std::string(className);
}

bool LoadWinPosition(const char* subKeyName, int &x, int &y, int &w, int &h) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, subKeyName);

    if (RegOpenKeyEx(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        DWORD dX = 0, dY = 0, dW = 0, dH = 0;
        DWORD type = 0, dwSize = sizeof(DWORD);
        if (RegQueryValueEx(hKey, "Window_X", NULL, &type, (LPBYTE)&dX, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
        dwSize = sizeof(DWORD);
        if (RegQueryValueEx(hKey, "Window_Y", NULL, &type, (LPBYTE)&dY, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
        dwSize = sizeof(DWORD);
        if (RegQueryValueEx(hKey, "Window_W", NULL, &type, (LPBYTE)&dW, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
        dwSize = sizeof(DWORD);
        if (RegQueryValueEx(hKey, "Window_H", NULL, &type, (LPBYTE)&dH, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
        RegCloseKey(hKey);

        long long readX = static_cast<int>(dX);
        long long readY = static_cast<int>(dY);
        long long readW = static_cast<int>(dW);
        long long readH = static_cast<int>(dH);
        if (readW <= 0 || readH <= 0 || readW > 100000 || readH > 100000) return false;

        RECT rc = {
            static_cast<LONG>(std::clamp<long long>(readX, -100000, 100000)),
            static_cast<LONG>(std::clamp<long long>(readY, -100000, 100000)),
            static_cast<LONG>(std::clamp<long long>(readX + readW, -100000, 100000)),
            static_cast<LONG>(std::clamp<long long>(readY + readH, -100000, 100000))
        };
        HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
        if (!hMon) {
            hMon = MonitorFromPoint(POINT{ rc.left, rc.top }, MONITOR_DEFAULTTONEAREST);
        }

        if (hMon) {
            MONITORINFO mi = { sizeof(MONITORINFO) };
            if (GetMonitorInfo(hMon, &mi)) {
                const RECT& work = mi.rcWork;
                if (readW > (work.right - work.left)) readW = work.right - work.left;
                if (readH > (work.bottom - work.top)) readH = work.bottom - work.top;
                if (readX + readW > work.right)  readX = work.right - readW;
                if (readY + readH > work.bottom) readY = work.bottom - readH;
                if (readX < work.left) readX = work.left;
                if (readY < work.top)  readY = work.top;
            }
        }

        x = static_cast<int>(readX);
        y = static_cast<int>(readY);
        w = static_cast<int>(readW);
        h = static_cast<int>(readH);
        return true;
    }
    return false;
}

struct EnumContext {
    HWND targetHwnd;
    const char* targetClassName;
    bool foundOther;
};

BOOL CALLBACK FindEnumWindowsProc(HWND hwnd, LPARAM lParam) {
    EnumContext* ctx = (EnumContext*)lParam;

    if (hwnd == ctx->targetHwnd) return TRUE;

    char className[256] = {};
    if (GetClassNameA(hwnd, className, sizeof(className)) == 0) return TRUE;

    if (strcmp(className, ctx->targetClassName) == 0 && IsWindowVisible(hwnd)) {
        ctx->foundOther = true;
        return FALSE; // Stop enumerating, we found what we needed
    }

    return TRUE; // Continue enumerating
}
LRESULT CALLBACK RichEditColorScrollSubclass(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, 
                                             UINT_PTR uIdSubclass, DWORD_PTR dwRefData) 
{
    switch (uMsg) {
        case WM_NCPAINT: {
            if (!darkMode) return DefSubclassProc(hWnd, uMsg, wParam, lParam);
            
            HDC hdc = GetWindowDC(hWnd);
            if (hdc) {
                RECT rcWindow;
                GetWindowRect(hWnd, &rcWindow);
                
                // Translate coordinates to relative 0,0 window space
                int winWidth  = rcWindow.right - rcWindow.left;
                int winHeight = rcWindow.bottom - rcWindow.top;

                // Target the Vertical Scrollbar territory 
                // (Usually sits on the right side, wide as GetSystemMetrics(SM_CXVSCROLL))
                int scrollWidth = GetSystemMetrics(SM_CXVSCROLL);
                RECT rcScroll = { winWidth - scrollWidth, 0, winWidth, winHeight };

                FillRect(hdc, &rcScroll, hGrayBrush);
                ReleaseDC(hWnd, hdc);
            }
            return 0; // Signify message handled
        }

        // To prevent flashes, you must also intercept mouse interactions on the bar
        case WM_NCMOUSEMOVE:
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONUP:
            // Force redraw immediately when clicked or hovered so blue highlights don't overwrite
            InvalidateRect(hWnd, NULL, FALSE);
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hWnd, RichEditColorScrollSubclass, uIdSubclass);
            break;
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CALLBACK ListViewSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (msg == WM_NOTIFY) {
        NMHDR* hdr = (NMHDR*)lParam;
        
        // The Header control sends paint messages (NM_CUSTOMDRAW) to its parent (the ListView)
        if (hdr->code == NM_CUSTOMDRAW && hdr->hwndFrom == ListView_GetHeader(hWnd)) {
            if (!darkMode) return DefSubclassProc(hWnd, msg, wParam, lParam);

            NMCUSTOMDRAW* cd = (NMCUSTOMDRAW*)lParam;
            switch (cd->dwDrawStage) {
                case CDDS_PREPAINT: {
                    // Paint the entire background first to cover the empty space on the far right
                    RECT rcClient;
                    GetClientRect(hdr->hwndFrom, &rcClient);
                    FillRect(cd->hdc, &rcClient, hDarkBrush2);
                    
                    // Tell Windows we want to draw the individual columns next, AND that we
                    // want one more callback (CDDS_POSTPAINT) after it's done drawing them.
                    return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
                }
                case CDDS_ITEMPREPAINT: {
                    HDC hdc = cd->hdc;
                    RECT rc = cd->rc;

                    // 1. Draw modern, subtle separators
                    HPEN hOldPen = (HPEN)SelectObject(hdc, hBorderPen);
                    
                    // Draw a vertical divider, inset by 4 pixels (doesn't touch top/bottom edges)
                    MoveToEx(hdc, rc.right - 1, rc.top + 4, NULL);
                    LineTo(hdc, rc.right - 1, rc.bottom - 4);

                    // Draw a single subtle bottom border under the header
                    SelectObject(hdc, hBorderPen);
                    MoveToEx(hdc, rc.left, rc.bottom - 1, NULL);
                    LineTo(hdc, rc.right, rc.bottom - 1);

                    SelectObject(hdc, hOldPen);

                    // 2. Get the Column Text and its Alignment
                    char text[128] = {0};
                    HDITEMA hdi = {0};
                    hdi.mask = HDI_TEXT | HDI_FORMAT;
                    hdi.pszText = text;
                    hdi.cchTextMax = sizeof(text);
                    SendMessageA(hdr->hwndFrom, HDM_GETITEMA, cd->dwItemSpec, (LPARAM)&hdi);

                    // 3. Draw the Text (Centered nicely)
                    SetTextColor(hdc, DM_TEXT);
                    SetBkMode(hdc, TRANSPARENT);
                    
                    UINT format = DT_VCENTER | DT_SINGLELINE;
                    if (hdi.fmt & HDF_CENTER) { format |= DT_CENTER; }
                    else if (hdi.fmt & HDF_RIGHT) { format |= DT_RIGHT; rc.right -= 8; }
                    else { format |= DT_LEFT; rc.left += 8; } // Pad left/right so text doesn't touch separators

                    DrawTextA(hdc, text, -1, &rc, format);

                    // Tell Windows to skip its default light-mode rendering
                    return CDRF_SKIPDEFAULT; 
                }

                case CDDS_POSTPAINT: {
                    // The header runs one more internal "finishing" pass after all columns
                    // are drawn, and repaints the strip with no column in it (to the right
                    // of the last header) using its native background, after our PREPAINT
                    // fill, so it wins and shows as a light/white strip. Re-fill just that
                    // strip here, last, so nothing overrides it again.
                    int colCount = Header_GetItemCount(hdr->hwndFrom);
                    if (colCount > 0) {
                        RECT rcLast = {};
                        RECT rcClient = {};
                        if (Header_GetItemRect(hdr->hwndFrom, colCount - 1, &rcLast) &&
                            GetClientRect(hdr->hwndFrom, &rcClient)) {
                            RECT rcTail = { rcLast.right, rcClient.top, rcClient.right, rcClient.bottom };
                            if (rcTail.right > rcTail.left)
                                FillRect(cd->hdc, &rcTail, hDarkBrush2);
                        }
                    }
                    return CDRF_DODEFAULT;
                }
            }
        }
    }

    if (msg == WM_NCPAINT) {
        // Let Windows paint the NC area first (scrollbars etc.)
        LRESULT res = DefSubclassProc(hWnd, msg, wParam, lParam);

        if (!darkMode) return res;

        HDC hdc = GetWindowDC(hWnd);
        if (hdc) {
            RECT rcWin = {};
            POINT ptClient = { 0, 0 };
            if (GetWindowRect(hWnd, &rcWin) && ClientToScreen(hWnd, &ptClient)) {
                int bx = ptClient.x - rcWin.left;
                int by = ptClient.y - rcWin.top;
                int w = rcWin.right - rcWin.left;
                int h = rcWin.bottom - rcWin.top;

                if (bx > 0 || by > 0) {
                    RECT top    = { 0,      0,      w,      by     };
                    RECT bottom = { 0,      h - by, w,      h      };
                    RECT left   = { 0,      by,     bx,     h - by };
                    RECT right  = { w - bx, by,     w,      h - by };
                    FillRect(hdc, &top,    hBorderBrush);
                    FillRect(hdc, &bottom, hBorderBrush);
                    FillRect(hdc, &left,   hBorderBrush);
                    FillRect(hdc, &right,  hBorderBrush);
                }
            }
            ReleaseDC(hWnd, hdc);
        }
        return res;
    }

    // Clean up subclass on destroy
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hWnd, ListViewSubclassProc, uIdSubclass);
    }
    
    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

void ApplyDarkModeToRichEdits(HWND hEdit, bool dark) {
    SetWindowSubclass(hEdit, RichEditColorScrollSubclass, 888, 0);
    if (dark) {
        // Theme scrollbars
        SetWindowTheme(hEdit, L"DarkMode_Explorer", L"ScrollBar");
    } else {
        // Revert to default light mode themes
        SetWindowTheme(hEdit, L"Explorer", L"ScrollBar");
    }
}

// Applies dark theme to a specific SysListView32
void ApplyDarkModeToLists(HWND hList, bool dark) {
    // Safely attach our Custom Draw subclass (SetWindowSubclass ignores duplicate calls automatically)
    SetWindowSubclass(hList, ListViewSubclassProc, 999, 0);

    if (dark) {
        // Theme scrollbars
        SetWindowTheme(hList, L"DarkMode_Explorer", NULL);
        
        // Set listview background and text colors
        ListView_SetBkColor(hList, DM_BG);
        ListView_SetTextBkColor(hList, DM_BG);
        ListView_SetTextColor(hList, DM_TEXT);
    } else {
        // Revert to default light mode themes
        SetWindowTheme(hList, L"Explorer", NULL);
        
        ListView_SetBkColor(hList, GetSysColor(COLOR_WINDOW));
        ListView_SetTextBkColor(hList, GetSysColor(COLOR_WINDOW));
        ListView_SetTextColor(hList, GetSysColor(COLOR_WINDOWTEXT));
    }
}

// Callback to find listviews and apply the theme
BOOL CALLBACK EnumChildProcForLists(HWND hwnd, LPARAM lParam) {
    char className[256];
    if (GetClassNameA(hwnd, className, sizeof(className))) {
        if (strcmp(className, "SysListView32") == 0) {
            bool dark = (bool)lParam;
            ApplyDarkModeToLists(hwnd, dark);
        }
    }
    return TRUE;
}

BOOL CALLBACK EnumChildProcForEdits(HWND hwnd, LPARAM lParam) {
    char className[256];
    if (GetClassNameA(hwnd, className, sizeof(className))) {
        if (StrStrIA(className, "EDIT") != NULL) {
            LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            if ((style & ES_MULTILINE) == ES_MULTILINE && (style & WS_VSCROLL)) {
                bool dark = (bool)lParam;
                ApplyDarkModeToRichEdits(hwnd, dark);
            }
        }
    }
    return TRUE;
}

void ApplyDarkMode(HWND hWnd) {
    char className[64] = {};
    if (GetClassNameA(hWnd, className, sizeof(className)) > 0 &&
        (strcmp(className, TICKERTAPE_CLASS_NAME) == 0 ||
         strcmp(className, COINS_CLASS_NAME) == 0))
        return;

    BOOL dark = darkMode ? TRUE : FALSE;
    DwmSetWindowAttribute(hWnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    EnumChildWindows(hWnd, EnumChildProcForLists, (LPARAM)dark);
    EnumChildWindows(hWnd, EnumChildProcForEdits, (LPARAM)dark);

    DWM_WINDOW_CORNER_PREFERENCE preference = DWMWCP_ROUND;
    DwmSetWindowAttribute(hWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));
    
    DWM_SYSTEMBACKDROP_TYPE backdropType = DWMSBT_TRANSIENTWINDOW;
    DwmSetWindowAttribute(hWnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdropType, sizeof(backdropType));
}


// Check if a window is currently set to Always On Top
// For single-instance windows (classNameOnly = true), checks the first window of that class
// For multi-instance windows (classNameOnly = false), checks the window with the specific title/identifier
HWND IsWindowAlwaysOnTop(const char* windowClassName, const char* windowIdentifier = nullptr) {
    HWND hWnd = windowIdentifier ? 
        FindWindowA(windowClassName, windowIdentifier) : 
        FindWindowA(windowClassName, NULL);
    
    if (!hWnd) {
        return NULL; // Window not found
    }

    LONG_PTR exStyle = GetWindowLongPtr(hWnd, GWL_EXSTYLE);
    
    if (exStyle & WS_EX_TOPMOST) {
        return hWnd;
    }
    return NULL;
}

// Toggle Always On Top state for a window and save the preference
// For single-instance windows: className only
// For Market windows: className and symbol (e.g., "MSFT")
void ToggleWindowAlwaysOnTop(const char* windowClassName, const char* windowIdentifier = nullptr) {
    HWND hWnd = windowIdentifier ? 
        FindWindowA(windowClassName, windowIdentifier) : 
        FindWindowA(windowClassName, NULL);
    
    if (!hWnd) {
        return; // Window not found
    }
    
    LONG_PTR exStyle = GetWindowLongPtr(hWnd, GWL_EXSTYLE);
    bool isCurrentlyOnTop = (exStyle & WS_EX_TOPMOST) != 0;
    
    if (isCurrentlyOnTop) {
        // Currently always on top, remove it
        SetWindowPos(hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        // Save state: not on top
        std::string key = (windowIdentifier && strlen(windowIdentifier) > 0)
            ? std::format("{}_{}", windowClassName, windowIdentifier)
            : std::string(windowClassName);
        RegSetDword(key.c_str(), "AlwaysOnTop", 0);
    } else {
        // Not always on top, make it so
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        // Save state: on top
        std::string key = (windowIdentifier && strlen(windowIdentifier) > 0)
            ? std::format("{}_{}", windowClassName, windowIdentifier)
            : std::string(windowClassName);
        if (IsIconic(hWnd)) {
            ShowWindow(hWnd, SW_RESTORE);
        } else {
            ShowWindow(hWnd, SW_SHOW);
        }
        RegSetDword(key.c_str(), "AlwaysOnTop", 1);
    }
}

// Check if a specific Market window is set to Always On Top
bool IsMarketAlwaysOnTop(const std::string& symbol) {
    std::string key = std::format("{}_{}", MARKET_CLASS_NAME, symbol);
    return RegGetDword(key.c_str(), "AlwaysOnTop", 0) != 0;
}

// Toggle Always On Top for a specific Market window by symbol
// Uses consistent registry key format based on symbol only
void ToggleMarketAlwaysOnTop(HWND hWnd, const std::string& symbol) {
    if (!hWnd) {
        return; // Window not found
    }
    
    LONG_PTR exStyle = GetWindowLongPtr(hWnd, GWL_EXSTYLE);
    bool isCurrentlyOnTop = (exStyle & WS_EX_TOPMOST) != 0;
    
    std::string key = std::format("{}_{}", MARKET_CLASS_NAME, symbol);
    
    if (isCurrentlyOnTop) {
        // Currently always on top, remove it
        SetWindowPos(hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        RegSetDword(key.c_str(), "AlwaysOnTop", 0);
    } else {
        // Not always on top, make it so
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        RegSetDword(key.c_str(), "AlwaysOnTop", 1);
    }
}

// Set Always On Top state for a Market window using its HWND directly.
// Called at restore time, avoids a FindWindowA-by-title race where the window
// title may not yet be set when StartMarket() returns.
void SetMarketAlwaysOnTop(HWND hWnd, bool onTop) {
    if (!hWnd) return;
    SetWindowPos(hWnd, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

static std::vector<std::string> RegReadMultiSz(HKEY hKey, const char* valueName) {
    std::vector<std::string> out;
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExA(hKey, valueName, NULL, &type, NULL, &size) != ERROR_SUCCESS ||
        type != REG_MULTI_SZ || size == 0)
        return out;

    std::vector<char> buf(static_cast<size_t>(size) + 2, '\0');
    DWORD readSize = size;
    if (RegQueryValueExA(hKey, valueName, NULL, &type, reinterpret_cast<LPBYTE>(buf.data()), &readSize) != ERROR_SUCCESS ||
        type != REG_MULTI_SZ)
        return out;

    const char* p = buf.data();
    const char* end = buf.data() + readSize;
    while (p < end && *p != '\0') {
        size_t len = strnlen(p, static_cast<size_t>(end - p));
        out.emplace_back(p, len);
        p += len + 1;
    }
    return out;
}

static void SetWindowAlwaysOnTop(HWND hWnd, bool onTop) {
    if (!hWnd) return;
    SetWindowPos(hWnd, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

void Save_OpenWindows(const char* className) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, SETTINGS_CLASS_NAME);
    std::vector<std::string> windows;

    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        for (auto& existing : RegReadMultiSz(hKey, "OpenWindows")) {
            if (existing != className)
                windows.push_back(std::move(existing));
        }
        RegCloseKey(hKey);
    }

    windows.push_back(className);

    std::string multiStr;
    for (const auto& w : windows) { multiStr += w; multiStr += '\0'; }
    multiStr += '\0';

    if (RegCreateKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(hKey, "OpenWindows", 0, REG_MULTI_SZ,
            (const BYTE*)multiStr.data(), (DWORD)multiStr.size());
        RegCloseKey(hKey);
    }
}

void Session_AddWindow(HWND hWnd, LPARAM lParam) {
    (void)lParam;
    ApplyDarkMode(hWnd);

    char className[256] = {};
    if (GetClassNameA(hWnd, className, sizeof(className)) == 0) return;

    std::string winKey;
    if (strcmp(className, MARKET_CLASS_NAME) == 0) {
        TradingAPI::MarketInitData* data = (TradingAPI::MarketInitData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
        if (data) {
            winKey = data->winKey;
        }
    } else {
        winKey = className;
    }

    if (!winKey.empty()) {
        if (RegGetDword(winKey.c_str(), "AlwaysOnTop", 0)) {
            if (strcmp(className, MARKET_CLASS_NAME) == 0)
                SetMarketAlwaysOnTop(hWnd, true);
            else
                SetWindowAlwaysOnTop(hWnd, true);
        }

        if (strcmp(className, COINS_CLASS_NAME) != 0) {
            Save_OpenWindows(className);
        }
    }
}

void Session_RemoveWindow(HWND hWnd) {
    char className[256] = {};
    if (GetClassNameA(hWnd, className, sizeof(className)) == 0) return;
    
    EnumContext ctx = { hWnd, className, false };
    EnumWindows(FindEnumWindowsProc, (LPARAM)&ctx);
    if (ctx.foundOther) return;
    
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, SETTINGS_CLASS_NAME);
    std::vector<std::string> windows;

    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        for (auto& existing : RegReadMultiSz(hKey, "OpenWindows")) {
            if (existing != className)
                windows.push_back(std::move(existing));
        }
        RegCloseKey(hKey);
    }

    std::string multiStr;
    for (const auto& w : windows) { multiStr += w; multiStr += '\0'; }
    multiStr += '\0';

    if (RegCreateKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(hKey, "OpenWindows", 0, REG_MULTI_SZ,
            (const BYTE*)multiStr.data(), (DWORD)multiStr.size());
        RegCloseKey(hKey);
    }
}

// ── Market window "opened date" tracking + pruning ───────────────────────────
// Every per-symbol Market_* registry subkey (window position, splitter,
// overnight flag, etc.) is otherwise permanent, so these accumulate forever
// as more symbols get viewed over time. To bound that growth: the date a
// Market window is opened is stamped into its own subkey, and whenever any
// Market window closes we sweep all Market_* subkeys and delete the ones
// whose stamped date is more than MARKET_REGISTRY_MAX_AGE_DAYS old.

constexpr int MARKET_REGISTRY_MAX_AGE_DAYS = 21;

// Stamps "today" as a single "YYYY-MM-DD" string into the given Market
// window's own registry subkey (e.g. "Market_NVDA"). Called once when the
// window is created.
void Settings_Market_SaveOpenDate(const std::string& windowKey) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::string dateStr = std::format("{:04d}-{:02d}-{:02d}", st.wYear, st.wMonth, st.wDay);
    RegSetString(windowKey.c_str(), "OpenedDate", dateStr);
}

// Reads back the stamped open-date for one Market_* subkey, expressed as
// days-since-epoch (via std::chrono) for easy age comparison. Returns false
// if no valid date has been stamped (e.g. an older key predating this
// feature, or a malformed value), so the caller can leave it alone rather
// than delete it blindly.
static bool Market_ReadOpenDateDays(const std::string& windowKey, long& outDays) {
    std::string dateStr = RegGetString(windowKey.c_str(), "OpenedDate", "");
    if (dateStr.size() != 10 || dateStr[4] != '-' || dateStr[7] != '-') return false;

    int y = 0, m = 0, d = 0;
    try {
        y = std::stoi(dateStr.substr(0, 4));
        m = std::stoi(dateStr.substr(5, 2));
        d = std::stoi(dateStr.substr(8, 2));
    } catch (...) {
        return false;
    }
    if (y == 0 || m == 0 || d == 0) return false;

    std::chrono::year_month_day ymd{
        std::chrono::year{y}, std::chrono::month{(unsigned)m}, std::chrono::day{(unsigned)d}};
    if (!ymd.ok()) return false;

    std::chrono::sys_days sd = ymd;
    outDays = (long)sd.time_since_epoch().count();
    return true;
}

// Enumerates every "<MARKET_CLASS_NAME>_*" subkey under APP_REG_ROOT and
// deletes (subtree + all its values) any whose stamped open date is older
// than MARKET_REGISTRY_MAX_AGE_DAYS days.
void Settings_Market_CleanupOldWindows() {
    HKEY hRoot;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, APP_REG_ROOT, 0, KEY_READ, &hRoot) != ERROR_SUCCESS)
        return;

    const std::string prefix = std::string(MARKET_CLASS_NAME) + "_";
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::chrono::sys_days todaySd = std::chrono::year_month_day{
        std::chrono::year{st.wYear}, std::chrono::month{st.wMonth}, std::chrono::day{st.wDay}};
    long todayDays = (long)todaySd.time_since_epoch().count();

    std::vector<std::string> toDelete;
    char subKeyName[256];
    DWORD index = 0;
    while (true) {
        DWORD nameSize = sizeof(subKeyName);
        if (RegEnumKeyExA(hRoot, index++, subKeyName, &nameSize, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;

        std::string name(subKeyName);
        if (!name.starts_with(prefix)) continue;

        long openedDays;
        if (!Market_ReadOpenDateDays(name, openedDays)) continue;

        if (todayDays - openedDays > MARKET_REGISTRY_MAX_AGE_DAYS)
            toDelete.push_back(name);
    }
    RegCloseKey(hRoot);

    for (const auto& name : toDelete) {
        std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, name);
        RegDeleteTreeA(HKEY_CURRENT_USER, fullPath.c_str());
    }
}

// ── OpenedLast flag: 4-window "slot" layout for Market windows ───────────────
// Exactly one Market_* subkey has OpenedLast=1 at a time. It always points at
// whichever market window was most recently opened *or* closed (whichever
// happened last), so StartMarket() (market.h) can decide, when opening a new
// window:
//   - if that window is still open and we're already at the 4-window cap,
//     it's the one to close and replace, reusing its screen position;
//   - if it has since been closed, its slot is free and gets reused for
//     whatever opens next, regardless of the current window count.
// Just another registry value under the window's own Market_<symbol>
// subkey, so it survives restarts.

void Settings_Market_SetOpenedLast(const std::string& windowKey) {
    HKEY hRoot;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, APP_REG_ROOT, 0, KEY_READ, &hRoot) == ERROR_SUCCESS) {
        const std::string prefix = std::string(MARKET_CLASS_NAME) + "_";
        std::vector<std::string> allMarketKeys;
        char subKeyName[256];
        DWORD index = 0;
        while (true) {
            DWORD nameSize = sizeof(subKeyName);
            if (RegEnumKeyExA(hRoot, index++, subKeyName, &nameSize, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
                break;
            std::string name(subKeyName);
            if (name.starts_with(prefix)) allMarketKeys.push_back(name);
        }
        RegCloseKey(hRoot);

        for (const auto& name : allMarketKeys)
            if (name != windowKey) RegDelete(name.c_str(), "OpenedLast");
    }
    // Always (re)assert on the target last -- also creates its subkey if this
    // is a brand-new symbol that's never been saved before.
    RegSetDword(windowKey.c_str(), "OpenedLast", 1);
}

// Returns the Market_<symbol> subkey currently flagged OpenedLast, or ""
// if none is set (fresh install / no market window ever opened yet).
std::string Settings_Market_GetOpenedLastKey() {
    HKEY hRoot;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, APP_REG_ROOT, 0, KEY_READ, &hRoot) != ERROR_SUCCESS)
        return "";

    const std::string prefix = std::string(MARKET_CLASS_NAME) + "_";
    std::string found;
    char subKeyName[256];
    DWORD index = 0;
    while (true) {
        DWORD nameSize = sizeof(subKeyName);
        if (RegEnumKeyExA(hRoot, index++, subKeyName, &nameSize, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        std::string name(subKeyName);
        if (!name.starts_with(prefix)) continue;
        if (RegGetDword(name.c_str(), "OpenedLast", 0) == 1) { found = name; break; }
    }
    RegCloseKey(hRoot);
    return found;
}

void Session_RestoreWindows(
    const std::function<void()>& StartDiamonds,
    const std::function<void()>& StartSettings,
    const std::function<void(const std::string&, int)>& StartMarket,
    const std::function<void()>& StartOrders,
    const std::function<void()>& StartDebugLog
) {
    INITCOMMONCONTROLSEX icex = { sizeof(icex), ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_USEREX_CLASSES };
    InitCommonControlsEx(&icex);

    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, SETTINGS_CLASS_NAME);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) return;

    auto windowClasses = RegReadMultiSz(hKey, "OpenWindows");
    RegCloseKey(hKey);

    for (const auto& cls : windowClasses) {
        if (cls == DIAMONDS_CLASS_NAME)  {
            StartDiamonds();
        }
        else if (cls == SETTINGS_CLASS_NAME)  {
            StartSettings();
        }
        else if (cls == ORDERS_CLASS_NAME)    {
            StartOrders();
        }
        else if (cls == DEBUGLOG_CLASS_NAME)  {
            StartDebugLog();
        }
        else if (cls == MARKET_CLASS_NAME) {
            std::string tsSaved = RegGetString(SETTINGS_CLASS_NAME, "OpenWindows_Market");
            if (tsSaved.empty()) {
                StartMarket("", 0);
            } else {
                size_t start = 0;
                std::string lastSym;
                while (start < tsSaved.length()) {
                    size_t end = tsSaved.find(' ', start);
                    if (end == std::string::npos) end = tsSaved.length();
                    std::string token = tsSaved.substr(start, end - start);
                    auto dot = token.find('.');
                    if (dot != std::string::npos) {
                        int conId = 0;
                        std::string idPart = token.substr(0, dot);
                        auto [ptr, ec] = std::from_chars(idPart.data(), idPart.data() + idPart.size(), conId);
                        if (ec == std::errc{} && ptr == idPart.data() + idPart.size() && conId > 0) {
                            std::string sym = token.substr(dot + 1);
                            if (!sym.empty()) {
                                lastSym = sym;
                                StartMarket(sym, conId);
                            }
                        }
                    }
                    start = end + 1;
                }
                if (!lastSym.empty())
                    Settings_Market_SetOpenedLast(std::string(MARKET_CLASS_NAME) + "_" + lastSym);
            }
        }
    }
}

// ── Credential Manager (secure username/password storage) ───────────────────
// Stores the IBKR Gateway/TWS login under a single generic credential entry
// in Windows Credential Manager, instead of the registry or plain text.
// CRED_PERSIST_LOCAL_MACHINE keeps it available across reboots on this
// machine only (not roamed), matching how the rest of the app's settings
// are scoped per-machine.

static const char* CRED_TARGET_NAME = "TWS_Gateway_Credentials";
static const char* OPENCLAW_CRED_TARGET = "OpenClaw_Hook_Token";

// Saves a single secret under `target`. Empty secret deletes the entry.
static bool Credentials_SaveSecret(const char* target, const std::string& secret) {
    if (secret.empty()) {
        return CredDeleteA(target, CRED_TYPE_GENERIC, 0) == TRUE || GetLastError() == ERROR_NOT_FOUND;
    }
    CREDENTIALA cred = {};
    cred.Type               = CRED_TYPE_GENERIC;
    cred.TargetName         = (LPSTR)target;
    cred.CredentialBlobSize = (DWORD)secret.size();
    cred.CredentialBlob     = (LPBYTE)secret.data();
    cred.Persist            = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName           = (LPSTR)"token";
    return CredWriteA(&cred, 0) == TRUE;
}

static bool Credentials_LoadSecret(const char* target, std::string& outSecret) {
    PCREDENTIALA pcred = nullptr;
    if (!CredReadA(target, CRED_TYPE_GENERIC, 0, &pcred) || !pcred)
        return false;
    if (pcred->CredentialBlob && pcred->CredentialBlobSize > 0) {
        outSecret.assign(reinterpret_cast<const char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
        SecureZeroMemory(pcred->CredentialBlob, pcred->CredentialBlobSize);
    } else {
        outSecret.clear();
    }
    CredFree(pcred);
    return true;
}

static bool Credentials_Save(const std::string& username, const std::string& password) {
    if (username.empty() && password.empty()) {
        return CredDeleteA(CRED_TARGET_NAME, CRED_TYPE_GENERIC, 0) == TRUE || GetLastError() == ERROR_NOT_FOUND;
    }

    CREDENTIALA cred = {};
    cred.Type               = CRED_TYPE_GENERIC;
    cred.TargetName         = (LPSTR)CRED_TARGET_NAME;
    cred.CredentialBlobSize = (DWORD)password.size();
    cred.CredentialBlob     = (LPBYTE)password.data();
    cred.Persist            = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName           = (LPSTR)username.c_str();

    return CredWriteA(&cred, 0) == TRUE;
}

static bool Credentials_Load(std::string& outUsername, std::string& outPassword) {
    PCREDENTIALA pcred = nullptr;
    if (!CredReadA(CRED_TARGET_NAME, CRED_TYPE_GENERIC, 0, &pcred) || !pcred)
        return false;

    outUsername = pcred->UserName ? pcred->UserName : "";
    if (pcred->CredentialBlob && pcred->CredentialBlobSize > 0) {
        outPassword.assign(reinterpret_cast<const char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
        SecureZeroMemory(pcred->CredentialBlob, pcred->CredentialBlobSize);
    } else {
        outPassword.clear();
    }

    CredFree(pcred);
    return true;
}
