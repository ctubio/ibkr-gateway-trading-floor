#pragma once

static constexpr UINT_PTR TIMER_WATCHDOG               = 1800;
static constexpr UINT_PTR TIMER_WATCHDOG_DELAYED_START = 1801;
static constexpr UINT_PTR TIMER_MARKET_CLOCK           = 1802;
static constexpr UINT_PTR TIMER_COINS_NETLIQ           = 1803;
static constexpr UINT_PTR TIMER_COINS_TOPMOST          = 1804;
static constexpr UINT_PTR TIMER_COINS_SPEAKER          = 1920;
static constexpr UINT     COINS_TOPMOST_MS             = 300;
static constexpr int      COINS_DEFAULT_HEIGHT         = 40;
static constexpr int      COINS_MIN_HEIGHT             = 32;
static constexpr int      COINS_MAX_HEIGHT             = 64;
static constexpr int      COINS_BUTTON_COUNT           = 4;

#define ID_M_COINS       1001
#define ID_MB_DIAMONDS   1002
#define ID_MB_MARKET     1003
#define ID_MB_EXCHANGE   1004
#define ID_MB_ORDERS     1005
#define ID_M_ORDERS      1006
#define ID_M_DIAMONDS    1007
#define ID_M_MARKET      1008
#define ID_M_DEBUGLOG    1009

#define ID_M_CONNECT    1100
#define ID_M_DISCONNECT 1101
#define ID_M_SETTINGS   1102
#define ID_M_EXIT       1103
#define ID_M_EXIT_SOFT  1104

#define ID_M_MARKET_BASE 1500
#define ID_M_MARKET_MAX   100

#define ID_M_LINKS_BASE  1700   // one command ID per quick link below

#define ID_DASHFX_ACTION_COMBO  1905
#define ID_DASHFX_AMOUNT_EDIT   1906

struct QuickLink { const char* label; const char* url; };
static const QuickLink quickLinks[] = {
    { "Today",    "https://www.investing.com/dividends-calendar" },
    { "List",     "https://stockanalysis.com/list/"              },
    { "Scan",     "https://stockscan.io/top-stock-gainers-today" },
    { "Data",     "https://www.benzinga.com/movers"              },
    { "WSB",      "https://www.reddit.com/r/wallstreetbets"      },
    { "Map",      "https://finviz.com/map.ashx?t=sec"            },
    { "Sector",   "https://www.bloomberg.com/markets/sectors"    },
    { "Gamma",    "https://gammatide.com/"                       },
    { "Notes",    "https://x.com/tradertvshawn"                  },
    { "Holidays", "https://www.nyse.com/trade/hours-calendars"   },
    { "Month",    "http://192.168.1.105:2025/ibkr"               },
    { "Chat",     "http://192.168.1.105:2025/chat"               },
    { "Portal",   "https://www.interactivebrokers.ie/portal/"    },
    { "GitHub",   "https://github.com/ctubio/ibkr-gateway-trading-floor" },
};
static const int LINKS_COUNT = (int)(sizeof(quickLinks) / sizeof(quickLinks[0]));

static const char* day_names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

struct CoinsButtonIcon {
    UINT id = 0;
    const char* label = "";
    int iconId = 0;
    std::vector<DWORD> pixels;
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    RECT rect = {};
};

// ─── Coins State ──────────────────────────────────────────────────────────
struct CoinsState {
    Model::Token connectionToken;
    Model::Token accountToken;
    Model::Token ttsVoiceToken;
    Model::Token quoteToken;
    Model::Token positionsToken;

    struct NetLiqBaseline {
        struct Item { double shares = 0.0; double price = 0.0; double lastPrice = 0.0; };
        bool valid = false;
        double apiValue = 0.0;
        std::string currency;
        double accum = 0.0;
        std::unordered_map<int, Item> items;
    } netLiqBase;
    bool netLiqRefreshPending = false;
    bool missingFxRateLogged = false;

    bool shouldBeConnected = true;
    std::string currencyCoins = "--";
    int openOrdersCount = 0;
    bool coinsTtsOn = false;

    // Display strings (7 columns x 2 rows)
    std::string clockPhase = "--";
    std::string clockLeft  = "--";
    std::string netLiqText = "--";
    std::string positionsText = "--";
    std::string cashText = "--";
    std::string pnlText = "--";
    std::string pctText = "--";
    std::string realizedText = "--";
    std::string unrealizedText = "--";
    std::string dividendsText = "--";
    std::string accrualsText = "--";
    std::string buyingPowerText = "--";
    std::string maintMarginText = "--";
    std::string eurText = "--";
    std::string usdText = "--";

    // Display colors
    COLORREF clockColor = COINS_CLR_GRAY;
    COLORREF pnlColor = COINS_CLR_GRAY;
    COLORREF pctColor = COINS_CLR_GRAY;
    COLORREF cashColor = COINS_CLR_GRAY;
    COLORREF realizedColor = COINS_CLR_GRAY;
    COLORREF unrealizedColor = COINS_CLR_GRAY;
    COLORREF dividendsColor = COINS_CLR_PURPLE;
    COLORREF accrualsColor = COINS_CLR_GRAY;
    COLORREF eurColor = COINS_CLR_GRAY;
    COLORREF usdColor = COINS_CLR_GRAY;

    // Overlay interaction & layout state
    bool hovering = false;
    bool trackingNcLeave = false;
    bool trackingLeave = false;
    bool sizingOrMoving = false;
    int hoveredButton = -1;
    int pressedButton = -1;
    bool hoveringPnl = false;
    bool pressedPnl = false;
    RECT pnlRect = {};
    RECT fxRect = {};
    int barHeight = COINS_DEFAULT_HEIGHT;
    HWND hTooltip = NULL;
    bool tooltipsAdded = false;
    CoinsButtonIcon buttons[COINS_BUTTON_COUNT];
    std::string lastTooltipOrders;
    std::string lastTooltipPnl;
    std::string lastTooltipCash;
};

static CoinsState coinsState;

// ─── Calculated net liquidation ──────────────────────────────────────────────

static double Coins_SummaryNumber(const std::map<std::string, std::string>& summary, const std::string& key) {
    auto it = summary.find(key);
    if (it == summary.end()) return 0.0;
    try { return std::stod(it->second); } catch (...) { return 0.0; }
}

static double Coins_PositionPrice(int conId) {
    const auto quote = api().quote(conId);
    if (!quote || !std::isfinite(quote->last) || quote->last <= 0.0) return 0.0;
    return quote->last;
}

static double Coins_CalcNetLiquidation(const std::map<std::string, std::string>& summary, double apiValue) {
    if (!std::isfinite(apiValue) || apiValue <= 0.0) return apiValue;

    auto& base = coinsState.netLiqBase;
    const std::string& currency = coinsState.currencyCoins;

    double rate = 1.0;
    if (currency != "USD") {
        rate = Coins_SummaryNumber(summary, "USD_ExchangeRate");
        if (!std::isfinite(rate) || !(rate > 0.0)) {
            if (!coinsState.missingFxRateLogged) {
                coinsState.missingFxRateLogged = true;
                LogDebug("Net liquidation calc: no USD_ExchangeRate in account summary, using the API value.");
            }
            return apiValue;
        }
    }

    if (!base.valid || base.apiValue != apiValue || base.currency != currency) {
        base = CoinsState::NetLiqBaseline{};
        base.valid = true;
        base.apiValue = apiValue;
        base.currency = currency;
    }

    const auto positions = api().positions();

    for (const auto& [conId, pos] : *positions) {
        if (pos.isWatchOnly || IsForexConId(conId) || pos.shares == 0.0) continue;
        const double now = Coins_PositionPrice(conId);
        if (now <= 0.0) continue;

        auto it = base.items.find(conId);
        if (it == base.items.end()) {
            base.items[conId] = CoinsState::NetLiqBaseline::Item{ pos.shares, now, now };
        } else if (it->second.shares != pos.shares) {
            base.accum += it->second.shares * (now - it->second.price);
            it->second = CoinsState::NetLiqBaseline::Item{ pos.shares, now, now };
        } else {
            it->second.lastPrice = now;
        }
    }

    for (auto it = base.items.begin(); it != base.items.end();) {
        auto p = positions->find(it->first);
        const bool held = p != positions->end() && !p->second.isWatchOnly && p->second.shares != 0.0;
        if (held) { ++it; continue; }
        const double live = Coins_PositionPrice(it->first);
        const double px = live > 0.0 ? live : it->second.lastPrice;
        if (px > 0.0) base.accum += it->second.shares * (px - it->second.price);
        it = base.items.erase(it);
    }

    double delta = base.accum;
    for (const auto& [conId, item] : base.items) {
        if (item.lastPrice > 0.0) delta += item.shares * (item.lastPrice - item.price);
    }
    return apiValue + delta * rate;
}

static void Coins_ScheduleNetLiqRefresh(HWND hWnd) {
    if (coinsState.netLiqRefreshPending) return;
    coinsState.netLiqRefreshPending = true;
    SetTimer(hWnd, TIMER_COINS_NETLIQ, 50, NULL);
}

// ─── Single instance mutex ───────────────────────────────────────────────────

bool MutexGatewayInstance() {
    static const char* MUTEX_NAME = "Local\\TWSAPIClientTradingFloorMutex_17072025";
    static HANDLE s_instanceMutex = NULL;
    (void)s_instanceMutex;

    HANDLE hMutex = CreateMutexA(NULL, TRUE, MUTEX_NAME);
    DWORD err = GetLastError();

    if (!hMutex && err == ERROR_ACCESS_DENIED) {
        MessageBoxA(NULL,
            "Another instance of Trading Floor is already running, but access to it was denied.\n\n"
            "It is probably running with higher privileges (as Administrator).\n"
            "Please close it from there, or run both instances with the same privileges.",
            "Trading Floor: Instance Access Denied",
            MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        return false;
    }

    if (err == ERROR_ALREADY_EXISTS) {
        HWND existingWnd = FindWindowA(COINS_CLASS_NAME, NULL);
        if (existingWnd) {
            DWORD processId = 0;
            GetWindowThreadProcessId(existingWnd, &processId);

            PostMessage(existingWnd, WM_COMMAND, ID_M_EXIT_SOFT, 0);

            if (processId != 0) {
                HANDLE hProcess = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, processId);
                if (hProcess) {
                    DWORD waitResult = WaitForSingleObject(hProcess, 7000);
                    if (waitResult == WAIT_TIMEOUT)
                        TerminateProcess(hProcess, 0);
                    CloseHandle(hProcess);
                }
            }
        }

        if (hMutex) CloseHandle(hMutex);

        hMutex = CreateMutexA(NULL, TRUE, MUTEX_NAME);
        if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (hMutex) CloseHandle(hMutex);
            MessageBoxA(NULL,
                "Another instance of Trading Floor is still running and could not be closed.",
                "Trading Floor: Instance Still Running",
                MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1021));
    }

    s_instanceMutex = hMutex;
    return true;
}

// ─── Taskbar overlay helpers ─────────────────────────────────────────────────

static bool Coins_IsLightTaskbar() {
    DWORD lightTheme = 0;
    DWORD size = sizeof(lightTheme);
    LSTATUS status = RegGetValueA(
        HKEY_CURRENT_USER,
        "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        "SystemUsesLightTheme",
        RRF_RT_REG_DWORD,
        NULL,
        &lightTheme,
        &size);
    return (status == ERROR_SUCCESS && lightTheme != 0);
}

static Gdiplus::Color Coins_ToGdiColor(COLORREF c, BYTE alpha = 245) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

static COLORREF Coins_SignColorForBar(double value, bool lightBar) {
    if (value > 0.0) return COINS_CLR_GREEN;
    if (value < 0.0) return COINS_CLR_RED;
    return lightBar ? RGB(28, 28, 36) : RGB(235, 235, 240);
}

static void Coins_AddRoundedRectPath(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void Coins_GetDefaultAnchor(int& rightX, int& topY, int& height) {
    HWND hTaskbar = FindWindowA("Shell_TrayWnd", NULL);
    RECT tb = {};
    if (hTaskbar && IsWindow(hTaskbar) && GetWindowRect(hTaskbar, &tb)) {
        int tbH = tb.bottom - tb.top;
        if (tbH >= COINS_MIN_HEIGHT) {
            height = std::clamp(tbH, COINS_MIN_HEIGHT, COINS_MAX_HEIGHT);
            topY = tb.top;
            HWND hTray = FindWindowExA(hTaskbar, NULL, "TrayNotifyWnd", NULL);
            RECT tr = {};
            if (hTray && IsWindow(hTray) && GetWindowRect(hTray, &tr) && tr.left > tb.left + 120)
                rightX = tr.left - 4;
            else
                rightX = tb.right - 120;
            return;
        }
    }
    height = COINS_DEFAULT_HEIGHT;
    rightX = GetSystemMetrics(SM_CXSCREEN) - 120;
    topY = GetSystemMetrics(SM_CYSCREEN) - height;
}

static bool Coins_LoadBarPosition(int& rightX, int& topY, int& height) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, COINS_CLASS_NAME);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;

    DWORD dRight = 0, dY = 0, dH = 0;
    DWORD type = 0, dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Bar_Right", NULL, &type, (LPBYTE)&dRight, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Bar_Y", NULL, &type, (LPBYTE)&dY, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Bar_H", NULL, &type, (LPBYTE)&dH, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    RegCloseKey(hKey);

    long long readRight = static_cast<int>(dRight);
    long long readY     = static_cast<int>(dY);
    long long readH     = static_cast<int>(dH);
    if (readH < COINS_MIN_HEIGHT || readH > COINS_MAX_HEIGHT)
        return false;

    POINT pt = {
        static_cast<LONG>(std::clamp<long long>(readRight - 10, -100000, 100000)),
        static_cast<LONG>(std::clamp<long long>(readY, -100000, 100000))
    };
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (hMon) {
        MONITORINFO mi = { sizeof(MONITORINFO) };
        if (GetMonitorInfo(hMon, &mi)) {
            const RECT& mon = mi.rcMonitor;
            if (readRight > mon.right) readRight = mon.right;
            if (readRight < mon.left + 80) readRight = mon.left + 80;
            if (readY + readH > mon.bottom) readY = mon.bottom - readH;
            if (readY < mon.top) readY = mon.top;
        }
    }

    rightX = static_cast<int>(readRight);
    topY   = static_cast<int>(readY);
    height = static_cast<int>(readH);
    return true;
}

static void Coins_SaveBarPosition(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;
    RECT rc = {};
    if (!GetWindowRect(hWnd, &rc)) return;
    int h = rc.bottom - rc.top;
    if (h < COINS_MIN_HEIGHT || h > COINS_MAX_HEIGHT) return;
    RegSetDword(COINS_CLASS_NAME, "Bar_Right", static_cast<DWORD>(rc.right));
    RegSetDword(COINS_CLASS_NAME, "Bar_Y",     static_cast<DWORD>(rc.top));
    RegSetDword(COINS_CLASS_NAME, "Bar_H",     static_cast<DWORD>(h));
}

static bool Coins_IsTaskbarAbove(HWND hWnd) {
    RECT myRc = {};
    if (!GetWindowRect(hWnd, &myRc)) return false;

    for (HWND cur = GetWindow(hWnd, GW_HWNDPREV); cur != NULL; cur = GetWindow(cur, GW_HWNDPREV)) {
        if (!IsWindowVisible(cur)) continue;
        char cls[64] = {};
        if (GetClassNameA(cur, cls, sizeof(cls)) == 0) continue;
        if (strcmp(cls, "Shell_TrayWnd") == 0 || strcmp(cls, "Shell_SecondaryTrayWnd") == 0) {
            RECT tbRc = {};
            RECT overlap = {};
            if (GetWindowRect(cur, &tbRc) && IntersectRect(&overlap, &myRc, &tbRc))
                return true;
        }
    }
    return false;
}

static void Coins_EnsureAboveTaskbar(HWND hWnd, bool force = false) {
    if (!hWnd || !IsWindow(hWnd) || !IsWindowVisible(hWnd)) return;
    if (force || Coins_IsTaskbarAbove(hWnd)) {
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void Coins_LoadButtonIcons(HINSTANCE hInst) {
    static const struct { UINT id; const char* label; int iconId; } defs[COINS_BUTTON_COUNT] = {
        { ID_MB_DIAMONDS, "Diamonds", 104 },
        { ID_MB_ORDERS,   "Orders",   109 },
        { ID_MB_MARKET,   "Market",   105 },
        { ID_MB_EXCHANGE, "Exchange", 106 },
    };

    const int sz = 24;
    HDC hdcScreen = GetDC(NULL);
    for (int i = 0; i < COINS_BUTTON_COUNT; ++i) {
        auto& btn = coinsState.buttons[i];
        btn.id = defs[i].id;
        btn.label = defs[i].label;
        btn.iconId = defs[i].iconId;
        btn.bitmap.reset();
        btn.pixels.clear();

        if (!hdcScreen) continue;
        HICON hIcon = (HICON)LoadImage(hInst, MAKEINTRESOURCE(defs[i].iconId), IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR);
        if (!hIcon) continue;

        unique_hdc hdcMem(CreateCompatibleDC(hdcScreen));
        if (hdcMem) {
            BITMAPINFO bmi = {};
            bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth       = sz;
            bmi.bmiHeader.biHeight      = -sz;
            bmi.bmiHeader.biPlanes      = 1;
            bmi.bmiHeader.biBitCount    = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            unique_hbitmap hbm(CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, NULL, 0));
            if (hbm && bits) {
                std::memset(bits, 0, static_cast<size_t>(sz) * static_cast<size_t>(sz) * sizeof(DWORD));
                HGDIOBJ hOld = SelectObject(hdcMem.get(), hbm.get());
                DrawIconEx(hdcMem.get(), 0, 0, hIcon, sz, sz, 0, NULL, DI_NORMAL);
                SelectObject(hdcMem.get(), hOld);

                btn.pixels.resize(static_cast<size_t>(sz) * static_cast<size_t>(sz));
                std::memcpy(btn.pixels.data(), bits, btn.pixels.size() * sizeof(DWORD));
                btn.bitmap = std::make_unique<Gdiplus::Bitmap>(
                    sz, sz, sz * 4, PixelFormat32bppPARGB,
                    reinterpret_cast<BYTE*>(btn.pixels.data()));
            }
        }
        DestroyIcon(hIcon);
    }
    if (hdcScreen) ReleaseDC(NULL, hdcScreen);
}

static void Coins_UpdateTooltips(HWND hWnd) {
    if (!coinsState.hTooltip || !IsWindow(coinsState.hTooltip)) return;

    std::string ordersTip = (coinsState.openOrdersCount > 0)
        ? std::format("Orders ({} open)", coinsState.openOrdersCount)
        : std::string("Orders");
    std::string pnlTip = coinsState.coinsTtsOn
        ? "PnL speech ON (click to mute)"
        : "Click to speak PnL";
    std::string cashTip = std::format("Cash {}", coinsState.cashText);

    auto upsertTip = [&](UINT_PTR uid, const RECT& rect, const std::string& text, std::string* prevText) {
        TOOLINFOA ti = {};
        ti.cbSize   = sizeof(ti);
        ti.uFlags   = TTF_SUBCLASS;
        ti.hwnd     = hWnd;
        ti.uId      = uid;
        ti.rect     = rect;
        ti.lpszText = const_cast<LPSTR>(text.c_str());

        if (!coinsState.tooltipsAdded) {
            SendMessageA(coinsState.hTooltip, TTM_ADDTOOLA, 0, (LPARAM)&ti);
            if (prevText) *prevText = text;
        } else {
            SendMessageA(coinsState.hTooltip, TTM_NEWTOOLRECTA, 0, (LPARAM)&ti);
            if (prevText && *prevText != text) {
                SendMessageA(coinsState.hTooltip, TTM_UPDATETIPTEXTA, 0, (LPARAM)&ti);
                *prevText = text;
            }
        }
    };

    for (int i = 0; i < COINS_BUTTON_COUNT; ++i) {
        if (coinsState.buttons[i].id == ID_MB_ORDERS) {
            upsertTip(static_cast<UINT_PTR>(i + 1), coinsState.buttons[i].rect, ordersTip, &coinsState.lastTooltipOrders);
        } else {
            std::string lbl = coinsState.buttons[i].label;
            upsertTip(static_cast<UINT_PTR>(i + 1), coinsState.buttons[i].rect, lbl, nullptr);
        }
    }
    upsertTip(static_cast<UINT_PTR>(COINS_BUTTON_COUNT + 1), coinsState.pnlRect, pnlTip, &coinsState.lastTooltipPnl);
    upsertTip(static_cast<UINT_PTR>(COINS_BUTTON_COUNT + 2), coinsState.fxRect, cashTip, &coinsState.lastTooltipCash);
    coinsState.tooltipsAdded = true;
}

static void Coins_Render(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;

    RECT rc = {};
    if (!GetWindowRect(hWnd, &rc)) return;
    int h = coinsState.barHeight;
    if (h < COINS_MIN_HEIGHT) h = COINS_DEFAULT_HEIGHT;

    const bool lightBar = Coins_IsLightTaskbar();
    const COLORREF neutralText = lightBar ? RGB(28, 28, 36) : RGB(240, 240, 245);
    const COLORREF mutedLabel  = lightBar ? RGB(82, 82, 92) : RGB(165, 168, 178);
    const COLORREF shadowClr   = lightBar ? RGB(255, 255, 255) : RGB(0, 0, 0);
    const BYTE shadowAlpha     = lightBar ? 130 : 175;

    auto resolveNeutral = [&](COLORREF c) -> COLORREF {
        // When neutral gray is used for zero values, match taskbar readability
        return (c == COINS_CLR_GREEN || c == COINS_CLR_RED || c == COINS_CLR_ORANGE ||
                c == COINS_CLR_BLUE || c == COINS_CLR_YELLOW || c == COINS_CLR_PURPLE ||
                c == COINS_CLR_CYAN || c == COINS_CLR_PINK)
            ? c : neutralText;
    };

    Gdiplus::FontFamily ff(L"Proxima Nova");
    const wchar_t* fontName = ff.IsAvailable() ? L"Proxima Nova" : L"Segoe UI";
    Gdiplus::Font labelFont(fontName, 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font valueFont(fontName, 12.5f, Gdiplus::FontStyleBold,    Gdiplus::UnitPixel);
    Gdiplus::Font iconFont(L"Segoe MDL2 Assets", 10.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    Gdiplus::StringFormat leftFmt;
    leftFmt.SetAlignment(Gdiplus::StringAlignmentNear);
    leftFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    leftFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat rightFmt;
    rightFmt.SetAlignment(Gdiplus::StringAlignmentFar);
    rightFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    rightFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    struct Cell {
        std::wstring label;
        std::wstring value;
        COLORREF valueColor;
        bool isClockRow = false;
        bool isPnlRow = false;
    };
    struct Column {
        Cell top;
        Cell bottom;
        float minWidth;
        float width = 0.0f;
    };

    auto toW = [](const std::string& s) -> std::wstring {
        try { return StringToWide(s); } catch (...) { return L"--"; }
    };

    Column cols[7] = {
        {
            { toW(coinsState.clockPhase), L"", neutralText, true, false },
            { toW(coinsState.clockLeft), L"", resolveNeutral(coinsState.clockColor), true, false },
            72.0f
        },
        {
            { L"Coins", toW(coinsState.netLiqText), neutralText, false, false },
            { L"Positions", toW(coinsState.positionsText), neutralText, false, false },
            98.0f
        },
        {
            { L"PnL", toW(coinsState.pnlText), resolveNeutral(coinsState.pnlColor), false, true },
            { L"PnL %", toW(coinsState.pctText), resolveNeutral(coinsState.pctColor), false, false },
            100.0f
        },
        {
            { L"Realized", toW(coinsState.realizedText), resolveNeutral(coinsState.realizedColor), false, false },
            { L"Unrealized", toW(coinsState.unrealizedText), resolveNeutral(coinsState.unrealizedColor), false, false },
            112.0f
        },
        {
            { L"Dividends", toW(coinsState.dividendsText), resolveNeutral(coinsState.dividendsColor), false, false },
            { L"Accruals", toW(coinsState.accrualsText), resolveNeutral(coinsState.accrualsColor), false, false },
            104.0f
        },
        {
            { L"Buying Power", toW(coinsState.buyingPowerText), neutralText, false, false },
            { L"Maintenance", toW(coinsState.maintMarginText), neutralText, false, false },
            124.0f
        },
        {
            { L"EUR", toW(coinsState.eurText), resolveNeutral(coinsState.eurColor), false, false },
            { L"USD", toW(coinsState.usdText), resolveNeutral(coinsState.usdColor), false, false },
            68.0f
        },
    };

    // Measure text widths using a tiny scratch bitmap
    const float padLeft    = 10.0f;
    const float padRight   = 8.0f;
    const float colGap     = 14.0f;
    const float btnSize    = static_cast<float>(std::clamp(h - 10, 24, 30));
    const float btnGap     = 4.0f;
    const float beforeBtns = 14.0f;
    const float btnsTotalW = COINS_BUTTON_COUNT * btnSize + (COINS_BUTTON_COUNT - 1) * btnGap;

    {
        Gdiplus::Bitmap scratch(1, 1, PixelFormat32bppPARGB);
        Gdiplus::Graphics mg(&scratch);
        mg.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        auto measure = [&](const std::wstring& txt, const Gdiplus::Font& f) -> float {
            if (txt.empty()) return 0.0f;
            Gdiplus::RectF box;
            mg.MeasureString(txt.c_str(), -1, &f, Gdiplus::PointF(0.0f, 0.0f), &leftFmt, &box);
            return box.Width;
        };

        for (auto& col : cols) {
            float maxW = col.minWidth;
            auto checkCell = [&](const Cell& c) {
                float wNeeded = 0.0f;
                if (c.isClockRow) {
                    wNeeded = measure(c.label, valueFont) + 4.0f;
                } else {
                    float lw = measure(c.label, labelFont);
                    float vw = measure(c.value, valueFont);
                    float extra = (c.isPnlRow && coinsState.coinsTtsOn) ? 14.0f : 0.0f;
                    wNeeded = lw + 8.0f + extra + vw + 4.0f;
                }
                if (wNeeded > maxW) maxW = wNeeded;
            };
            checkCell(col.top);
            checkCell(col.bottom);
            col.width = std::ceil(maxW);
        }
    }

    float totalColsW = 0.0f;
    for (int i = 0; i < 7; ++i) {
        totalColsW += cols[i].width;
        if (i < 6) totalColsW += colGap;
    }

    int w = static_cast<int>(std::ceil(padLeft + totalColsW + beforeBtns + btnsTotalW + padRight));
    if (w < 200) w = 200;

    // Anchor right edge so buttons stay pinned next to the system tray clock
    int newX = rc.right - w;
    int newY = rc.top;
    HMONITOR hMon = MonitorFromPoint(POINT{ rc.right - 10, rc.top + 10 }, MONITOR_DEFAULTTONEAREST);
    if (hMon) {
        MONITORINFO mi = { sizeof(MONITORINFO) };
        if (GetMonitorInfo(hMon, &mi)) {
            if (newX < mi.rcMonitor.left) newX = mi.rcMonitor.left;
            if (newX + w > mi.rcMonitor.right) newX = mi.rcMonitor.right - w;
            if (newY < mi.rcMonitor.top) newY = mi.rcMonitor.top;
            if (newY + h > mi.rcMonitor.bottom) newY = mi.rcMonitor.bottom - h;
        }
    }

    HDC hdcScreen = GetDC(NULL);
    if (!hdcScreen) return;
    unique_hdc hdcMem(CreateCompatibleDC(hdcScreen));
    if (!hdcMem) {
        ReleaseDC(NULL, hdcScreen);
        return;
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    unique_hbitmap hbm(CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &dibBits, NULL, 0));
    if (!hbm || !dibBits) {
        ReleaseDC(NULL, hdcScreen);
        return;
    }

    HGDIOBJ hOldBmp = SelectObject(hdcMem.get(), hbm.get());
    {
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(dibBits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        // Alpha=1 keeps the entire overlay transparent yet hit-testable for drag/clicks
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.Clear(Gdiplus::Color(1, 0, 0, 0));
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);

        const bool showChrome = coinsState.hovering || coinsState.sizingOrMoving ||
                                coinsState.hoveredButton >= 0 || coinsState.hoveringPnl;
        if (showChrome) {
            Gdiplus::RectF box(0.5f, 1.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 3.5f);
            Gdiplus::GraphicsPath path;
            Coins_AddRoundedRectPath(path, box, 5.0f);
            Gdiplus::SolidBrush bgBrush(lightBar
                ? Gdiplus::Color(95, 240, 240, 245)
                : Gdiplus::Color(95, 24, 24, 34));
            g.FillPath(&bgBrush, &path);

            Gdiplus::Pen borderPen(lightBar
                ? Gdiplus::Color(115, 90, 90, 100)
                : Gdiplus::Color(115, 145, 145, 160), 1.0f);
            g.DrawPath(&borderPen, &path);
        }

        const float rowH = static_cast<float>(h - 4) * 0.5f;
        const float topY = 2.0f;
        const float botY = topY + rowH;
        const float sepTop = 6.0f;
        const float sepBot = static_cast<float>(h) - 6.0f;

        Gdiplus::Pen sepPen(lightBar
            ? Gdiplus::Color(48, 40, 40, 50)
            : Gdiplus::Color(48, 220, 220, 235), 1.0f);
        Gdiplus::SolidBrush labelBrush(Coins_ToGdiColor(mutedLabel, 235));
        Gdiplus::SolidBrush shadowBrush(Coins_ToGdiColor(shadowClr, shadowAlpha));

        auto drawTextWithShadow = [&](const std::wstring& txt, const Gdiplus::Font& f,
                                      Gdiplus::RectF rect, const Gdiplus::StringFormat& fmt,
                                      COLORREF clr) {
            if (txt.empty()) return;
            Gdiplus::RectF sr(rect.X + 1.0f, rect.Y + 1.0f, rect.Width, rect.Height);
            g.DrawString(txt.c_str(), -1, &f, sr, &fmt, &shadowBrush);
            Gdiplus::SolidBrush b(Coins_ToGdiColor(clr, 248));
            g.DrawString(txt.c_str(), -1, &f, rect, &fmt, &b);
        };

        auto drawCell = [&](const Cell& c, float x, float y, float cw) {
            Gdiplus::RectF r(x, y, cw, rowH);
            if (c.isClockRow) {
                drawTextWithShadow(c.label, valueFont, r, rightFmt, c.valueColor);
                return;
            }
            g.DrawString(c.label.c_str(), -1, &labelFont,
                         Gdiplus::RectF(r.X + 1.0f, r.Y + 1.0f, r.Width, r.Height), &leftFmt, &shadowBrush);
            g.DrawString(c.label.c_str(), -1, &labelFont, r, &leftFmt, &labelBrush);

            if (c.isPnlRow && coinsState.coinsTtsOn) {
                Gdiplus::RectF spRect(x + 25.0f, y + 0.5f, 14.0f, rowH);
                drawTextWithShadow(SPEAKER_GLYPH, iconFont, spRect, leftFmt, neutralText);
            }
            drawTextWithShadow(c.value, valueFont, r, rightFmt, c.valueColor);
        };

        float x = padLeft;
        for (int i = 0; i < 7; ++i) {
            if (i == 2) {
                // Entire PnL column is clickable for TTS toggle
                coinsState.pnlRect = {
                    static_cast<LONG>(x - 3.0f),
                    2,
                    static_cast<LONG>(x + cols[i].width + 3.0f),
                    h - 2
                };
                if (coinsState.hoveringPnl && !lockHotkeys) {
                    Gdiplus::RectF pr(x - 3.0f, 3.0f, cols[i].width + 6.0f, static_cast<float>(h) - 6.0f);
                    Gdiplus::GraphicsPath ppath;
                    Coins_AddRoundedRectPath(ppath, pr, 4.0f);
                    Gdiplus::SolidBrush pb(coinsState.pressedPnl
                        ? Gdiplus::Color(90, 255, 255, 255)
                        : Gdiplus::Color(45, 255, 255, 255));
                    g.FillPath(&pb, &ppath);
                }
            }

            if (i == 6) {
                // EUR/USD column shows "Cash ..." tooltip on hover
                coinsState.fxRect = {
                    static_cast<LONG>(x - 3.0f),
                    2,
                    static_cast<LONG>(x + cols[i].width + 3.0f),
                    h - 2
                };
            }

            drawCell(cols[i].top, x, topY, cols[i].width);
            drawCell(cols[i].bottom, x, botY, cols[i].width);

            x += cols[i].width;
            if (i < 6) {
                float sepX = std::floor(x + colGap * 0.5f) + 0.5f;
                g.DrawLine(&sepPen, sepX, sepTop, sepX, sepBot);
                x += colGap;
            }
        }

        // Divider before the 4 buttons
        float btnSepX = std::floor(x + beforeBtns * 0.5f) + 0.5f;
        g.DrawLine(&sepPen, btnSepX, sepTop, btnSepX, sepBot);
        x += beforeBtns;

        // 4 action buttons on the far right
        Gdiplus::ImageAttributes grayAttrs;
        Gdiplus::ColorMatrix grayMatrix = { {
            { 0.299f, 0.299f, 0.299f, 0.0f, 0.0f },
            { 0.587f, 0.587f, 0.587f, 0.0f, 0.0f },
            { 0.114f, 0.114f, 0.114f, 0.0f, 0.0f },
            { 0.0f,   0.0f,   0.0f,   0.38f, 0.0f },
            { 0.0f,   0.0f,   0.0f,   0.0f, 1.0f }
        } };
        grayAttrs.SetColorMatrix(&grayMatrix, Gdiplus::ColorMatrixFlagsDefault, Gdiplus::ColorAdjustTypeBitmap);

        const float btnY = (static_cast<float>(h) - btnSize) * 0.5f;
        const float iconDrawSize = std::min(22.0f, btnSize - 4.0f);

        for (int i = 0; i < COINS_BUTTON_COUNT; ++i) {
            auto& btn = coinsState.buttons[i];
            Gdiplus::RectF br(x, btnY, btnSize, btnSize);
            btn.rect = {
                static_cast<LONG>(std::floor(br.X)),
                static_cast<LONG>(std::floor(br.Y)),
                static_cast<LONG>(std::ceil(br.X + br.Width)),
                static_cast<LONG>(std::ceil(br.Y + br.Height))
            };

            const bool isOrdersHighlight = (btn.id == ID_MB_ORDERS && coinsState.openOrdersCount > 0 && !lockHotkeys);
            const bool isHovered = (coinsState.hoveredButton == i && !lockHotkeys);
            const bool isPressed = (coinsState.pressedButton == i && !lockHotkeys);

            if (isOrdersHighlight) {
                Gdiplus::GraphicsPath hp;
                Coins_AddRoundedRectPath(hp, br, 5.0f);
                Gdiplus::SolidBrush hb(isPressed
                    ? Gdiplus::Color(175, 225, 190, 40)
                    : isHovered
                        ? Gdiplus::Color(150, 225, 190, 40)
                        : Gdiplus::Color(115, 201, 183, 41));
                g.FillPath(&hb, &hp);

                Gdiplus::Pen hpen(Gdiplus::Color(235, 255, 220, 75), 1.5f);
                g.DrawPath(&hpen, &hp);
            } else if (isHovered || isPressed) {
                Gdiplus::GraphicsPath hp;
                Coins_AddRoundedRectPath(hp, br, 5.0f);
                Gdiplus::SolidBrush hb(lightBar
                    ? Gdiplus::Color(isPressed ? 80 : 45, 0, 0, 0)
                    : Gdiplus::Color(isPressed ? 85 : 48, 255, 255, 255));
                g.FillPath(&hb, &hp);
            }

            if (btn.bitmap) {
                float ix = br.X + (br.Width - iconDrawSize) * 0.5f;
                float iy = br.Y + (br.Height - iconDrawSize) * 0.5f + (isPressed ? 1.0f : 0.0f);
                Gdiplus::RectF dest(ix, iy, iconDrawSize, iconDrawSize);
                if (lockHotkeys) {
                    g.DrawImage(btn.bitmap.get(), dest, 0.0f, 0.0f,
                                static_cast<float>(btn.bitmap->GetWidth()),
                                static_cast<float>(btn.bitmap->GetHeight()),
                                Gdiplus::UnitPixel, &grayAttrs);
                } else {
                    g.DrawImage(btn.bitmap.get(), dest);
                }
            }

            if (isOrdersHighlight) {
                Gdiplus::SolidBrush dotBrush(Gdiplus::Color(255, 255, 220, 50));
                Gdiplus::Pen dotRing(Gdiplus::Color(220, 20, 20, 20), 1.0f);
                float dx = br.X + br.Width - 6.5f;
                float dy = br.Y + 1.5f;
                g.FillEllipse(&dotBrush, dx, dy, 5.5f, 5.5f);
                g.DrawEllipse(&dotRing, dx, dy, 5.5f, 5.5f);
            }

            x += btnSize + btnGap;
        }

        g.Flush();
    }

    POINT ptDst = { newX, newY };
    POINT ptSrc = { 0, 0 };
    SIZE  sz    = { w, h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hWnd, hdcScreen, &ptDst, &sz, hdcMem.get(), &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(hdcMem.get(), hOldBmp);
    ReleaseDC(NULL, hdcScreen);

    Coins_UpdateTooltips(hWnd);
}

static int Coins_HitTestButton(HWND hWnd, POINT screenPt) {
    POINT pt = screenPt;
    if (!ScreenToClient(hWnd, &pt)) return -1;
    for (int i = 0; i < COINS_BUTTON_COUNT; ++i) {
        if (PtInRect(&coinsState.buttons[i].rect, pt))
            return i;
    }
    return -1;
}

static bool Coins_HitTestPnl(HWND hWnd, POINT screenPt) {
    POINT pt = screenPt;
    if (!ScreenToClient(hWnd, &pt)) return false;
    return PtInRect(&coinsState.pnlRect, pt) != FALSE;
}

static bool Coins_HitTestFx(HWND hWnd, POINT screenPt) {
    POINT pt = screenPt;
    if (!ScreenToClient(hWnd, &pt)) return false;
    return PtInRect(&coinsState.fxRect, pt) != FALSE;
}

// ─── US market-session clock ─────────────────────────────────────────────

static void UpdateMarketClock(HWND hWnd) {
    auto now = std::chrono::system_clock::now();
    static const std::chrono::time_zone* nyZone = nullptr;
    try {
        if (!nyZone) nyZone = std::chrono::locate_zone("America/New_York");
    } catch (...) {
        return;
    }
    std::chrono::zoned_time zt{nyZone, now};
    auto ny_time = zt.get_local_time();

    auto dp = std::chrono::floor<std::chrono::days>(ny_time);
    auto time_of_day = std::chrono::hh_mm_ss{ny_time - dp};
    std::chrono::weekday wd{dp};

    int total_secs = time_of_day.hours().count() * 3600 +
                     time_of_day.minutes().count() * 60 +
                     time_of_day.seconds().count();

    const int DAY = 24 * 3600;
    const int T_IMBAL_OPEN  = 9 * 3600 + 5 * 60;
    const int T_OPEN_BELL   = 9 * 3600 + 25 * 60;
    const int T_OPEN        = 9 * 3600 + 30 * 60;
    const int T_CLOSE_IMBAL = 15 * 3600 + 30 * 60;
    const int T_CLOSE_BELL  = 15 * 3600 + 50 * 60;
    const int T_CLOSE       = 16 * 3600;
    const int T_EARLY       = 20 * 3600;
    const int T_PREMARKET   = 21 * 3600;

    std::string phase;
    int target_secs = 0;
    COLORREF newColor = COINS_CLR_GRAY;

    if (wd == std::chrono::Friday && total_secs >= T_EARLY) {
        phase = "24/7";
        target_secs = (2 * DAY) + T_PREMARKET;
        newColor = COINS_CLR_GRAY;
    } else if (wd == std::chrono::Saturday) {
        phase = "24/7";
        target_secs = DAY + T_PREMARKET;
        newColor = COINS_CLR_GRAY;
    } else if (wd == std::chrono::Sunday) {
        if (total_secs < T_PREMARKET) {
            phase = "24/7";
            target_secs = T_PREMARKET;
            newColor = COINS_CLR_GRAY;
        } else {
            phase = "Pre-Market";
            target_secs = DAY + T_OPEN;
            newColor = COINS_CLR_ORANGE;
        }
    } else {
        if (total_secs < T_IMBAL_OPEN) {
            phase = "Pre-Market"; target_secs = T_OPEN;
            newColor = COINS_CLR_ORANGE;
        } else if (total_secs < T_OPEN_BELL) {
            phase = "IMBALANCE"; target_secs = T_OPEN;
            newColor = COINS_CLR_RED;
        } else if (total_secs < T_OPEN) {
            phase = "Opening Bell"; target_secs = T_OPEN;
            newColor = COINS_CLR_BLUE;
        } else if (total_secs < T_CLOSE_IMBAL) {
            phase = "Market Open"; target_secs = T_CLOSE;
            newColor = COINS_CLR_YELLOW;
        } else if (total_secs < T_CLOSE_BELL) {
            phase = "IMBALANCE"; target_secs = T_CLOSE;
            newColor = COINS_CLR_RED;
        } else if (total_secs < T_CLOSE) {
            phase = "Closing Bell"; target_secs = T_CLOSE;
            newColor = COINS_CLR_BLUE;
        } else if (total_secs < T_EARLY) {
            phase = "After-Hours"; target_secs = T_EARLY;
            newColor = COINS_CLR_ORANGE;
        } else if (total_secs < T_PREMARKET) {
            phase = "EARLY"; target_secs = T_PREMARKET;
            newColor = COINS_CLR_GRAY;
        } else {
            phase = "Pre-Market"; target_secs = DAY + T_OPEN;
            newColor = COINS_CLR_ORANGE;
        }
    }

    std::string day_str = day_names[wd.c_encoding()];
    std::string time_str = std::format("{:02}:{:02}", time_of_day.hours().count(), time_of_day.minutes().count()) + " " + day_str;
    Diamonds_SetTime(time_str.c_str());

    long long secs_left = 0;
    try {
        std::chrono::local_time<std::chrono::seconds> targetLocal =
            std::chrono::local_time<std::chrono::seconds>(dp) + std::chrono::seconds(target_secs);
        std::chrono::zoned_time<std::chrono::seconds> targetZt{nyZone, targetLocal};
        auto nowSec = std::chrono::floor<std::chrono::seconds>(now);
        secs_left = (targetZt.get_sys_time() - nowSec).count();
    } catch (...) {
        secs_left = target_secs - total_secs;
    }
    if (secs_left < 0) secs_left = 0;

    long long mins_left = (secs_left + 59) / 60;
    std::string time_left_str = std::format("{:02}:{:02}", mins_left / 60, mins_left % 60);

    bool changed = false;
    if (coinsState.clockPhase != phase) {
        coinsState.clockPhase = phase;
        changed = true;
    }
    if (coinsState.clockLeft != time_left_str) {
        coinsState.clockLeft = time_left_str;
        changed = true;
    }
    if (coinsState.clockColor != newColor) {
        coinsState.clockColor = newColor;
        changed = true;
    }
    if (changed)
        Coins_Render(hWnd);
}

// ─── TTS helpers ──────────────────────────────────────────────────────────────

static void Coins_SpeakDailyPnL() {
    if (!coinsState.coinsTtsOn) return;
    std::string text = coinsState.pnlText;
    if (text.empty() || text == "--") return;
    size_t dotPos = text.find('.');
    if (dotPos != std::string::npos)
        text.erase(dotPos);
    if (!text.empty() && text.front() == '+')
        text.erase(0, 1);
    std::erase(text, ',');
    SharedTts().Speak(text);
}

static void Coins_ToggleTTS(HWND hWnd) {
    coinsState.coinsTtsOn = !coinsState.coinsTtsOn;

    if (coinsState.coinsTtsOn) {
        if (!SharedTts().Acquire()) {
            coinsState.coinsTtsOn = false;
            return;
        }
        RegSetDword(COINS_CLASS_NAME, "Speaker", 1);
        SetTimer(hWnd, TIMER_COINS_SPEAKER, 21000, NULL);
        Coins_SpeakDailyPnL();
    } else {
        RegSetDword(COINS_CLASS_NAME, "Speaker", 0);
        KillTimer(hWnd, TIMER_COINS_SPEAKER);
        SharedTts().Release();
    }

    Coins_Render(hWnd);
}

// ─── Icons update ─────────────────────────────────────────────────────────────

struct IconUpdateContext {
    bool connected;
    const std::unordered_map<std::string, HICON>& onlineIcons;
    const std::unordered_map<std::string, HICON>& offlineIcons;
};

static HICON Coins_FindIcon(const std::unordered_map<std::string, HICON>& icons, const std::string& key) {
    auto it = icons.find(key);
    return it != icons.end() ? it->second : NULL;
}

BOOL CALLBACK IconsEnumWindowsProc(HWND hwnd, LPARAM lParam) {
    DWORD pid;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;

    IconUpdateContext* ctx = (IconUpdateContext*)lParam;

    char className[256] = {};
    if (GetClassNameA(hwnd, className, sizeof(className)) > 0) {
        std::string key = className;
        if (key == COINS_CLASS_NAME || key == TICKERTAPE_CLASS_NAME)
            return TRUE;

        auto itOnline = ctx->onlineIcons.find(key);
        auto itOffline = ctx->offlineIcons.find(key);

        if (itOnline != ctx->onlineIcons.end() && itOffline != ctx->offlineIcons.end()) {
            HICON hIcon = ctx->connected ? itOnline->second : itOffline->second;
            SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
            SendMessage(hwnd, WM_SETICON, ICON_BIG,   (LPARAM)hIcon);
        }
    }

    return TRUE;
}

void BindTrayIcon(HWND hWnd) {
    char classNameA[256] = {};
    int classNameLen = GetClassNameA(hWnd, classNameA, sizeof(classNameA));

    ZeroMemory(&nid, sizeof(NOTIFYICONDATAW));

    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hWnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAYICON;

    nid.hIcon = Coins_FindIcon(offlineIcons, classNameLen > 0 ? std::string(classNameA, classNameLen) : std::string());

    wcscpy_s(nid.szTip, sizeof(nid.szTip) / sizeof(wchar_t), L"Offline");

    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_ADD, &nid);
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

void UpdateTrayIcon(HWND hWnd) {
    std::string tooltip = std::string("Trading Floor") + ": ";
    bool connected = false;

    if (!api().isConnected()) {
        tooltip += "Disconnected";
    } else {
        std::string acc = api().account()->accountId;
        if (acc.empty()) {
            tooltip += "Connecting..";
        } else {
            connected = api().isMarketDataConnected() && api().isTradingConnected();
            tooltip = acc + " | " + coinsState.currencyCoins + " | " + (connected ? "Connected" : "Disconnected");
        }
    }
    std::wstring wTooltip;
    try { wTooltip = StringToWide(tooltip); } catch (...) { wTooltip = L"Trading Floor"; }
    wcsncpy(nid.szTip, wTooltip.c_str(), _countof(nid.szTip) - 1);
    nid.szTip[_countof(nid.szTip) - 1] = L'\0';

    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.hIcon  = Coins_FindIcon(connected ? onlineIcons : offlineIcons, std::string(COINS_CLASS_NAME));

    Shell_NotifyIconW(NIM_MODIFY, &nid);

    IconUpdateContext ctx = { connected, onlineIcons, offlineIcons };
    EnumWindows(IconsEnumWindowsProc, (LPARAM)&ctx);
}

// ─── Labels update ─────────────────────────────────────────────────────────────

void Coins_UpdateLabels(HWND hWnd) {
    const auto account = api().account();
    const auto& summary = account->summary;
    double daily = account->daily;
    double unrealized = account->unrealized;
    double realized = account->realized;
    const auto orders = api().orders();
    int openOrdersCount = static_cast<int>(std::count_if(
        orders->begin(), orders->end(), [](const auto& entry) {
            return api().orderIsEditable(entry.second.status);
        }));

    std::string prevCurrency = coinsState.currencyCoins;
    coinsState.currencyCoins = "--";
    bool haveApiNetLiq = false;
    if (summary.count("EUR_NetLiquidation")) {
        coinsState.currencyCoins = "EUR"; NetLiquidation = Coins_SummaryNumber(summary, "EUR_NetLiquidation"); haveApiNetLiq = true;
    } else if (summary.count("USD_NetLiquidation")) {
        coinsState.currencyCoins = "USD"; NetLiquidation = Coins_SummaryNumber(summary, "USD_NetLiquidation"); haveApiNetLiq = true;
    } else if (summary.count("NetLiquidation")) {
        NetLiquidation = Coins_SummaryNumber(summary, "NetLiquidation"); haveApiNetLiq = true;
        for (auto const& [k, v] : summary)
            if (k.find("_NetLiquidation") != std::string::npos)
                { coinsState.currencyCoins = k.substr(0, k.find('_')); break; }
    }
    if (calcNetLiquidation && haveApiNetLiq)
        NetLiquidation = Coins_CalcNetLiquidation(summary, NetLiquidation);

    if (coinsState.currencyCoins != prevCurrency)
        UpdateTrayIcon(hWnd);

    const bool lightBar = Coins_IsLightTaskbar();
    bool changed = false;
    auto updateField = [&](std::string& dst, const std::string& val) {
        if (dst != val) { dst = val; changed = true; }
    };
    auto updateColor = [&](COLORREF& dst, COLORREF val) {
        if (dst != val) { dst = val; changed = true; }
    };

    if (coinsState.openOrdersCount != openOrdersCount) {
        coinsState.openOrdersCount = openOrdersCount;
        changed = true;
    }

    updateField(coinsState.netLiqText, FormatWithCommas(NetLiquidation, false));

    double grossPos = Coins_SummaryNumber(summary, "GrossPositionValue");
    updateField(coinsState.positionsText, FormatWithCommas(grossPos, false));

    double cash = Coins_SummaryNumber(summary, "BASE_CashBalance");
    updateField(coinsState.cashText, FormatWithCommas(cash, false) + " " + coinsState.currencyCoins);
    updateColor(coinsState.cashColor, Coins_SignColorForBar(cash, lightBar));

    std::string dailyStr = FormatWithCommas(daily, true);
    if (daily >= 0.0) dailyStr = "+" + dailyStr;
    updateField(coinsState.pnlText, dailyStr);
    updateColor(coinsState.pnlColor, Coins_SignColorForBar(daily, lightBar));

    double pct = (NetLiquidation != 0.0) ? (daily / NetLiquidation * 100.0) : 0.0;
    std::string pctStr = FormatWithCommas(pct, true);
    if (pct >= 0.0) pctStr = "+" + pctStr;
    updateField(coinsState.pctText, pctStr + "%");
    updateColor(coinsState.pctColor, Coins_SignColorForBar(pct, lightBar));

    updateField(coinsState.realizedText, FormatWithCommas(realized, true));
    updateColor(coinsState.realizedColor, Coins_SignColorForBar(realized, lightBar));

    updateField(coinsState.unrealizedText, FormatWithCommas(unrealized, true));
    updateColor(coinsState.unrealizedColor, Coins_SignColorForBar(unrealized, lightBar));

    double div = Coins_SummaryNumber(summary, "AccruedDividend");
    updateField(coinsState.dividendsText, FormatWithCommas(div, true));
    updateColor(coinsState.dividendsColor, COINS_CLR_PURPLE);

    double acc = Coins_SummaryNumber(summary, "AccruedCash");
    updateField(coinsState.accrualsText, FormatWithCommas(acc, true));
    updateColor(coinsState.accrualsColor, Coins_SignColorForBar(acc, lightBar));

    double bp = Coins_SummaryNumber(summary, "BuyingPower");
    updateField(coinsState.buyingPowerText, FormatWithCommas(bp, false));

    double mm = Coins_SummaryNumber(summary, "MaintMarginReq");
    updateField(coinsState.maintMarginText, FormatWithCommas(mm, false));

    double eur = Coins_SummaryNumber(summary, "EUR_CashBalance");
    updateField(coinsState.eurText, FormatWithCommas(eur, false));
    updateColor(coinsState.eurColor, Coins_SignColorForBar(eur, lightBar));

    double usd = Coins_SummaryNumber(summary, "USD_CashBalance");
    updateField(coinsState.usdText, FormatWithCommas(usd, false));
    updateColor(coinsState.usdColor, Coins_SignColorForBar(usd, lightBar));

    if (changed)
        Coins_Render(hWnd);
}

static void Coins_ShowQuickLinksMenu(HWND hWnd) {
    if (lockHotkeys) return;

    POINT pt;
    GetCursorPos(&pt);

    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;
    for (int i = 0; i < LINKS_COUNT; ++i) {
        if (strcmp(quickLinks[i].label, "Month") == 0 || strcmp(quickLinks[i].label, "Portal") == 0 || strcmp(quickLinks[i].label, "WSB") == 0)
            AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(hMenu, MF_STRING, ID_M_LINKS_BASE + i, quickLinks[i].label);
    }

    SetForegroundWindow(hWnd);
    int cmd = TrackPopupMenu(hMenu,
        TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
        pt.x, pt.y, 0, hWnd, NULL);
    DestroyMenu(hMenu);

    if (cmd >= ID_M_LINKS_BASE && cmd < ID_M_LINKS_BASE + LINKS_COUNT)
        ShellExecuteA(NULL, "open", quickLinks[cmd - ID_M_LINKS_BASE].url, NULL, NULL, SW_SHOWNORMAL);
}

// ─── Exchange Currency (FX conversion) popup ─────────────────────────────────

static double CoinsFx_MidRate() {
    const auto fx = api().fxSnap();
    if (fx->bid > 0.0 && fx->ask > 0.0) return (fx->bid + fx->ask) / 2.0;
    if (fx->last > 0.0)                 return fx->last;
    if (fx->bid > 0.0)                  return fx->bid;
    if (fx->ask > 0.0)                  return fx->ask;
    return 0.0;
}

static void CoinsFx_UpdateTitle(HWND hWnd) {
    const double rate = CoinsFx_MidRate();

    HWND hCombo = GetDlgItem(hWnd, ID_DASHFX_ACTION_COMBO);
    HWND hEdit  = GetDlgItem(hWnd, ID_DASHFX_AMOUNT_EDIT);
    int sel = hCombo ? (int)SendMessage(hCombo, CB_GETCURSEL, 0, 0) : 0;
    bool isBuy = (sel != 1);

    double amount = EditNum(hEdit);

    std::string title = "Exchange: ";
    if (rate > 0.0) {
        if (amount > 0.0) {
            title += std::format("{:.2f} ", amount);
            title += isBuy ? "USD" : "EUR";
            if (isBuy) {
                double receivedEUR = amount / rate;
                title += " = " + FormatWithCommas(receivedEUR) + " EUR";
            } else {
                double receivedUSD = amount * rate;
                title += " = " + FormatWithCommas(receivedUSD) + " USD";
            }
        } else {
            title += std::format("1 EUR = {:.5f} USD", rate);
        }
    } else {
        title += "waiting for rate..";
    }
    SetWindowTextA(hWnd, title.c_str());
}

static void CoinsFx_SubmitAndClose(HWND hWnd) {
    HWND hCombo = GetDlgItem(hWnd, ID_DASHFX_ACTION_COMBO);
    HWND hEdit  = GetDlgItem(hWnd, ID_DASHFX_AMOUNT_EDIT);
    int sel = hCombo ? (int)SendMessage(hCombo, CB_GETCURSEL, 0, 0) : 0;
    bool isBuy = (sel != 1);

    double amount = EditNum(hEdit);

    if (amount > 2.0 && std::isfinite(amount)) {
        const double rate = CoinsFx_MidRate();
        if (rate > 0.0 && std::isfinite(rate)) {
            double quantityEUR = isBuy ? (amount / rate) : amount;
            api().submitCurrencyOrder(isBuy ? "BUY" : "SELL", quantityEUR);
        }
    }
    DestroyWindow(hWnd);
}

struct CoinsFxState {
    Model::Token fxRateToken;
};

static LRESULT CALLBACK CoinsFx_KeySubclassProc(HWND hCtrl, UINT msg, WPARAM wParam, LPARAM lParam,
                                                UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    if (msg == WM_CHAR && uIdSubclass == 2) {
        if (!IsAllowedNumericEditCharacter(wParam))
            return 0;
    }
    if (msg == WM_KEYDOWN) {
        HWND hParent = GetParent(hCtrl);
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hParent);
            return 0;
        }
        if (wParam == VK_RETURN) {
            CoinsFx_SubmitAndClose(hParent);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hCtrl, CoinsFx_KeySubclassProc, uIdSubclass);
    return DefSubclassProc(hCtrl, msg, wParam, lParam);
}

LRESULT CALLBACK WndProcExchange(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;
            auto* state = new CoinsFxState();
            SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

            HWND hCombo = CreateWindowA("COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                10, 10, 140, 200, hWnd, (HMENU)ID_DASHFX_ACTION_COMBO, hInst, NULL);
            SendMessageA(hCombo, CB_ADDSTRING, 0, (LPARAM)"USD to EUR");
            SendMessageA(hCombo, CB_ADDSTRING, 0, (LPARAM)"EUR to USD");
            SendMessage(hCombo, CB_SETCURSEL, 0, 0);

            CreateWindowA("STATIC", "Amount:",
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                160, 14, 55, 18, hWnd, NULL, hInst, NULL);

            HWND hEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "0.00",
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_CENTER,
                218, 10, 90, 24, hWnd, (HMENU)ID_DASHFX_AMOUNT_EDIT, hInst, NULL);

            SetWindowSubclass(hCombo, CoinsFx_KeySubclassProc, 1, 0);
            SetWindowSubclass(hEdit,  CoinsFx_KeySubclassProc, 2, 0);

            api().reqFxRate(hWnd);
            state->fxRateToken = api().model().onTopic(Topic::FxRate, [hWnd] {
                CoinsFx_UpdateTitle(hWnd);
            });
            CoinsFx_UpdateTitle(hWnd);

            SetFocus(hEdit);
            int len = GetWindowTextLengthA(hEdit);
            SendMessageA(hEdit, EM_SETSEL, 0, len);
            break;
        }

        case WM_COMMAND:
            if ((LOWORD(wParam) == ID_DASHFX_ACTION_COMBO && HIWORD(wParam) == CBN_SELCHANGE) ||
                (LOWORD(wParam) == ID_DASHFX_AMOUNT_EDIT  && HIWORD(wParam) == EN_CHANGE)) {
                CoinsFx_UpdateTitle(hWnd);
            }
            break;

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hWnd);
                return 0;
            }
            break;
        }
        case WM_DESTROY:
            if (auto* state = reinterpret_cast<CoinsFxState*>(GetWindowLongPtr(hWnd, GWLP_USERDATA))) {
                state->fxRateToken.reset();
                delete state;
                SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
            }
            api().cancelFxRate(hWnd);
            break;
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);
}

// ─── Lock keyword popup ───────────────────────────────────────────────────

#define ID_LOCK_EDIT 5501

struct LockState {
    bool startupMode = false;
    bool success     = false;
};
static LockState lockState;

static void Lock_TrySubmit(HWND hWnd) {
    HWND hEdit = GetDlgItem(hWnd, ID_LOCK_EDIT);
    std::string text = EditText(hEdit);

    if (lockScreen != text) {
        MessageBoxA(hWnd, "Incorrect Lock Keyword", "Lock Keyword Required", MB_ICONERROR);
        if (hEdit) {
            SetWindowTextA(hEdit, "");
            SetFocus(hEdit);
        }
        return;
    }

    lockState.success = true;

    if (!lockState.startupMode) {
        lockHotkeys = false;
        HWND hCoins = FindWindowA(COINS_CLASS_NAME, NULL);
        if (hCoins && IsWindow(hCoins))
            Coins_Render(hCoins);
        ToggleTWS(SW_SHOW);
    }

    DestroyWindow(hWnd);
}

static LRESULT CALLBACK LockEdit_KeySubclassProc(HWND hCtrl, UINT msg, WPARAM wParam, LPARAM lParam,
                                                 UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    if (msg == WM_CHAR) {
        if (wParam == VK_RETURN || wParam == VK_ESCAPE)
            return 0;
    }
    if (msg == WM_KEYDOWN) {
        HWND hParent = GetParent(hCtrl);
        if (wParam == VK_RETURN) {
            Lock_TrySubmit(hParent);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hParent);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hCtrl, LockEdit_KeySubclassProc, uIdSubclass);
    return DefSubclassProc(hCtrl, msg, wParam, lParam);
}

LRESULT CALLBACK WndProcLock(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;

            CreateWindowA("STATIC", "Enter Lock Keyword:",
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                10, 14, 220, 20, hWnd, NULL, hInst, NULL);

            HWND hEdit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_CENTER | ES_PASSWORD,
                20, 42, 200, 26, hWnd, (HMENU)ID_LOCK_EDIT, hInst, NULL);
            SetWindowSubclass(hEdit, LockEdit_KeySubclassProc, 1, 0);

            SetFocus(hEdit);
            break;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hWnd);
                return 0;
            }
            break;

        case WM_DESTROY:
            break;
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);
}

void StartLock() {
    lockState.success = false;

    HWND hWnd = StartGenericWindow(LOCK_CLASS_NAME, "Enter Lock Keyword", L"TWSAPIClientTradingFloor.Lock", 245, 110);
    if (!hWnd) return;

    HWND hEdit = GetDlgItem(hWnd, ID_LOCK_EDIT);
    if (hEdit) {
        SetWindowTextA(hEdit, "");
        SetFocus(hEdit);
    }
}

static bool PromptLockAtStartup() {
    lockState.startupMode = true;
    lockState.success     = false;

    StartLock();

    HWND hLockWnd = FindWindowA(LOCK_CLASS_NAME, NULL);
    MSG msg;
    while (hLockWnd && IsWindow(hLockWnd) && GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    lockState.startupMode = false;
    return lockState.success;
}

void ShowAlertPopup(const AlertPopupData& a) {
    auto* data = new AlertPopupData(a);
    HWND hwnd = StartGenericWindow(ALERT_NOTIFY_CLASS_NAME, data->title.c_str(), L"Alert Notification", 300, 127, NULL, "", data);
    if (!hwnd || (AlertPopupData*)GetWindowLongPtr(hwnd, GWLP_USERDATA) != data) {
        delete data;
    } else {
        FlashScreen(data->isUp, 1000);
        std::string price = FormatFixed(data->price, 2);
        COLORREF color = data->isUp ? COINS_CLR_GREEN : COINS_CLR_RED;
        Diamonds_AddTitleAlert(data->symbol, data->conId, color, price);
        PlaySound_Async(209);
    }
}

struct CoinsOpenMarketItem { HWND hWnd; std::string symbol; };

static std::vector<CoinsOpenMarketItem> Coins_CollectOpenMarkets() {
    std::vector<CoinsOpenMarketItem> openMarkets;
    openMarkets.reserve(marketStates.size());
    for (const auto& [h, st] : marketStates) {
        if (st && !st->symbol.empty()) openMarkets.push_back({h, st->symbol});
    }
    std::sort(openMarkets.begin(), openMarkets.end(), [](const auto& a, const auto& b) {
        return a.symbol < b.symbol;
    });
    return openMarkets;
}

static void Coins_ShowOpenMarketsMenu(HWND hWnd) {
    if (lockHotkeys) return;

    const auto openMarkets = Coins_CollectOpenMarkets();
    if (openMarkets.empty()) return;

    POINT pt;
    GetCursorPos(&pt);

    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;
    for (size_t i = 0; i < openMarkets.size(); ++i) {
        AppendMenuA(hMenu, MF_STRING, static_cast<UINT_PTR>(i) + 1, openMarkets[i].symbol.c_str());
    }

    SetForegroundWindow(hWnd);
    int cmd = TrackPopupMenu(hMenu,
        TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
        pt.x, pt.y, 0, hWnd, NULL);
    DestroyMenu(hMenu);

    if (cmd >= 1 && static_cast<size_t>(cmd - 1) < openMarkets.size()) {
        HWND target = openMarkets[cmd - 1].hWnd;
        if (target && IsWindow(target)) {
            if (IsIconic(target)) {
                ShowWindow(target, SW_RESTORE);
            } else {
                ShowWindow(target, SW_SHOW);
            }
            SetForegroundWindow(target);
            SetActiveWindow(target);
            SetFocus(target);
        }
    }
}

static void Coins_OnConnectionChanged(HWND hWnd) {
    if (!api().isMarketDataConnected() || !api().isTradingConnected()) {
        coinsState.netLiqBase = {};
        coinsState.missingFxRateLogged = false;
        coinsState.netLiqText      = "--";
        coinsState.positionsText   = "--";
        coinsState.cashText        = "--";
        coinsState.pnlText         = "--";
        coinsState.pctText         = "--";
        coinsState.realizedText    = "--";
        coinsState.unrealizedText  = "--";
        coinsState.dividendsText   = "--";
        coinsState.accrualsText    = "--";
        coinsState.buyingPowerText = "--";
        coinsState.maintMarginText = "--";
        coinsState.eurText         = "--";
        coinsState.usdText         = "--";
        coinsState.pnlColor        = COINS_CLR_GRAY;
        coinsState.pctColor        = COINS_CLR_GRAY;
        coinsState.cashColor       = COINS_CLR_GRAY;
        coinsState.realizedColor   = COINS_CLR_GRAY;
        coinsState.unrealizedColor = COINS_CLR_GRAY;
        coinsState.dividendsColor  = COINS_CLR_PURPLE;
        coinsState.accrualsColor   = COINS_CLR_GRAY;
        coinsState.eurColor        = COINS_CLR_GRAY;
        coinsState.usdColor        = COINS_CLR_GRAY;
        coinsState.currencyCoins   = "--";
        coinsState.openOrdersCount = 0;
        Coins_Render(hWnd);
    }
    UpdateTrayIcon(hWnd);
}

// ─── Coins Floating Taskbar Window ───────────────────────────────────────────

LRESULT CALLBACK WndProcCoins(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMessage && message == taskbarCreatedMessage) {
        Shell_NotifyIconW(NIM_ADD, &nid);
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
        UpdateTrayIcon(hWnd);
        Coins_EnsureAboveTaskbar(hWnd, true);
        Coins_Render(hWnd);
        return 0;
    }

    switch (message) {
        case WM_CREATE: {
            HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;

            Coins_LoadButtonIcons(hInst);

            coinsState.hTooltip = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASS, NULL,
                WS_POPUP | TTS_ALWAYSTIP,
                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                hWnd, NULL, hInst, NULL);
            if (coinsState.hTooltip)
                SetWindowPos(coinsState.hTooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

            coinsState.connectionToken = api().model().onTopic(Topic::Connection, [hWnd] {
                Coins_OnConnectionChanged(hWnd);
            });
            coinsState.accountToken = api().model().onTopic(Topic::Account, [hWnd] {
                Coins_UpdateLabels(hWnd);
            });
            coinsState.quoteToken = api().model().onAnyQuote([hWnd](int conId) {
                if (!calcNetLiquidation) return;
                const auto positions = api().positions();
                auto it = positions->find(conId);
                if (it == positions->end() || it->second.isWatchOnly) return;
                Coins_ScheduleNetLiqRefresh(hWnd);
            });
            coinsState.positionsToken = api().model().onTopic(Topic::Positions, [hWnd] {
                if (calcNetLiquidation) Coins_ScheduleNetLiqRefresh(hWnd);
            });
            coinsState.ttsVoiceToken = api().model().onTopic(Topic::TtsVoice, [hWnd] {
                SharedTts().ReapplySavedVoice();
                if (coinsState.coinsTtsOn) Coins_SpeakDailyPnL();
            });

            BindTrayIcon(hWnd);

            if (RegGetDword(COINS_CLASS_NAME, "Speaker", 0))
                Coins_ToggleTTS(hWnd);

            SetTimer(hWnd, TIMER_MARKET_CLOCK, 1000, NULL);
            SendMessage(hWnd, WM_TIMER, TIMER_MARKET_CLOCK, 0);

            SetTimer(hWnd, TIMER_WATCHDOG, 10000, NULL);
            SetTimer(hWnd, TIMER_WATCHDOG_DELAYED_START, 721, NULL);
            SetTimer(hWnd, TIMER_COINS_TOPMOST, COINS_TOPMOST_MS, NULL);

            Coins_Render(hWnd);
            Coins_EnsureAboveTaskbar(hWnd, true);
            return 0;
        }

        case WM_NCCALCSIZE:
            if (wParam == TRUE) return 0;
            break;

        case WM_NCHITTEST: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (Coins_HitTestButton(hWnd, pt) >= 0 || Coins_HitTestPnl(hWnd, pt) || Coins_HitTestFx(hWnd, pt))
                return HTCLIENT;
            return HTCAPTION;
        }

        case WM_NCLBUTTONDBLCLK:
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt = {};
                GetCursorPos(&pt);
                if (!lockHotkeys && (Coins_HitTestButton(hWnd, pt) >= 0 || Coins_HitTestPnl(hWnd, pt))) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE: {
            if (!coinsState.trackingLeave) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hWnd;
                TrackMouseEvent(&tme);
                coinsState.trackingLeave = true;
            }
            POINT pt = {};
            GetCursorPos(&pt);
            int newBtn = Coins_HitTestButton(hWnd, pt);
            bool newPnl = (newBtn < 0) && Coins_HitTestPnl(hWnd, pt);
            if (!coinsState.hovering || newBtn != coinsState.hoveredButton || newPnl != coinsState.hoveringPnl) {
                coinsState.hovering = true;
                coinsState.hoveredButton = newBtn;
                coinsState.hoveringPnl = newPnl;
                Coins_Render(hWnd);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            coinsState.trackingLeave = false;
            if (coinsState.hoveredButton >= 0 || coinsState.hoveringPnl) {
                coinsState.hoveredButton = -1;
                coinsState.hoveringPnl = false;
                if (!coinsState.trackingNcLeave && !coinsState.sizingOrMoving)
                    coinsState.hovering = false;
                Coins_Render(hWnd);
            }
            return 0;

        case WM_NCMOUSEMOVE: {
            if (!coinsState.trackingNcLeave) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE | TME_NONCLIENT;
                tme.hwndTrack = hWnd;
                TrackMouseEvent(&tme);
                coinsState.trackingNcLeave = true;
            }
            if (!coinsState.hovering || coinsState.hoveredButton >= 0 || coinsState.hoveringPnl) {
                coinsState.hovering = true;
                coinsState.hoveredButton = -1;
                coinsState.hoveringPnl = false;
                Coins_Render(hWnd);
            }
            return DefWindowProc(hWnd, message, wParam, lParam);
        }

        case WM_NCMOUSELEAVE:
            coinsState.trackingNcLeave = false;
            if (!coinsState.trackingLeave && !coinsState.sizingOrMoving) {
                coinsState.hovering = false;
                coinsState.hoveredButton = -1;
                coinsState.hoveringPnl = false;
                Coins_Render(hWnd);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            if (lockHotkeys) return 0;
            POINT pt = {};
            GetCursorPos(&pt);
            int btn = Coins_HitTestButton(hWnd, pt);
            if (btn >= 0) {
                coinsState.pressedButton = btn;
                SetCapture(hWnd);
                Coins_Render(hWnd);
                return 0;
            }
            if (Coins_HitTestPnl(hWnd, pt)) {
                coinsState.pressedPnl = true;
                SetCapture(hWnd);
                Coins_Render(hWnd);
                return 0;
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            int wasBtn = coinsState.pressedButton;
            bool wasPnl = coinsState.pressedPnl;
            if (wasBtn >= 0 || wasPnl) {
                coinsState.pressedButton = -1;
                coinsState.pressedPnl = false;
                ReleaseCapture();
                Coins_Render(hWnd);

                if (!lockHotkeys) {
                    POINT pt = {};
                    GetCursorPos(&pt);
                    if (wasBtn >= 0 && Coins_HitTestButton(hWnd, pt) == wasBtn) {
                        SendMessage(hWnd, WM_COMMAND, coinsState.buttons[wasBtn].id, 0);
                    } else if (wasPnl && Coins_HitTestPnl(hWnd, pt)) {
                        Coins_ToggleTTS(hWnd);
                    }
                }
                return 0;
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            if (lockHotkeys) return 0;
            POINT pt = {};
            GetCursorPos(&pt);
            int btn = Coins_HitTestButton(hWnd, pt);
            if (btn >= 0 && coinsState.buttons[btn].id == ID_MB_EXCHANGE) {
                StartForexMarket();
                return 0;
            }
            if (btn >= 0 && coinsState.buttons[btn].id == ID_MB_MARKET) {
                Coins_ShowOpenMarketsMenu(hWnd);
                return 0;
            }
            Coins_ShowQuickLinksMenu(hWnd);
            return 0;
        }

        case WM_NCRBUTTONUP:
            Coins_ShowQuickLinksMenu(hWnd);
            return 0;

        case WM_ENTERSIZEMOVE:
            coinsState.sizingOrMoving = true;
            Coins_Render(hWnd);
            return 0;

        case WM_EXITSIZEMOVE: {
            coinsState.sizingOrMoving = false;
            POINT pt = {};
            RECT rc = {};
            GetCursorPos(&pt);
            GetWindowRect(hWnd, &rc);
            coinsState.hovering = (PtInRect(&rc, pt) != FALSE);
            Coins_Render(hWnd);
            Coins_SaveBarPosition(hWnd);
            Coins_EnsureAboveTaskbar(hWnd, true);
            return 0;
        }

        case WM_MOVE:
            SetTimer(hWnd, TIMER_SAVE_WINPOS, SAVE_WINPOS_DEBOUNCE_MS, NULL);
            return 0;

        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            Coins_Render(hWnd);
            Coins_EnsureAboveTaskbar(hWnd, true);
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_COINS_NETLIQ) {
                KillTimer(hWnd, TIMER_COINS_NETLIQ);
                coinsState.netLiqRefreshPending = false;
                if (calcNetLiquidation && api().isMarketDataConnected() && api().isTradingConnected())
                    Coins_UpdateLabels(hWnd);
            } else if (wParam == TIMER_MARKET_CLOCK) {
                UpdateMarketClock(hWnd);
            } else if (wParam == TIMER_COINS_SPEAKER) {
                Coins_SpeakDailyPnL();
            } else if (wParam == TIMER_COINS_TOPMOST) {
                if (!coinsState.sizingOrMoving)
                    Coins_EnsureAboveTaskbar(hWnd, false);
            } else if (wParam == TIMER_SAVE_WINPOS) {
                KillTimer(hWnd, TIMER_SAVE_WINPOS);
                Coins_SaveBarPosition(hWnd);
            } else if (wParam == TIMER_WATCHDOG || wParam == TIMER_WATCHDOG_DELAYED_START) {
                if (wParam == TIMER_WATCHDOG_DELAYED_START)
                    KillTimer(hWnd, TIMER_WATCHDOG_DELAYED_START);
                if (coinsState.shouldBeConnected && !api().isConnected()) {
                    if (EnsureGatewayRunning(hWnd))
                        EnsureGatewayLoggedIn(hWnd);
                    int port = ToLowerAscii(std::filesystem::path(pathGateway).filename().string()) == "ibgateway.exe" ? 4001 : 7496;
                    api().connect(addressGateway, port, clientIdGateway, groupIdGateway);
                } else if (!coinsState.shouldBeConnected && api().isConnected()) {
                    api().disconnect();
                }
            }
            return 0;

        case WM_TRAYICON: {
            WORD trayEvent = LOWORD(lParam);
            if (trayEvent == WM_LBUTTONUP) {
                ShowWindow(hWnd, SW_SHOW);
                Coins_EnsureAboveTaskbar(hWnd, true);
                SetForegroundWindow(hWnd);
                SetActiveWindow(hWnd);
                SetFocus(hWnd);
            } else if (trayEvent == WM_RBUTTONUP || trayEvent == WM_CONTEXTMENU) {
                POINT pt;
                GetCursorPos(&pt);
                SetForegroundWindow(hWnd);

                bool bKeepMenuAlive = true;

                while (bKeepMenuAlive) {
                    HMENU hMenu = CreatePopupMenu();
                    if (!hMenu) break;

                    if (api().isConnected()) {
                        std::wstring accText = std::wstring(L"Account: ") + StringToWide(api().account()->accountId);
                        AppendMenuW(hMenu, (MF_STRING | MF_GRAYED), 0, accText.c_str());
                        AppendMenuW(hMenu, MF_STRING, ID_M_DISCONNECT, L"Disconnect");
                    } else {
                        AppendMenuW(hMenu, MF_STRING, ID_M_CONNECT, L"Connect");
                    }

                    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

                    int hasSubmenus = 0;
                    auto appendTopToggle = [&](UINT id, bool pinned, const std::wstring& name) {
                        hasSubmenus++;
                        std::wstring label = (pinned ? L"[ ★ ] " : L"[  ] ") + name;
                        AppendMenuW(hMenu, MF_STRING, id, label.c_str());
                    };
                    if (FindWindowA(DIAMONDS_CLASS_NAME, NULL)) appendTopToggle(ID_M_DIAMONDS, IsWindowAlwaysOnTop(DIAMONDS_CLASS_NAME), L"Diamonds");
                    if (FindWindowA(ORDERS_CLASS_NAME, NULL))   appendTopToggle(ID_M_ORDERS,   IsWindowAlwaysOnTop(ORDERS_CLASS_NAME),   L"Orders");

                    const auto openMarkets = Coins_CollectOpenMarkets();
                    for (size_t i = 0; i < openMarkets.size() && i < ID_M_MARKET_MAX; ++i) {
                        appendTopToggle(ID_M_MARKET_BASE + (int)i,
                                        IsMarketAlwaysOnTop(openMarkets[i].symbol),
                                        L"Market: " + StringToWide(openMarkets[i].symbol));
                    }

                    if (FindWindowA(DEBUGLOG_CLASS_NAME, NULL)) appendTopToggle(ID_M_DEBUGLOG, IsWindowAlwaysOnTop(DEBUGLOG_CLASS_NAME), L"Debug Log");

                    if (hasSubmenus) AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

                    AppendMenuW(hMenu, MF_STRING, ID_M_SETTINGS, L"Settings");
                    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(hMenu, MF_STRING, ID_M_EXIT, L"Exit");

                    int selectedCmd = TrackPopupMenu(hMenu,
                        TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                        pt.x, pt.y, 0, hWnd, NULL);

                    switch (selectedCmd) {
                        case 0:
                            bKeepMenuAlive = false;
                            break;

                        case ID_M_COINS:
                        case ID_M_DIAMONDS:
                        case ID_M_ORDERS:
                        case ID_M_DEBUGLOG:
                            SendMessage(hWnd, WM_COMMAND, selectedCmd, 0);
                            break;

                        case ID_M_CONNECT:
                        case ID_M_DISCONNECT:
                        case ID_M_SETTINGS:
                        case ID_M_EXIT:
                            PostMessage(hWnd, WM_COMMAND, selectedCmd, 0);
                            bKeepMenuAlive = false;
                            break;

                        default:
                            if (selectedCmd >= ID_M_MARKET_BASE && selectedCmd < ID_M_MARKET_BASE + ID_M_MARKET_MAX) {
                                SendMessage(hWnd, WM_COMMAND, selectedCmd, 0);
                            } else {
                                PostMessage(hWnd, WM_COMMAND, selectedCmd, 0);
                                bKeepMenuAlive = false;
                            }
                            break;
                    }

                    DestroyMenu(hMenu);
                    if (!IsWindow(hWnd)) break;
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                ShowWindow(hWnd, SW_HIDE);
                ToggleTWS(SW_HIDE);
                return 0;
            }
            if (wParam == VK_SCROLL) {
                if (lockHotkeys) {
                    if (lockScreen.empty()) {
                        lockHotkeys = false;
                        Coins_Render(hWnd);
                        ToggleTWS(SW_SHOW);
                    } else {
                        StartLock();
                    }
                } else {
                    lockHotkeys = true;
                    Coins_Render(hWnd);
                    ToggleTWS(SW_HIDE);
                }
                return 0;
            }
            break;

        case WM_SHOWWINDOW:
            if (!lockHotkeys && wParam == TRUE)
                ToggleTWS(SW_SHOW);
            break;

        case WM_COMMAND: {
            WORD id = LOWORD(wParam);
            switch (id) {
                case ID_M_CONNECT:
                    coinsState.shouldBeConnected = true;
                    SendMessage(hWnd, WM_TIMER, TIMER_WATCHDOG, 0);
                    break;
                case ID_M_DISCONNECT:
                    coinsState.shouldBeConnected = false;
                    SendMessage(hWnd, WM_TIMER, TIMER_WATCHDOG, 0);
                    break;
                case ID_M_EXIT_SOFT:
                    killGatewayOnExit = false;
                    [[fallthrough]];
                case ID_M_EXIT:
                    DestroyWindow(hWnd);
                    break;
                case ID_MB_DIAMONDS:
                    StartDiamonds();
                    break;
                case ID_MB_EXCHANGE:
                    StartGenericWindow(COINS_EXCHANGE_CLASS_NAME, "Exchange", L"TWSAPIClientTradingFloor.ExchangeCurrency", 320, 70);
                    break;
                case ID_MB_MARKET:
                    StartMarket();
                    break;
                case ID_M_SETTINGS:
                    StartSettings();
                    break;
                case ID_MB_ORDERS:
                    StartOrders();
                    break;
                case ID_M_COINS:
                    Coins_EnsureAboveTaskbar(hWnd, true);
                    break;
                case ID_M_DIAMONDS:
                    ToggleWindowAlwaysOnTop(DIAMONDS_CLASS_NAME);
                    break;
                case ID_M_DEBUGLOG:
                    ToggleWindowAlwaysOnTop(DEBUGLOG_CLASS_NAME);
                    break;
                case ID_M_ORDERS:
                    ToggleWindowAlwaysOnTop(ORDERS_CLASS_NAME);
                    break;
                default:
                    if (id >= ID_M_MARKET_BASE && id < ID_M_MARKET_BASE + ID_M_MARKET_MAX) {
                        const auto openMarkets = Coins_CollectOpenMarkets();
                        int index = id - ID_M_MARKET_BASE;
                        if (index >= 0 && index < (int)openMarkets.size())
                            ToggleMarketAlwaysOnTop(openMarkets[index].hWnd, openMarkets[index].symbol);
                    }
                    break;
            }
            return 0;
        }

        case WM_CLOSE:
            ShowWindow(hWnd, SW_HIDE);
            ToggleTWS(SW_HIDE);
            return 0;

        case WM_DESTROY:
            KillTimer(hWnd, TIMER_COINS_NETLIQ);
            KillTimer(hWnd, TIMER_MARKET_CLOCK);
            KillTimer(hWnd, TIMER_WATCHDOG);
            KillTimer(hWnd, TIMER_WATCHDOG_DELAYED_START);
            KillTimer(hWnd, TIMER_COINS_TOPMOST);
            KillTimer(hWnd, TIMER_SAVE_WINPOS);
            Coins_SaveBarPosition(hWnd);

            appShuttingDown = true;
            EnumThreadWindows(GetCurrentThreadId(), [](HWND child, LPARAM coinsParam) -> BOOL {
                HWND coinsWnd = reinterpret_cast<HWND>(coinsParam);
                if (child != coinsWnd && IsWindow(child)) {
                    char cls[64] = {};
                    if (GetClassNameA(child, cls, sizeof(cls)) > 0) {
                        if (strcmp(cls, DIAMONDS_CLASS_NAME) == 0 ||
                            strcmp(cls, ORDERS_CLASS_NAME) == 0 ||
                            strcmp(cls, MARKET_CLASS_NAME) == 0 ||
                            strcmp(cls, MARKET_SEARCH_CLASS_NAME) == 0 ||
                            strcmp(cls, SETTINGS_CLASS_NAME) == 0 ||
                            strcmp(cls, DEBUGLOG_CLASS_NAME) == 0 ||
                            strcmp(cls, COINS_EXCHANGE_CLASS_NAME) == 0 ||
                            strcmp(cls, ALERTS_EDITOR_CLASS_NAME) == 0 ||
                            strcmp(cls, ALERT_NOTIFY_CLASS_NAME) == 0 ||
                            strcmp(cls, TICKERTAPE_CLASS_NAME) == 0) {
                            DestroyWindow(child);
                        }
                    }
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(hWnd));

            api().disconnect();
            api().shutdown();
            KillGateway();
            coinsState.connectionToken.reset();
            coinsState.accountToken.reset();
            coinsState.ttsVoiceToken.reset();
            coinsState.quoteToken.reset();
            coinsState.positionsToken.reset();
            Shell_NotifyIconW(NIM_DELETE, &nid);

            if (coinsState.coinsTtsOn) {
                KillTimer(hWnd, TIMER_COINS_SPEAKER);
                SharedTts().Release();
            }
            if (coinsState.hTooltip && IsWindow(coinsState.hTooltip))
                DestroyWindow(coinsState.hTooltip);

            coinsState = {};
            Settings_Market_CleanupOldWindows();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProc(hWnd, message, wParam, lParam);
}

void StartCoins(HINSTANCE hInst) {
    HWND existing = FindWindowA(COINS_CLASS_NAME, NULL);
    if (existing && IsWindow(existing)) {
        ShowWindow(existing, SW_SHOW);
        Coins_EnsureAboveTaskbar(existing, true);
        SetForegroundWindow(existing);
        return;
    }

    int rightX = 0, topY = 0, height = COINS_DEFAULT_HEIGHT;
    if (!Coins_LoadBarPosition(rightX, topY, height))
        Coins_GetDefaultAnchor(rightX, topY, height);

    coinsState.barHeight = height;
    const int initW = 760;
    const int initX = std::max(0, rightX - initW);

    HWND hWnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        COINS_CLASS_NAME,
        "Trading Floor",
        WS_POPUP | WS_VISIBLE,
        initX, topY, initW, height,
        NULL, NULL, hInst, NULL
    );
    if (hWnd) {
        Coins_Render(hWnd);
        Coins_EnsureAboveTaskbar(hWnd, true);
    }
}