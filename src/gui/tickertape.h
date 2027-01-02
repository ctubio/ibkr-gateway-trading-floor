#pragma once

static HWND hTickerTape = NULL;

static constexpr UINT_PTR TIMER_TICKERTAPE_TOPMOST = 6031;
static constexpr UINT     TICKERTAPE_TOPMOST_MS    = 300;
static constexpr int      TICKERTAPE_RESIZE_EDGE   = 8;
static constexpr int      TICKERTAPE_MIN_WIDTH     = 80;
static constexpr int      TICKERTAPE_MIN_HEIGHT    = 24;
static constexpr int      TICKERTAPE_DEFAULT_WIDTH = 480;
static constexpr int      TICKERTAPE_DEFAULT_HEIGHT = 40;
static constexpr size_t   TICKERTAPE_EVENTS_MAX    = DIAMONDS_TITLE_EVENTS_MAX;

struct TickerTapeEvent {
    std::string text;
    COLORREF color = 0;
    int conId = 0;
    std::string symbol;
};

struct TickerTapeHitRect {
    RECT rect = {};
    int conId = 0;
    std::string symbol;
};

static std::deque<TickerTapeEvent>   g_tickerTapeEvents;
static std::vector<TickerTapeHitRect> g_tickerTapeHitRects;
static bool g_tickerTapeHovering = false;
static bool g_tickerTapeSizingOrMoving = false;
static bool g_tickerTapeTrackingNcLeave = false;
static bool g_tickerTapeTrackingLeave = false;
static int  g_tickerTapeHoveredIdx = -1;

static bool TickerTape_IsLightTaskbar() {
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

static void TickerTape_GetDefaultRect(int& x, int& y, int& w, int& h) {
    HWND hTaskbar = FindWindowA("Shell_TrayWnd", NULL);
    RECT tb = {};
    if (hTaskbar && IsWindow(hTaskbar) && GetWindowRect(hTaskbar, &tb)) {
        int tbW = tb.right - tb.left;
        int tbH = tb.bottom - tb.top;
        if (tbW > TICKERTAPE_MIN_WIDTH && tbH >= TICKERTAPE_MIN_HEIGHT) {
            w = std::min(TICKERTAPE_DEFAULT_WIDTH, tbW);
            h = std::clamp(tbH, TICKERTAPE_MIN_HEIGHT, 64);
            x = tb.left + (tbW - w) / 2;
            y = tb.top;
            return;
        }
    }
    w = TICKERTAPE_DEFAULT_WIDTH;
    h = TICKERTAPE_DEFAULT_HEIGHT;
    x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    y = GetSystemMetrics(SM_CYSCREEN) - h;
}

static bool TickerTape_LoadPosition(int& x, int& y, int& w, int& h) {
    HKEY hKey;
    std::string fullPath = std::format("{}\\{}", APP_REG_ROOT, TICKERTAPE_CLASS_NAME);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;

    DWORD dX = 0, dY = 0, dW = 0, dH = 0;
    DWORD type = 0, dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Window_X", NULL, &type, (LPBYTE)&dX, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Window_Y", NULL, &type, (LPBYTE)&dY, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Window_W", NULL, &type, (LPBYTE)&dW, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    dwSize = sizeof(DWORD);
    if (RegQueryValueExA(hKey, "Window_H", NULL, &type, (LPBYTE)&dH, &dwSize) != ERROR_SUCCESS || type != REG_DWORD || dwSize != sizeof(DWORD)) { RegCloseKey(hKey); return false; }
    RegCloseKey(hKey);

    long long readX = static_cast<int>(dX);
    long long readY = static_cast<int>(dY);
    long long readW = static_cast<int>(dW);
    long long readH = static_cast<int>(dH);
    if (readW < TICKERTAPE_MIN_WIDTH || readH < TICKERTAPE_MIN_HEIGHT || readW > 10000 || readH > 1000)
        return false;

    RECT rc = {
        static_cast<LONG>(std::clamp<long long>(readX, -100000, 100000)),
        static_cast<LONG>(std::clamp<long long>(readY, -100000, 100000)),
        static_cast<LONG>(std::clamp<long long>(readX + readW, -100000, 100000)),
        static_cast<LONG>(std::clamp<long long>(readY + readH, -100000, 100000))
    };

    // Clamp to the full monitor rect (rcMonitor), NOT rcWork, so the window
    // can stay parked on top of the taskbar across restarts.
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONULL);
    if (!hMon)
        hMon = MonitorFromPoint(POINT{ rc.left, rc.top }, MONITOR_DEFAULTTONEAREST);

    if (hMon) {
        MONITORINFO mi = { sizeof(MONITORINFO) };
        if (GetMonitorInfo(hMon, &mi)) {
            const RECT& mon = mi.rcMonitor;
            if (readW > (mon.right - mon.left)) readW = mon.right - mon.left;
            if (readH > (mon.bottom - mon.top)) readH = mon.bottom - mon.top;
            if (readX + readW > mon.right)  readX = mon.right - readW;
            if (readY + readH > mon.bottom) readY = mon.bottom - readH;
            if (readX < mon.left) readX = mon.left;
            if (readY < mon.top)  readY = mon.top;
        }
    }

    x = static_cast<int>(readX);
    y = static_cast<int>(readY);
    w = static_cast<int>(readW);
    h = static_cast<int>(readH);
    return true;
}

static void TickerTape_SavePosition(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;
    RECT rc = {};
    if (!GetWindowRect(hWnd, &rc)) return;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w < TICKERTAPE_MIN_WIDTH || h < TICKERTAPE_MIN_HEIGHT) return;
    SaveWinPositionRaw(TICKERTAPE_CLASS_NAME, rc.left, rc.top, w, h);
}

static bool TickerTape_IsTaskbarAbove(HWND hWnd) {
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

static void TickerTape_EnsureAboveTaskbar(HWND hWnd, bool force = false) {
    if (!hWnd || !IsWindow(hWnd) || !IsWindowVisible(hWnd)) return;
    if (force || TickerTape_IsTaskbarAbove(hWnd)) {
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void TickerTape_AddRoundedRectPath(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static int TickerTape_HitTestIndex(HWND hWnd, POINT screenPt) {
    POINT pt = screenPt;
    if (!ScreenToClient(hWnd, &pt)) return -1;
    for (int i = 0; i < static_cast<int>(g_tickerTapeHitRects.size()); ++i) {
        if (PtInRect(&g_tickerTapeHitRects[i].rect, pt))
            return i;
    }
    return -1;
}

static void TickerTape_Render(HWND hWnd) {
    if (!hWnd || !IsWindow(hWnd)) return;

    g_tickerTapeHitRects.clear();

    RECT rc = {};
    if (!GetWindowRect(hWnd, &rc)) return;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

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
    bmi.bmiHeader.biHeight      = -h; // top-down DIB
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

        // Alpha=1 background is visually transparent yet remains hit-testable
        // across the whole window so dragging/resizing works on empty pixels too.
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.Clear(Gdiplus::Color(1, 0, 0, 0));
        g.SetCompositingMode(Gdiplus::CompositingModeSourceOver);

        const bool lightBar = TickerTape_IsLightTaskbar();
        const bool showChrome = g_tickerTapeHovering || g_tickerTapeSizingOrMoving || g_tickerTapeHoveredIdx >= 0;

        if (showChrome) {
            Gdiplus::RectF box(0.5f, 1.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 3.5f);
            Gdiplus::GraphicsPath path;
            TickerTape_AddRoundedRectPath(path, box, 5.0f);

            Gdiplus::SolidBrush bgBrush(lightBar
                ? Gdiplus::Color(110, 240, 240, 245)
                : Gdiplus::Color(110, 24, 24, 34));
            g.FillPath(&bgBrush, &path);

            Gdiplus::Pen borderPen(lightBar
                ? Gdiplus::Color(140, 90, 90, 100)
                : Gdiplus::Color(140, 150, 150, 165), 1.0f);
            g.DrawPath(&borderPen, &path);

            // Subtle left/right horizontal resize grip indicators
            Gdiplus::Pen gripPen(lightBar
                ? Gdiplus::Color(180, 70, 70, 80)
                : Gdiplus::Color(180, 195, 195, 210), 1.5f);
            float cy = static_cast<float>(h) * 0.5f;
            float halfGrip = std::min(7.0f, static_cast<float>(h) * 0.22f);
            g.DrawLine(&gripPen, 5.5f, cy - halfGrip, 5.5f, cy + halfGrip);
            g.DrawLine(&gripPen, static_cast<float>(w) - 5.5f, cy - halfGrip,
                                 static_cast<float>(w) - 5.5f, cy + halfGrip);
        }

        Gdiplus::FontFamily ff(L"Proxima Nova");
        const wchar_t* fontName = ff.IsAvailable() ? L"Proxima Nova" : L"Segoe UI";
        const float fontSize = std::clamp(static_cast<float>(h) * 0.36f, 13.0f, 18.0f);
        Gdiplus::Font font(fontName, fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentNear);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        const float padX = static_cast<float>(TICKERTAPE_RESIZE_EDGE + 4);
        const float maxX = static_cast<float>(w) - padX;
        const float segGap = 10.0f;

        const COLORREF neutralText = lightBar ? RGB(28, 28, 36) : RGB(240, 240, 245);
        Gdiplus::SolidBrush shadowBrush(lightBar
            ? Gdiplus::Color(135, 255, 255, 255)
            : Gdiplus::Color(180, 0, 0, 0));

        if (!g_tickerTapeEvents.empty()) {
            float x = padX;
            int drawIdx = 0;
            for (const auto& ev : g_tickerTapeEvents) {
                std::wstring ws;
                try { ws = StringToWide(ev.text); } catch (...) { continue; }
                if (ws.empty()) continue;

                Gdiplus::RectF measured;
                g.MeasureString(ws.c_str(), -1, &font, Gdiplus::PointF(0.0f, 0.0f), &fmt, &measured);
                float segW = std::ceil(measured.Width);
                if (x + segW > maxX) break;

                if (drawIdx == g_tickerTapeHoveredIdx) {
                    Gdiplus::RectF pill(x - 4.0f, 4.0f, segW + 8.0f, static_cast<float>(h) - 8.0f);
                    Gdiplus::GraphicsPath ppath;
                    TickerTape_AddRoundedRectPath(ppath, pill, 4.0f);
                    Gdiplus::SolidBrush pb(lightBar
                        ? Gdiplus::Color(48, 0, 0, 0)
                        : Gdiplus::Color(50, 255, 255, 255));
                    g.FillPath(&pb, &ppath);
                }

                Gdiplus::RectF textRect(x, 0.0f, segW + 4.0f, static_cast<float>(h));
                Gdiplus::RectF shadowRect(textRect.X + 1.0f, textRect.Y + 1.0f, textRect.Width, textRect.Height);
                g.DrawString(ws.c_str(), -1, &font, shadowRect, &fmt, &shadowBrush);

                COLORREF clr = ev.color ? ev.color : neutralText;
                Gdiplus::SolidBrush textBrush(Gdiplus::Color(250, GetRValue(clr), GetGValue(clr), GetBValue(clr)));
                g.DrawString(ws.c_str(), -1, &font, textRect, &fmt, &textBrush);

                if (ev.conId > 0) {
                    RECT hit = {
                        static_cast<LONG>(std::floor(x - 2.0f)),
                        2,
                        static_cast<LONG>(std::ceil(x + segW + 2.0f)),
                        h - 2
                    };
                    g_tickerTapeHitRects.push_back({ hit, ev.conId, ev.symbol });
                    ++drawIdx;
                }

                x += segW + segGap;
            }
        } else if (showChrome) {
            Gdiplus::StringFormat centerFmt;
            centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
            centerFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            centerFmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            centerFmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

            Gdiplus::Font hintFont(fontName, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::RectF textRect(padX, 0.0f, std::max(0.0f, maxX - padX), static_cast<float>(h));
            Gdiplus::SolidBrush hintBrush(lightBar
                ? Gdiplus::Color(150, 50, 50, 60)
                : Gdiplus::Color(150, 200, 205, 215));
            g.DrawString(L"Ticker tape", -1, &hintFont, textRect, &centerFmt, &hintBrush);
        }

        g.Flush();
    }

    POINT ptDst = { rc.left, rc.top };
    POINT ptSrc = { 0, 0 };
    SIZE  sz    = { w, h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hWnd, hdcScreen, &ptDst, &sz, hdcMem.get(), &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(hdcMem.get(), hOldBmp);
    ReleaseDC(NULL, hdcScreen);
}

void TickerTape_AddEvent(const std::string& symbol, int conId, COLORREF color, const std::string& price) {
    std::string displayPrice = price;
    if (displayPrice.size() >= 3 && displayPrice.compare(displayPrice.size() - 3, 3, ".00") == 0)
        displayPrice.erase(displayPrice.size() - 3);

    g_tickerTapeEvents.push_front({ symbol + " " + displayPrice, color, conId, symbol });
    while (g_tickerTapeEvents.size() > TICKERTAPE_EVENTS_MAX)
        g_tickerTapeEvents.pop_back();

    if (hTickerTape && IsWindow(hTickerTape) && IsWindowVisible(hTickerTape))
        TickerTape_Render(hTickerTape);
}

LRESULT CALLBACK WndProcTickerTape(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMessage && message == taskbarCreatedMessage) {
        TickerTape_EnsureAboveTaskbar(hWnd, true);
        TickerTape_Render(hWnd);
        return 0;
    }

    switch (message) {
        case WM_CREATE:
            SetTimer(hWnd, TIMER_TICKERTAPE_TOPMOST, TICKERTAPE_TOPMOST_MS, NULL);
            TickerTape_Render(hWnd);
            TickerTape_EnsureAboveTaskbar(hWnd, true);
            return 0;

        case WM_NCCALCSIZE:
            if (wParam == TRUE) return 0;
            break;

        case WM_NCHITTEST: {
            RECT rc = {};
            GetWindowRect(hWnd, &rc);
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (pt.x >= rc.left && pt.x < rc.left + TICKERTAPE_RESIZE_EDGE)
                return HTLEFT;
            if (pt.x > rc.right - TICKERTAPE_RESIZE_EDGE && pt.x <= rc.right)
                return HTRIGHT;
            if (TickerTape_HitTestIndex(hWnd, pt) >= 0)
                return HTCLIENT;
            return HTCAPTION;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt = {};
                GetCursorPos(&pt);
                if (TickerTape_HitTestIndex(hWnd, pt) >= 0) {
                    SetCursor(LoadCursor(NULL, IDC_HAND));
                    return TRUE;
                }
            }
            break;

        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ClientToScreen(hWnd, &pt);
            int idx = TickerTape_HitTestIndex(hWnd, pt);
            if (idx >= 0) {
                const auto& hit = g_tickerTapeHitRects[idx];
                if (!hit.symbol.empty())
                    Settings_Market_AddRecent(hit.symbol, hit.conId);
                api().updateDisplayGroup(hit.conId);
                return 0;
            }
            break;
        }

        case WM_LBUTTONDBLCLK: {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ClientToScreen(hWnd, &pt);
            int idx = TickerTape_HitTestIndex(hWnd, pt);
            if (idx >= 0 && !lockHotkeys) {
                const auto& hit = g_tickerTapeHitRects[idx];
                if (!hit.symbol.empty())
                    StartMarket(hit.symbol, hit.conId);
                return 0;
            }
            break;
        }

        case WM_NCLBUTTONDBLCLK:
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = TICKERTAPE_MIN_WIDTH;
            mmi->ptMinTrackSize.y = TICKERTAPE_MIN_HEIGHT;
            int fixedH = static_cast<int>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
            if (fixedH >= TICKERTAPE_MIN_HEIGHT) {
                mmi->ptMinTrackSize.y = fixedH;
                mmi->ptMaxTrackSize.y = fixedH;
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!g_tickerTapeTrackingLeave) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hWnd;
                TrackMouseEvent(&tme);
                g_tickerTapeTrackingLeave = true;
            }
            POINT pt = {};
            GetCursorPos(&pt);
            int idx = TickerTape_HitTestIndex(hWnd, pt);
            if (!g_tickerTapeHovering || idx != g_tickerTapeHoveredIdx) {
                g_tickerTapeHovering = true;
                g_tickerTapeHoveredIdx = idx;
                TickerTape_Render(hWnd);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            g_tickerTapeTrackingLeave = false;
            if (g_tickerTapeHoveredIdx >= 0 || (!g_tickerTapeTrackingNcLeave && !g_tickerTapeSizingOrMoving)) {
                g_tickerTapeHoveredIdx = -1;
                if (!g_tickerTapeTrackingNcLeave && !g_tickerTapeSizingOrMoving)
                    g_tickerTapeHovering = false;
                TickerTape_Render(hWnd);
            }
            return 0;

        case WM_NCMOUSEMOVE: {
            if (!g_tickerTapeTrackingNcLeave) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE | TME_NONCLIENT;
                tme.hwndTrack = hWnd;
                TrackMouseEvent(&tme);
                g_tickerTapeTrackingNcLeave = true;
            }
            if (!g_tickerTapeHovering || g_tickerTapeHoveredIdx >= 0) {
                g_tickerTapeHovering = true;
                g_tickerTapeHoveredIdx = -1;
                TickerTape_Render(hWnd);
            }
            return DefWindowProc(hWnd, message, wParam, lParam);
        }

        case WM_NCMOUSELEAVE:
            g_tickerTapeTrackingNcLeave = false;
            if (!g_tickerTapeTrackingLeave && !g_tickerTapeSizingOrMoving) {
                g_tickerTapeHovering = false;
                g_tickerTapeHoveredIdx = -1;
                TickerTape_Render(hWnd);
            }
            return 0;

        case WM_ENTERSIZEMOVE:
            g_tickerTapeSizingOrMoving = true;
            TickerTape_Render(hWnd);
            return 0;

        case WM_EXITSIZEMOVE: {
            g_tickerTapeSizingOrMoving = false;
            POINT pt = {};
            RECT rc = {};
            GetCursorPos(&pt);
            GetWindowRect(hWnd, &rc);
            g_tickerTapeHovering = (PtInRect(&rc, pt) != FALSE);
            g_tickerTapeHoveredIdx = g_tickerTapeHovering ? TickerTape_HitTestIndex(hWnd, pt) : -1;
            TickerTape_Render(hWnd);
            TickerTape_SavePosition(hWnd);
            TickerTape_EnsureAboveTaskbar(hWnd, true);
            return 0;
        }

        case WM_SIZE:
            TickerTape_Render(hWnd);
            SetTimer(hWnd, TIMER_SAVE_WINPOS, SAVE_WINPOS_DEBOUNCE_MS, NULL);
            return 0;

        case WM_MOVE:
            SetTimer(hWnd, TIMER_SAVE_WINPOS, SAVE_WINPOS_DEBOUNCE_MS, NULL);
            return 0;

        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            TickerTape_Render(hWnd);
            TickerTape_EnsureAboveTaskbar(hWnd, true);
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_TICKERTAPE_TOPMOST) {
                if (!g_tickerTapeSizingOrMoving)
                    TickerTape_EnsureAboveTaskbar(hWnd, false);
                return 0;
            }
            if (wParam == TIMER_SAVE_WINPOS) {
                KillTimer(hWnd, TIMER_SAVE_WINPOS);
                TickerTape_SavePosition(hWnd);
                return 0;
            }
            break;

        case WM_DESTROY:
            KillTimer(hWnd, TIMER_TICKERTAPE_TOPMOST);
            KillTimer(hWnd, TIMER_SAVE_WINPOS);
            TickerTape_SavePosition(hWnd);
            g_tickerTapeHovering = false;
            g_tickerTapeSizingOrMoving = false;
            g_tickerTapeTrackingNcLeave = false;
            g_tickerTapeTrackingLeave = false;
            g_tickerTapeHoveredIdx = -1;
            g_tickerTapeHitRects.clear();
            if (hTickerTape == hWnd)
                hTickerTape = NULL;
            return 0;
    }

    return DefWindowProc(hWnd, message, wParam, lParam);
}

static void TickerTape_Create() {
    if (hTickerTape && IsWindow(hTickerTape)) return;

    int x = 0, y = 0, w = TICKERTAPE_DEFAULT_WIDTH, h = TICKERTAPE_DEFAULT_HEIGHT;
    if (!TickerTape_LoadPosition(x, y, w, h))
        TickerTape_GetDefaultRect(x, y, w, h);

    hTickerTape = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        TICKERTAPE_CLASS_NAME,
        "",
        WS_POPUP,
        x, y, w, h,
        NULL, NULL, GetModuleHandle(NULL), NULL
    );
    if (!hTickerTape) return;

    SetWindowLongPtr(hTickerTape, GWLP_USERDATA, static_cast<LONG_PTR>(h));
    ShowWindow(hTickerTape, SW_SHOWNOACTIVATE);
    TickerTape_Render(hTickerTape);
    TickerTape_EnsureAboveTaskbar(hTickerTape, true);
}

void TickerTape_SetVisible(bool show) {
    if (show) {
        if (!hTickerTape || !IsWindow(hTickerTape)) {
            TickerTape_Create();
        } else {
            ShowWindow(hTickerTape, SW_SHOWNOACTIVATE);
            TickerTape_Render(hTickerTape);
            TickerTape_EnsureAboveTaskbar(hTickerTape, true);
        }
    } else {
        if (hTickerTape && IsWindow(hTickerTape))
            DestroyWindow(hTickerTape);
    }
}
