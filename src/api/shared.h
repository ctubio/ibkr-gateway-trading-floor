#pragma once

#include <nlohmann/json.hpp>
using json = nlohmann::json;

static std::string EditText(HWND hWnd) {
    if (!hWnd) return {};
    int length = GetWindowTextLengthA(hWnd);
    if (length <= 0) return {};

    std::string text(static_cast<size_t>(length) + 1, '\0');
    int copied = GetWindowTextA(hWnd, text.data(), length + 1);
    text.resize(static_cast<size_t>(copied));
    return text;
}

static double EditNum(HWND hWnd) {
    if (!hWnd) return 0.0;
    std::string text = EditText(hWnd);
    if (text.empty()) return 0.0;
    char* end = nullptr;
    double val = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(val)) return 0.0;
    return val;
}

static bool IsAllowedNumericEditCharacter(WPARAM wParam) {
    return (wParam >= '0' && wParam <= '9') ||
           wParam == '.' || wParam == '+' || wParam == '-' ||
           wParam == VK_BACK;
}

// Call this on every window after creating it
void ApplyDarkModeToAllWindows() {
    // Enumerate all top-level windows owned by this process
    EnumWindows([](HWND hWnd, LPARAM) -> BOOL {
        DWORD pid;
        GetWindowThreadProcessId(hWnd, &pid);
        if (pid == GetCurrentProcessId()) {
            ApplyDarkMode(hWnd);
            RedrawWindow(hWnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        }
        return TRUE;
    }, 0);
}

static bool HasStoredDarkModePreference() {
    std::string settingsPath = std::format("{}\\{}", APP_REG_ROOT, SETTINGS_CLASS_NAME);
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, settingsPath.c_str(), 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return false;

    DWORD type = 0;
    DWORD size = 0;
    LSTATUS status = RegQueryValueExA(hKey, "DarkMode", NULL, &type, NULL, &size);
    RegCloseKey(hKey);
    return status == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD);
}

static void UpdateDarkModeSettingCheckbox(bool checked);

static void SyncDarkModeFromWindows() {
    if (HasStoredDarkModePreference()) return;

    DWORD appsUseLightTheme = 1;
    DWORD valueSize = sizeof(appsUseLightTheme);
    LSTATUS status = RegGetValueA(
        HKEY_CURRENT_USER,
        "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        "AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        NULL,
        &appsUseLightTheme,
        &valueSize);
    if (status != ERROR_SUCCESS) return;

    bool windowsDarkMode = (appsUseLightTheme == 0);
    if (darkMode == windowsDarkMode) return;
    darkMode = windowsDarkMode;
    UpdateDarkModeSettingCheckbox(darkMode);
    ApplyDarkModeToAllWindows();
}

static NOTIFYICONDATAW nid = { 0 };
static UINT taskbarCreatedMessage = 0;

// glyph: E767 = Volume on (Segoe MDL2 Assets)
static const wchar_t SPEAKER_GLYPH[] = L"\uE767";
// glyph: E708 = QuietHours on (Segoe MDL2 Assets)
static const wchar_t MOON_GLYPH[] = L"\uE708";

enum MoonMode : int {
    MOON_SMART_GTC      = 0, // gray:   SMART, GTC, with stop and profit
    MOON_MAX_REBATE_GTC = 1, // white:  SMART MaxRebate, GTC, with stop and profit
    MOON_SMART_DAY      = 2, // yellow: SMART, DAY (overnight), no stop or profit
};

inline int g_moonMode = MOON_SMART_GTC;

static const char* MoonMode_Algorithm(int mode) {
    return (mode == MOON_MAX_REBATE_GTC) ? "SMART MaxRebate" : "SMART";
}
// glyph: E72E = Lock on (Segoe MDL2 Assets)
static const wchar_t LOCK_GLYPH[] = L"\uE72E";
// glyph: E7C1 = Flag on (Segoe MDL2 Assets)
static const wchar_t FLAG_GLYPH[] = L"\uE7C1";

// glyph: EC43 = MobLocation on (Segoe MDL2 Assets)
static const wchar_t LOCATE_GLYPH[] = L"\uEC43";

// ─── Lock hotkeys ──────────────────────────────────────────────────
static bool lockHotkeys = false;

// ── Debounced window-position save ───────────────────────────────────────────
// WM_MOVE/WM_SIZE fire continuously during drag/resize; coalesce into a single
// registry write after movement stops. WM_DESTROY saves immediately.
#define TIMER_SAVE_WINPOS        6021
#define SAVE_WINPOS_DEBOUNCE_MS  400

// Force the MinGW linker to keep riched20.dll when compiling with -static
extern "C" __declspec(dllimport) long __stdcall CreateTextServices(void*, void*, void*);
static const void* force_riched20_link = (void*)CreateTextServices;

// ── Global TWS API instance ───────────────────────────────────────────────────────────
TradingAPI& api() {
    static TradingAPI* TWS_API = new TradingAPI();
    return *TWS_API;
}

static void MoonMode_Load() {
    DWORD raw = RegGetDword(SETTINGS_CLASS_NAME, "MoonMode", MOON_SMART_GTC);
    g_moonMode = (raw <= MOON_SMART_DAY) ? static_cast<int>(raw) : MOON_SMART_GTC;
    api().setSmartRoutingAlgorithm(MoonMode_Algorithm(g_moonMode));
}

static void MoonMode_Set(int mode) {
    if (mode < MOON_SMART_GTC || mode > MOON_SMART_DAY) mode = MOON_SMART_GTC;
    g_moonMode = mode;
    RegSetDword(SETTINGS_CLASS_NAME, "MoonMode", static_cast<DWORD>(mode));
    api().setSmartRoutingAlgorithm(MoonMode_Algorithm(mode));
    api().model().markDirty(Topic::MoonMode);
}

static void MoonMode_Cycle() {
    MoonMode_Set((g_moonMode + 1) % 3);
}

void StartOrders();

static void SubmitUnsentOrderAsync(int conId, std::string symbol, std::string side,
                                   bool isOvernight, double quantity, double price,
                                   double stopPrice, double stopPriceAwayFrom, double profitPrice) {
    UiDispatcher::instance().post([conId, symbol = std::move(symbol), side = std::move(side),
                                   isOvernight, quantity, price, stopPrice, stopPriceAwayFrom, profitPrice]() {
        StartOrders();
        api().submitOrder(conId, symbol, side, isOvernight, quantity, price,
                          stopPrice, stopPriceAwayFrom, profitPrice, false);
    });
}

// ── Global Account Summary ───────────────────────────────────────────────────────────
static double NetLiquidation = 0.0;

struct MarketOrderRow {
    int    orderId       = 0;
    int    parentId      = 0;
    HWND   hPriceEdit    = NULL;
    HWND   hQtyEdit      = NULL;
    HWND   hTotalLabel   = NULL;   // bottom-right of Qty: notional value hint
    HWND   hQtyTifLabel  = NULL;   // top-left of Qty: time-in-force hint
    bool   partialFill   = false;
    double originalQty   = 0.0;
    double trailStopPrice = 0.0;
    std::string action;      // "BUY" or "SELL", drives price-edit background + hint colors
    std::string orderType;
    std::string tif;
};

// Lightweight snapshot of one currently-open (editable) order for this
// window's conId, used only to render the bold "open orders" rows at the
// top of hExecList (see Market_RefreshExec). Read-only, unlike
// MarketOrderRow it has no edit controls.
struct MarketOpenOrderSummary {
    int orderId = 0;
    std::string action;
    std::string status;   // "BUY" or "SELL"
    std::string orderType;
    double totalQty   = 0.0;
    double price = 0.0;
    double trailStopPrice = 0.0;
};

struct TsState {
    bool isForex = false;
    int priceDec = 2;
    bool compactBar() const { return isOvernight; }
    Model::Token connectionToken;
    Model::Token alertsToken;
    Model::Token ttsVoiceToken;
    Model::Token moonModeToken;
    Model::Token executionsToken;
    Model::Token quoteToken;
    Model::Token pnlToken;
    Model::Token ordersToken;
    Model::Token ticksToken;
    Model::Token bookToken;

    HWND hWnd = nullptr;
    HWND hTsList = NULL;
    HWND hTsListF100 = NULL;
    HWND hTsListF1000 = NULL;
    HWND hL2List = NULL;
    HWND hExecList = NULL;   // Executions list (far left, beside L2)

    // ── Level 2 visual data (mirrors the 12 list rows) ───────────────────────
    double    l2Price[12]     = {};
    double    l2Size[12]      = {};
    ULONGLONG l2TickAt[12] = {};      // GetTickCount64() of last trade at this row's price

    bool isOvernight = false;
    std::string symbol;
    int conId = 0;
    std::string titlebar;
    std::string exchange;

    // ── Level 1 quote ─────────────────────────────
    TradingAPI::L1Book l1Info;

    // ── Paint limiter ─────────────────────────────────────────────────────────
    bool marketHdrDirty = false;

    // ── Portfolio snapshot ────────────────────────────────────────────────────
    double position = 0.0;
    double avgPrice = 0.0;
    
    // ── PnL State ─────────────────────────────────────────────────────────────
    double dailyPnL = 0.0;
    double unrealizedPnL = 0.0;

    // ── Volume / print-frequency tracking (tick-by-tick) ─────────────────────
    RollingRateTracker volRate;

    // ── TTS state ─────────────────────────────────────────────────────────────
    // Speech goes through the shared SharedTtsEngine (shared.h) now, this
    // window just tracks whether it currently holds a reference to it.
    bool      ttsOn        = false;
    bool      minimized    = false;

    // ── Splitter state ────────────────────────────────────────────────────────
    float splitY     = 0.5f;   // right column: hTsListF100 (top) / hTsListF1000 (bottom)
    float splitYExec = 0.54f;   // far-left column: hL2List (top) / hExecList (bottom)
    int dragMode = 0;          // 0 = none, 1 = right column splitter, 2 = L2/Exec splitter
    int scrollListSizes[4][2] = { { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 } };

    // ── Hit-test rect for the large "last price" display (click to toggle TTS) ─
    RECT lastPriceRect = { 0, 0, 0, 0 };
    RECT flagRect      = { 0, 0, 0, 0 };
    RECT locateRect    = { 0, 0, 0, 0 };
    RECT speakerRect   = { 0, 0, 0, 0 };
    RECT moonRect      = { 0, 0, 0, 0 };

    // ── Alerts ────────────────────────────────────────────────────────────────
    bool hasAlert = false;   // true if this symbol has an Alert Up/Down set, colors the flag icon yellow

    int lastTimeSec = 0;

    // ── Order entry bar ───────────────────────────────────────────────────────
    HWND  hOrderLabel       = NULL;
    HWND  hOrderPrice       = NULL;
    HWND  hOrderStopPrice   = NULL;
    HWND  hOrderProfitPrice = NULL;
    HWND  hOrderQty         = NULL;
    HWND  hTotalQtyLabel    = NULL;
    HWND  hTotalLabel       = NULL; // right of hOrderLabel: Notional value only
     // Hint overlays: transparent 12pt labels painted on top of the price/qty/
     // stop/profit inputs, corner-anchored. Input itself stays untouched,
     // still centered / fully editable underneath.
    HWND  hProfitLossPercentLabel        = NULL; // bottom-left of hOrderPrice: lossPct% \n lossDollars R
    HWND  hProfitLossValueLabel      = NULL; // bottom-right of hOrderPrice: profitPct% \n profitDollars P
    HWND  hRRLabel          = NULL; // bottom-left of hOrderProfitPrice: risk/reward ratio (x#.##)
    HWND  hOptQtyLabel      = NULL; // bottom-left of hOrderQty: riskPct% \n optQty Q
    HWND  hOptStopLabel     = NULL; // bottom-right of hOrderStopPrice: riskPct% \n optStop S
    HWND  hOptStopTarget    = NULL;
    HWND  hOptProfitTarget  = NULL;
    COLORREF rrColor        = COINS_CLR_ORANGE;
    COLORREF optQtyColor    = COINS_CLR_GRAY;
    COLORREF optStopColor   = COINS_CLR_GRAY;
    bool  orderBarVisible   = false;
    std::string orderSide;   // "BUY" or "SELL"
    ULONGLONG focusNewOrderUntil = 0;

    // ── Editable orders panel (bottom of hTsList column) ──────────────────────
    std::vector<MarketOrderRow> orderRows;

    // ── Open-orders summary feeding hExecList's bold rows ─────────────────────
    std::vector<MarketOpenOrderSummary> openOrdersSummary;
    std::string execSignature;

    Sparkline sparkline;
    
    // ── Cached header double-buffer (avoids CreateCompatibleDC/Bitmap every paint) ──
    unique_hbitmap hbmHeader;
    unique_hdc hdcHeaderMem;
    int headerBmpW = 0;

    struct L2PaintFrame {
        RECT cl = {};
        double maxSize = 0.0;
        double avg = 0.0;
        ULONGLONG now = 0;
    } l2PaintFrame;

    CaptionCache caption;
};
// ── Market Windows States ─────────────────────
static std::unordered_map<HWND, TsState*> marketStates;

// ── Text Labels ───────────────────────────────────────────────────────────
static bool SetWindowTextAIfChanged(HWND hWnd, const std::string& newText) {
    if (!hWnd) return false;
    if (EditText(hWnd) == newText) return false;
    SetWindowTextA(hWnd, newText.c_str());
    InvalidateRect(hWnd, NULL, TRUE);
    return true;
}

static bool SetWindowTextWIfChanged(HWND hWnd, const std::wstring& newText) {
    if (!hWnd) return false;
    const int length = GetWindowTextLengthW(hWnd);
    if (length < 0) return false;
    std::wstring current(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(hWnd, current.data(), length + 1);
    current.resize(static_cast<size_t>(std::max(0, copied)));
    if (current == newText) return false;
    SetWindowTextW(hWnd, newText.c_str());
    InvalidateRect(hWnd, NULL, TRUE);
    return true;
}

static std::string FormatFixed(double value, int decimals, bool alwaysSign = false) {
    if (!std::isfinite(value)) return "--";
    int needed = std::snprintf(nullptr, 0, alwaysSign ? "%+.*f" : "%.*f", decimals, value);
    if (needed <= 0) return "--";
    if (needed < 64) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), alwaysSign ? "%+.*f" : "%.*f", decimals, value);
        return std::string(buf, static_cast<size_t>(needed));
    }
    std::string out(static_cast<size_t>(needed) + 1, '\0');
    std::snprintf(out.data(), out.size(), alwaysSign ? "%+.*f" : "%.*f", decimals, value);
    out.resize(static_cast<size_t>(needed));
    return out;
}

// ── Sparklines ───────────────────────────────────────────────────────────

void InitDarkBrushes() {
    if (hDarkBrush) return;
    hDarkBrush.reset(CreateSolidBrush(DM_BG));
    hLightBrush     = GetSysColorBrush(COLOR_BTNFACE);
    hDarkBrush2.reset(CreateSolidBrush(DM_BG2));
    hBrushDarkGreen.reset(CreateSolidBrush(COINS_BG_DARK_GREEN));
    hBrushDarkRed.reset(CreateSolidBrush(COINS_BG_DARK_RED));
    hBrushGreen.reset(CreateSolidBrush(COINS_CLR_GREEN));
    hBrushRed.reset(CreateSolidBrush(COINS_CLR_RED));
    hGrayBrush.reset(CreateSolidBrush(RGB(45, 45, 45)));
    hLightBrushBg   = GetSysColorBrush(COLOR_WINDOW);
    hLightBrushBg2.reset(CreateSolidBrush(RGB(245,245,245)));
    hBorderBrush.reset(CreateSolidBrush(DM_BORDER));
    
    hBorderPenLight.reset(CreatePen(PS_SOLID, 1, RGB(200,200,200)));
    hBorderPen.reset(CreatePen(PS_SOLID, 1, DM_BORDER));

    static GdiplusLifetime gdiplusLifetime;

    sparkColors[0] = Gdiplus::Color(178, 1, 166, 1);   // Green
    sparkColors[1] = Gdiplus::Color(178, 255, 165, 0); // Orange
    sparkColors[2] = Gdiplus::Color(178, 255, 0, 0);    // Red
    sparkColorsMini[0] = Gdiplus::Color(200, 1, 166, 1);   // Green
    sparkColorsMini[1] = Gdiplus::Color(200, 255, 165, 0); // Orange
    sparkColorsMini[2] = Gdiplus::Color(200, 255, 0, 0);    // Red
}

void SetWindowTaskbarId(HWND hWnd, const wchar_t* id) {
    IPropertyStore* pps = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(hWnd, IID_PPV_ARGS(&pps))) && pps) {
        PROPVARIANT pv{};
        if (SUCCEEDED(InitPropVariantFromString(id, &pv))) {
            pps->SetValue(PKEY_AppUserModel_ID, pv);
            pps->Commit();
            PropVariantClear(&pv);
        }
        pps->Release();
    }
}


static HWND CreateHiddenTaskbarOwner() {
    return CreateWindowExA(
        0, "STATIC", "", WS_POPUP,
        0, 0, 0, 0,
        NULL, NULL, GetModuleHandle(NULL), NULL);
}

HWND StartGenericWindow(const char* className, const char* title, const wchar_t* taskbarId, int defaultW, int defaultH, HINSTANCE hInst = NULL, const std::string& windowKey = "", LPVOID lpParam = NULL) {
    bool allowIsolatedInstances = (strcmp(className, ALERT_NOTIFY_CLASS_NAME) == 0);
    bool allowInstancesBySymbol = !windowKey.empty() && windowKey != className;
    
    HWND hWnd = NULL;

    if (!allowIsolatedInstances) {
        if (allowInstancesBySymbol) {
            for (const auto& [h, st] : marketStates) {
                if (st && (std::string(MARKET_CLASS_NAME) + "_" + st->symbol == windowKey)) {
                    hWnd = h;
                    break;
                }
            }
        } else {
            hWnd = FindWindowA(className, NULL);
        }

        if (hWnd && IsWindow(hWnd)) {
            if (IsIconic(hWnd)) {
                ShowWindow(hWnd, SW_RESTORE);
            } else {
                ShowWindow(hWnd, SW_SHOW);
            }
            SetForegroundWindow(hWnd);
            SetActiveWindow(hWnd);
            SetFocus(hWnd);
            return hWnd;
        }
    }

    int w = defaultW, h = defaultH;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    
    LoadWinPosition(allowInstancesBySymbol ? windowKey.c_str() : className, x, y, w, h);

    HWND hWndParent = NULL;
    HWND hHiddenOwner = NULL;
    DWORD dwStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
    if (hInst) { // coins window
        hWnd = CreateWindow(className, title, dwStyle, x, y, w, h, NULL, NULL, hInst, lpParam);
        if (hWnd) UpdateWindow(hWnd);
    } else {
        DWORD dwExStyle = WS_EX_APPWINDOW;
        if (strcmp(className, ORDERS_CLASS_NAME)    == 0
         || strcmp(className, DIAMONDS_CLASS_NAME)  == 0
        ) {
            dwStyle = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        }
        if (strcmp(className, ORDERS_CLASS_NAME)    == 0
         || strcmp(className, DIAMONDS_CLASS_NAME)  == 0
         || strcmp(className, MARKET_CLASS_NAME)    == 0
        ) {
            hHiddenOwner = CreateHiddenTaskbarOwner();
            if (hHiddenOwner) {
                dwExStyle = 0;
                hWndParent = hHiddenOwner;
            }
        }
        if (strcmp(className, DEBUGLOG_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_TOPMOST;
            dwStyle   = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        }
        if (strcmp(className, LOCK_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
            dwStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
        }
        if (strcmp(className, ALERT_NOTIFY_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_APPWINDOW;
            dwStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        }
        if (strcmp(className, ALERTS_EDITOR_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
            dwStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
        }
        if (strcmp(className, COINS_EXCHANGE_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
            dwStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
            hWndParent = FindWindowA(COINS_CLASS_NAME, NULL);
        }
        if (strcmp(className, SETTINGS_CLASS_NAME) == 0) {
            dwExStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
            dwStyle   = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
            hHiddenOwner = CreateHiddenTaskbarOwner();
            hWndParent = hHiddenOwner;
        }

        hWnd = CreateWindowExA(dwExStyle, className, title, dwStyle, x, y, w, h, hWndParent, NULL, GetModuleHandle(NULL), lpParam);
        if (hHiddenOwner) {
            if (hWnd)
                SetPropA(hWnd, "HiddenTaskbarOwner", (HANDLE)hHiddenOwner);
            else
                DestroyWindow(hHiddenOwner);
        }
    }

    if (hWnd && !hWndParent)
       SetWindowTaskbarId(hWnd, taskbarId);
        
    return hWnd;
}

HICON CreateGrayIcon(HICON hOriginal) {
    ICONINFO ii{};
    if (!hOriginal || !GetIconInfo(hOriginal, &ii)) return nullptr;
    unique_hbitmap sourceColor(ii.hbmColor);
    unique_hbitmap sourceMask(ii.hbmMask);

    struct ScreenDC {
        HDC hdc = GetDC(nullptr);
        ~ScreenDC() { if (hdc) ReleaseDC(nullptr, hdc); }
    } screen;
    if (!screen.hdc) return nullptr;
    unique_hbitmap hbmGray;
    unique_hdc hdcMem(CreateCompatibleDC(screen.hdc));
    if (!hdcMem) return nullptr;

    BITMAP bm = {};
    if (!ii.hbmColor || GetObject(ii.hbmColor, sizeof(bm), &bm) != sizeof(bm)) return nullptr;
    if (bm.bmWidth <= 0 || bm.bmHeight <= 0) return nullptr;
    const size_t pixelCount = static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight);
    if (pixelCount > 1024 * 1024) return nullptr;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = bm.bmWidth;
    bmi.bmiHeader.biHeight      = -bm.bmHeight;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    hbmGray.reset(CreateDIBSection(screen.hdc, &bmi, DIB_RGB_COLORS, &dibBits, NULL, 0));
    if (!hbmGray || !dibBits) return nullptr;
    std::memset(dibBits, 0, pixelCount * sizeof(DWORD));

    HGDIOBJ hbmOld = SelectObject(hdcMem.get(), hbmGray.get());
    if (!hbmOld || hbmOld == HGDI_ERROR) return nullptr;

    DrawIconEx(hdcMem.get(), 0, 0, hOriginal, bm.bmWidth, bm.bmHeight, 0, NULL, DI_NORMAL);
    SelectObject(hdcMem.get(), hbmOld);

    std::vector<DWORD> pixels(pixelCount);
    if (GetDIBits(hdcMem.get(), hbmGray.get(), 0, bm.bmHeight, pixels.data(), &bmi, DIB_RGB_COLORS) == 0)
        return nullptr;

    for (auto& px : pixels) {
        BYTE r = (px >> 16) & 0xFF;
        BYTE g = (px >>  8) & 0xFF;
        BYTE b =  px        & 0xFF;
        BYTE a = (px >> 24) & 0xFF;
        BYTE gray = (BYTE)(0.299f * r + 0.587f * g + 0.114f * b);
        px = ((a / 2) << 24) | (gray << 16) | (gray << 8) | gray;
    }

    if (SetDIBits(hdcMem.get(), hbmGray.get(), 0, bm.bmHeight, pixels.data(), &bmi, DIB_RGB_COLORS) == 0)
        return nullptr;

    ICONINFO iiGray = { TRUE, ii.xHotspot, ii.yHotspot, ii.hbmMask, hbmGray.get() };
    HICON hGray = CreateIconIndirect(&iiGray);

    return hGray;
}
static unique_hfont Coins_MakeMDL2Font(int ptSize) {
    HDC hdc = GetDC(NULL);
    if (!hdc) throw std::runtime_error("Failed to acquire a device context for the icon font");
    int h   = -MulDiv(ptSize, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    ReleaseDC(NULL, hdc);
    unique_hfont font(CreateFontW(h, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe MDL2 Assets"));
    if (!font) throw std::runtime_error("Failed to create the icon font");
    return font;
}

static unique_hfont hFont_Icons;

class ScopedFont {
    unique_hfont hFont;

public:
    bool Init(int ptSize, bool bold, const char* family = "Proxima Nova") {
        HDC hdc = GetDC(NULL);
        if (!hdc) return false;
        int h = -MulDiv(ptSize, GetDeviceCaps(hdc, LOGPIXELSY), 72);
        ReleaseDC(NULL, hdc);

        hFont.reset(CreateFontA(
            h, 0, 0, 0,
            bold ? FW_BOLD : FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, family
        ));
        return static_cast<bool>(hFont);
    }

    HFONT get() const { return hFont.get(); }
    operator HFONT() const { return get(); }
};

static ScopedFont hFont11pt;
static ScopedFont hFont11ptbold;
static ScopedFont hFont12pt;
static ScopedFont hFont12ptbold;
static ScopedFont hFont14pt;
static ScopedFont hFont14ptbold;
static ScopedFont hFont16pt;
static ScopedFont hFont16ptbold;
static ScopedFont hFont21ptbold;

void InitFonts() {
    if (!hFont_Icons) hFont_Icons = Coins_MakeMDL2Font(11);
    const bool created =
        hFont11pt.Init(11, false) &&
        hFont11ptbold.Init(11, true) &&
        hFont12pt.Init(12, false) &&
        hFont12ptbold.Init(12, true) &&
        hFont14pt.Init(14, false) &&
        hFont14ptbold.Init(14, true) &&
        hFont16pt.Init(16, false) &&
        hFont16ptbold.Init(16, true) &&
        hFont21ptbold.Init(21, true);
    if (!created) throw std::runtime_error("Failed to create application fonts");
}

static HWND Ctl(HWND parent, const char* cls, const char* text, DWORD style,
                int x, int y, int w, int h, UINT_PTR id = 0,
                HFONT font = nullptr, DWORD ex = 0) {
    HWND control = CreateWindowExA(ex, cls, text, style, x, y, w, h,
                                   parent, (HMENU)id, GetModuleHandle(NULL), NULL);
    if (font) SendMessage(control, WM_SETFONT, (WPARAM)font, TRUE);
    return control;
}

// Suppresses WM_ERASEBKGND on list views so custom-draw repaints stay flicker-free.
// (Previously also handled Ctrl+MouseWheel zoom, that feature has been removed;
// this proc now only keeps the zero-flicker background-erase suppression.)
LRESULT CALLBACK ListViewNoFlickerProc(HWND hList, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (uMsg == WM_SIZE) {
        LRESULT res = DefSubclassProc(hList, uMsg, wParam, lParam);
        RedrawWindow(hList, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
        return res;
    }

    if (uMsg == WM_ERASEBKGND) {
        // Don't erase the whole client area (that's what flickers), but DO paint
        // empty regions, otherwise scrolling leaves stale pixels behind.
        HDC hdc = (HDC)wParam;
        RECT rc;
        GetClientRect(hList, &rc);
        HBRUSH hBr = (HBRUSH)GetStockObject(DC_BRUSH);
        COLORREF bkColor = ListView_GetBkColor(hList);
        if (bkColor == CLR_NONE) bkColor = darkMode ? DM_BG : GetSysColor(COLOR_WINDOW);
        SetDCBrushColor(hdc, bkColor);

        HWND hHeader = ListView_GetHeader(hList);
        int columnCount = hHeader ? Header_GetItemCount(hHeader) : 0;
        RECT headerItemRect = {};
        if (columnCount > 0 && Header_GetItemRect(hHeader, columnCount - 1, &headerItemRect) &&
            headerItemRect.right < rc.right) {
            RECT rightStrip = { std::max(0, (int)headerItemRect.right), rc.top, rc.right, rc.bottom };
            FillRect(hdc, &rightStrip, hBr);
        }

        int count = ListView_GetItemCount(hList);
        if (count > 0) {
            RECT ri = {};
            ri.left = LVIR_BOUNDS;
            if (ListView_GetItemRect(hList, count - 1, &ri, LVIR_BOUNDS))
                rc.top = std::max(rc.top, ri.bottom);
        }
        if (rc.top < rc.bottom) {
            FillRect(hdc, &rc, hBr);
        }
        return 1;
    }
    if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hList, ListViewNoFlickerProc, uIdSubclass);
    }
    return DefSubclassProc(hList, uMsg, wParam, lParam);
}

static LRESULT CALLBACK ListViewForwardKey_SubclassProc(HWND hList, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (uMsg == WM_KEYDOWN) {
        HWND hParent = GetParent(hList);
        // Forward to parent. If the parent handles the key (returns 0), we consume it here.
        if (hParent && SendMessage(hParent, WM_KEYDOWN, wParam, lParam) == 0) {
            return 0; 
        }
    }
    
    if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hList, ListViewForwardKey_SubclassProc, uIdSubclass);
    }
    
    if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hList, ListViewNoFlickerProc, uIdSubclass);
    }
    return DefSubclassProc(hList, uMsg, wParam, lParam);
}

std::unordered_map<std::string, HICON> offlineIcons;
std::unordered_map<std::string, HICON> onlineIcons;

void RegisterWindowClass(HINSTANCE hInst, WNDPROC WndProc, const char* className, int iconId, bool isPopup = false) {
    InitDarkBrushes();
    HICON& offlineIcon = offlineIcons[std::string(className)];
    HICON& onlineIcon  = onlineIcons[std::string(className)];
    if (onlineIcon) DestroyIcon(onlineIcon);
    if (offlineIcon) DestroyIcon(offlineIcon);
    onlineIcon  = (HICON)LoadImage(hInst, MAKEINTRESOURCE(iconId), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    offlineIcon = CreateGrayIcon(onlineIcon);
    WNDCLASS wc = { 0 };
    wc.style         = (strcmp(className, DIAMONDS_CLASS_NAME) == 0 ||
                        strcmp(className, TICKERTAPE_CLASS_NAME) == 0) ? CS_DBLCLKS : 0;
    wc.lpfnWndProc   = WndProc;
    wc.lpszClassName = className;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hInstance     = isPopup ? GetModuleHandle(NULL) : hInst;
    wc.hIcon         = onlineIcon;
    RegisterClass(&wc);
}

static void PaintGroupBox(HWND hCtrl, HDC hdc) {
    RECT rc;
    GetClientRect(hCtrl, &rc);

    const COLORREF textClr = darkMode ? RGB(255, 255, 255) : GetSysColor(COLOR_WINDOWTEXT);
    FillRect(hdc, &rc, darkMode ? hDarkBrush : (HBRUSH)(COLOR_BTNFACE + 1));

    TCHAR text[256];
    int len = GetWindowText(hCtrl, text, 256);

    HFONT hFont = (HFONT)SendMessage(hCtrl, WM_GETFONT, 0, 0);
    if (!hFont) hFont = hFont11pt.get();
    HGDIOBJ hOldFont = SelectObject(hdc, hFont);

    SIZE textSize = {0};
    if (len > 0) GetTextExtentPoint32(hdc, text, len, &textSize);
    else         textSize.cy = 14;

    RECT textRect = { rc.left + 9, rc.top, rc.left + 9 + textSize.cx + 8, rc.top + textSize.cy };

    int saved = SaveDC(hdc);
    if (len > 0)
        ExcludeClipRect(hdc, textRect.left, textRect.top, textRect.right, textRect.bottom);

    HPEN pen = darkMode ? hBorderPen : hBorderPenLight;
    SelectObject(hdc, pen);
    SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, rc.left, rc.top + (textSize.cy / 2), rc.right, rc.bottom);
    RestoreDC(hdc, saved);

    if (len > 0) {
        SetTextColor(hdc, textClr);
        SetBkMode(hdc, TRANSPARENT);
        RECT drawRect = textRect;
        drawRect.left += 2;
        DrawText(hdc, text, len, &drawRect, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(hdc, hOldFont);
}

static LRESULT CALLBACK DarkGroupBoxSubclassProc(HWND hCtrl, UINT msg, WPARAM wParam, LPARAM lParam,
                                                 UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hCtrl, &ps);
            PaintGroupBox(hCtrl, hdc);
            EndPaint(hCtrl, &ps);
            return 0;
        }

        case WM_PRINTCLIENT:
            PaintGroupBox(hCtrl, (HDC)wParam);
            return 0;

        // Messages for which the stock themed BUTTON paints itself directly
        // (GetDC, no WM_PAINT). Let it do its work, then paint over it.
        case WM_SETTEXT:
        case WM_SETFONT:
        case WM_ENABLE:
        case WM_THEMECHANGED:
        case WM_UPDATEUISTATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_STYLECHANGED:
        case BM_SETSTATE: {
            LRESULT res = DefSubclassProc(hCtrl, msg, wParam, lParam);
            InvalidateRect(hCtrl, NULL, TRUE);
            UpdateWindow(hCtrl);
            return res;
        }

        case WM_NCDESTROY:
            RemoveWindowSubclass(hCtrl, DarkGroupBoxSubclassProc, uIdSubclass);
            break;
    }
    return DefSubclassProc(hCtrl, msg, wParam, lParam);
}

static HWND GroupBox(HWND parent, const char* text, int x, int y, int w, int h,
                     UINT_PTR subclassId = 1, DWORD style = 0) {
    HWND group = Ctl(parent, "BUTTON", text, WS_CHILD | WS_VISIBLE | BS_GROUPBOX | style,
                     x, y, w, h, 0, hFont11pt.get());
    SetWindowSubclass(group, DarkGroupBoxSubclassProc, subclassId, 0);
    return group;
}

LRESULT HandleDarkModeMessages(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ERASEBKGND: {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hWnd, &rc);
            FillRect(hdc, &rc, darkMode ? hDarkBrush : (HBRUSH)(COLOR_BTNFACE + 1));
            return 1;
        }
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORSTATIC: {
            if (!darkMode) return 0;
            SetTextColor((HDC)wParam, DM_TEXT);
            SetBkColor((HDC)wParam, DM_BG);
            return (LRESULT)hDarkBrush.get();
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (!darkMode) return 0;
            SetTextColor((HDC)wParam, DM_TEXT);
            SetBkColor((HDC)wParam, DM_BG2);
            return (LRESULT)hDarkBrush2.get();
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)lParam;
            if (dis->CtlType != ODT_BUTTON) return 0;

            bool pressed  = (dis->itemState & ODS_SELECTED);
            bool disabled = (dis->itemState & ODS_DISABLED);
            bool focused  = (dis->itemState & ODS_FOCUS);

            // 1. Modern, softer background colors
            COLORREF bgColor = darkMode 
                ? (pressed ? RGB(75, 75, 75) : RGB(45, 45, 45))
                : (pressed ? RGB(210, 210, 210) : RGB(240, 240, 240));

            // 2. Subtle border colors that blend smoothly
            COLORREF borderColor = darkMode 
                ? (pressed ? RGB(100, 100, 100) : RGB(65, 65, 65))
                : (pressed ? RGB(180, 180, 180) : RGB(215, 215, 215));

            COLORREF textColor = disabled 
                ? (darkMode ? RGB(120, 120, 120) : RGB(160, 160, 160)) 
                : (darkMode ? DM_TEXT : LM_TEXT);

            // --- Fill Background ---
            unique_hbrush hBg(CreateSolidBrush(bgColor));
            if (hBg) FillRect(dis->hDC, &dis->rcItem, hBg.get());

            // --- Draw Subtle Border ---
            unique_hpen hPen(CreatePen(PS_SOLID, 1, borderColor));
            HPEN hOld = hPen ? (HPEN)SelectObject(dis->hDC, hPen.get()) : nullptr;
            HGDIOBJ hOldBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
            if (hPen && hOld && hOld != HGDI_ERROR) {
                Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
                SelectObject(dis->hDC, hOld);
            }
            if (hOldBrush && hOldBrush != HGDI_ERROR) SelectObject(dis->hDC, hOldBrush);

            // --- Draw Icon or Text ---
            // Icon buttons store their handle via SetProp; text buttons return NULL.
            HICON hIcon = (HICON)GetProp(dis->hwndItem, "hIcon");
            if (hIcon) {
                // Centre the 24×24 icon inside the button rect, nudge 1px on press
                int iconW = 24, iconH = 24;
                int ix = dis->rcItem.left + ((dis->rcItem.right  - dis->rcItem.left) - iconW) / 2 + (pressed ? 1 : 0);
                int iy = dis->rcItem.top  + ((dis->rcItem.bottom - dis->rcItem.top)  - iconH) / 2 + (pressed ? 1 : 0);
                DrawIconEx(dis->hDC, ix, iy, hIcon, iconW, iconH, 0, NULL, DI_NORMAL);
            } else {
                wchar_t text[128] = {};
                GetWindowTextW(dis->hwndItem, text, sizeof(text)/sizeof(wchar_t));
                SetTextColor(dis->hDC, textColor);
                SetBkMode(dis->hDC, TRANSPARENT);
                DrawTextW(dis->hDC, text, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            // --- Modern Focus Indicator ---
            // DrawFocusRect draws an ugly black/white dotted line. 
            // This draws a subtle inner border instead when focused (optional).
            if (focused && !pressed) {
                RECT rcFocus = dis->rcItem;
                InflateRect(&rcFocus, -2, -2); // shrink by 2 pixels
                unique_hpen hFocusPen(CreatePen(PS_DOT, 1, darkMode ? RGB(100, 100, 100) : RGB(170, 170, 170)));
                HPEN hOldFocus = hFocusPen ? (HPEN)SelectObject(dis->hDC, hFocusPen.get()) : nullptr;
                HGDIOBJ hOldFocusBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
                if (hFocusPen && hOldFocus && hOldFocus != HGDI_ERROR &&
                    hOldFocusBrush && hOldFocusBrush != HGDI_ERROR) {
                    Rectangle(dis->hDC, rcFocus.left, rcFocus.top, rcFocus.right, rcFocus.bottom);
                }
                if (hOldFocusBrush && hOldFocusBrush != HGDI_ERROR)
                    SelectObject(dis->hDC, hOldFocusBrush);
                if (hFocusPen && hOldFocus && hOldFocus != HGDI_ERROR)
                    SelectObject(dis->hDC, hOldFocus);
            }

            return TRUE;
        }
    }
    return 0;
}

LRESULT HandleCommonMessages(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            char className[256] = {};
            GetClassNameA(hWnd, className, sizeof(className));

            const auto& iconMap = api().isConnected() ? onlineIcons : offlineIcons;
            auto iconIt = iconMap.find(std::string(className));
            HICON hIcon = (iconIt != iconMap.end()) ? iconIt->second : NULL;
            SendMessage(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
            SendMessage(hWnd, WM_SETICON, ICON_BIG,   (LPARAM)hIcon);
            Session_AddWindow(hWnd, lParam);
            return 0;
        }
        case WM_NCACTIVATE:
            // Pass TRUE as wParam to force DefWindowProc to render the titlebar in active state
            return DefWindowProc(hWnd, message, TRUE, lParam);
        case WM_SETTINGCHANGE:
            // Windows normally supplies "ImmersiveColorSet", but some builds
            // send a null or different setting name for the same theme change.
            SyncDarkModeFromWindows();
            return DefWindowProc(hWnd, message, wParam, lParam);
        case WM_THEMECHANGED:
            SyncDarkModeFromWindows();
            return DefWindowProc(hWnd, message, wParam, lParam);
        case WM_CLOSE: {
            char className[256] = {};
            GetClassNameA(hWnd, className, sizeof(className));

            if (strcmp(className, COINS_CLASS_NAME) == 0) {
                ShowWindow(hWnd, SW_HIDE);
                ToggleTWS(SW_HIDE);
            }
            else
                DestroyWindow(hWnd);
            return 0;
        }
            
        case WM_SIZE:
        case WM_MOVE:
            // Re-arming with the same ID resets the countdown, so only the
            // final position after the drag/resize settles gets written.
            SetTimer(hWnd, TIMER_SAVE_WINPOS, SAVE_WINPOS_DEBOUNCE_MS, NULL);
            return DefWindowProc(hWnd, message, wParam, lParam);

        case WM_TIMER:
            if (wParam == TIMER_SAVE_WINPOS) {
                KillTimer(hWnd, TIMER_SAVE_WINPOS);
                SaveWinPosition(hWnd);
                return 0;
            }
            return DefWindowProc(hWnd, message, wParam, lParam);

        case WM_DESTROY: {
            KillTimer(hWnd, TIMER_SAVE_WINPOS);
            std::string className = SaveWinPosition(hWnd);

            if (HWND hOwner = (HWND)RemovePropA(hWnd, "HiddenTaskbarOwner")) {
                if (IsWindow(hOwner))
                    PostMessageA(hOwner, WM_CLOSE, 0, 0);
            }

            if (className != COINS_CLASS_NAME && !appShuttingDown) {
                Session_RemoveWindow(hWnd);
            }
            if (className == MARKET_CLASS_NAME) {
                TradingAPI::MarketInitData* data = (TradingAPI::MarketInitData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
                if (data) {
                    SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
                    delete data;
                }
            }
            return 0;
        }
        default: {
            LRESULT res = HandleDarkModeMessages(hWnd, message, wParam, lParam);
            if (res) return res;
            return DefWindowProc(hWnd, message, wParam, lParam);
        }
    }
    return 0;
}

std::string FormatWithCommas(double value, bool showDecimals = true) {
    // Format to 2 decimal places first
    std::string s = showDecimals ? std::format("{:.2f}", value) : std::format("{:.0f}", value);

    // Find the decimal point
    size_t dotPos = s.find('.');
    if (dotPos == std::string::npos) dotPos = s.length();

    // If it's a negative number, don't put a comma after the minus sign!
    size_t start = (value < 0.0) ? 1 : 0;

    // Insert commas every 3 characters moving left from the decimal point
    if (dotPos > start + 3) {
        for (size_t i = dotPos - 3; i > start; ) {
            s.insert(i, ",");
            if (i <= start + 3) break;
            i -= 3;
        }
    }

    return s;
}

static COLORREF ThemeText() {
    return darkMode ? DM_TEXT : LM_TEXT;
}

static HBRUSH ThemeBrush() {
    return darkMode ? hDarkBrush : hLightBrush;
}

static COLORREF RowBg(size_t i) {
    return darkMode
        ? (i % 2 ? DM_BG2 : DM_BG)
        : (i % 2 ? RGB(245, 245, 245) : GetSysColor(COLOR_WINDOW));
}

static HBRUSH RowBrush(size_t i) {
    return darkMode
        ? (i % 2 ? hDarkBrush2 : hDarkBrush)
        : (i % 2 ? hLightBrushBg2 : hLightBrushBg);
}

static COLORREF SignColor(double value) {
    return value > 0.0 ? COINS_CLR_GREEN : value < 0.0 ? COINS_CLR_RED : ThemeText();
}

static bool SetSigned(HWND hWnd, double value, COLORREF& color, const std::string& text) {
    if (!SetWindowTextAIfChanged(hWnd, text)) return false;
    color = SignColor(value);
    return true;
}

static bool SetSigned(HWND hWnd, double value, COLORREF& color, const std::wstring& text) {
    if (!SetWindowTextWIfChanged(hWnd, text)) return false;
    color = SignColor(value);
    return true;
}

static bool SetSigned(HWND hWnd, double value, COLORREF& color) {
    return SetSigned(hWnd, value, color, FormatWithCommas(value));
}

std::string formatVolume(long long volume) {
    if (volume < 0) return "0"; // guard against bad/sentinel data

    const long long THOUSAND = 1'000LL;
    const long long MILLION  = 1'000'000LL;
    const long long BILLION  = 1'000'000'000LL;
    const long long TRILLION = 1'000'000'000'000LL;

    auto formatScaled = [](double value, char suffix) -> std::string {
        char buf[32];
        if (suffix == 'K' || std::fabs(value - std::round(value)) < 0.05) {
            std::snprintf(buf, sizeof(buf), "%.0f%c", value, suffix);
        } else {
            std::snprintf(buf, sizeof(buf), "%.1f%c", value, suffix);
        }
        return std::string(buf);
    };

    if (volume >= TRILLION) {
        return formatScaled(static_cast<double>(volume) / TRILLION, 'T');
    } else if (volume >= 999'950'000LL) {
        return formatScaled(static_cast<double>(volume) / BILLION, 'B');
    } else if (volume >= 999'950LL) {
        return formatScaled(static_cast<double>(volume) / MILLION, 'M');
    } else if (volume >= THOUSAND) {
        return formatScaled(static_cast<double>(volume) / THOUSAND, 'K');
    } else {
        return std::to_string(volume);
    }
}

void CenterEditText(HWND hEdit) {
    if (!hEdit) return;
    RECT erc = {};
    GetClientRect(hEdit, &erc);
    HDC hdc = GetDC(hEdit);
    if (!hdc) return;
    HFONT hFont = (HFONT)SendMessage(hEdit, WM_GETFONT, 0, 0);
    HGDIOBJ oldFont = SelectObject(hdc, hFont ? hFont : GetStockObject(SYSTEM_FONT));
    TEXTMETRICA tm = {};
    GetTextMetricsA(hdc, &tm);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
    ReleaseDC(hEdit, hdc);
    int pad = std::max(0, (int)((erc.bottom - erc.top) - tm.tmHeight) / 2 - 2);
    RECT rect = { 0, pad, erc.right, erc.bottom - pad };
    SendMessageA(hEdit, EM_SETRECTNP, 0, (LPARAM)&rect);
}
