#pragma once

// ─── Alerts editor popup ──────────────────────────────────────────────────
//
// A tiny single-instance dialog-style window (same pattern as
// COINS_EXCHANGE_CLASS_NAME) for setting/editing a per-symbol "Alert Up"
// / "Alert Down" price pair. Opened from the Market window's flag icon and
// from the Diamonds window's "Edit Alerts" context menu item.
//
// Values are stored in the registry under a dedicated "Alerts" subkey (see
// Settings_Alerts_* in registry.h), keyed by SYMBOL_CONID_UP / SYMBOL_CONID_DOWN.
// Live-price alert evaluation runs in the API market-data callback so alerts
// continue to fire even when the Diamonds window is closed.

#define ID_ALERTS_UP_EDIT    5301
#define ID_ALERTS_DOWN_EDIT  5302
#define ID_ALERTS_UP_COMMENT_EDIT    5303
#define ID_ALERTS_DOWN_COMMENT_EDIT  5304

#define ID_ALERT_EDIT_BTN   5401
#define ID_ALERT_KEEP_BTN   5402
#define ID_ALERT_DELETE_BTN 5403
#define ID_ALERT_SYMBOL     5404
#define ID_ALERT_COMMENT    5405

#define IDT_SCREEN_FLASH_TIMER 5450

static const BYTE FLASH_PEAK_ALPHA = 69;

static HWND  hScreenFlashOverlay = NULL;
static ULONGLONG s_flashStartTime   = 0;
static int   s_flashDurationMs     = 800;

struct AlertsEditState {
    std::string symbol;   // symbol currently loaded into the popup
    int conId = 0;        // conId currently loaded into the popup
};
static AlertsEditState alertsEditState;

static double AlertPrice_Parse(const std::string& s) {
    if (s.empty()) return 0.0;
    double v = 0.0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size() || !std::isfinite(v) || v < 0.0)
        return 0.0;
    return v;
}

static void Alerts_Reload(int resetConId = 0) {
    std::vector<TradingAPI::PriceAlert> alerts;
    for (const auto& entry : Settings_Alerts_LoadAll()) {
        TradingAPI::PriceAlert alert;
        alert.symbol = entry.symbol;
        alert.conId = entry.conId;
        alert.up = AlertPrice_Parse(entry.upStr);
        alert.down = AlertPrice_Parse(entry.downStr);
        alert.upComment = entry.upComment;
        alert.downComment = entry.downComment;
        alerts.push_back(std::move(alert));
    }
    api().setPriceAlerts(alerts, resetConId);
}

static void Alerts_NotifyChanged(int conId) {
    Alerts_Reload(conId);
    api().model().markDirty(Topic::Alerts);
}

static std::string AlertComment_Normalize(std::string comment) {
    for (char& c : comment) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    const size_t b = comment.find_first_not_of(" \t");
    const size_t e = comment.find_last_not_of(" \t");
    if (b == std::string::npos) return "";
    comment = comment.substr(b, e - b + 1);
    if (comment.size() > ALERT_COMMENT_MAX_BYTES) {
        comment.resize(ALERT_COMMENT_MAX_BYTES);
        while (!comment.empty() && (static_cast<unsigned char>(comment.back()) & 0xC0) == 0x80)
            comment.pop_back();
    }
    return comment;
}

static std::string AlertComment_Get(HWND edit) {
    if (!edit) return "";
    try {
        const int len = GetWindowTextLengthW(edit);
        if (len <= 0) return "";
        std::wstring wide(static_cast<size_t>(len), L'\0');
        if (GetWindowTextW(edit, wide.data(), len + 1) == 0) return "";
        return AlertComment_Normalize(WideToString(wide));
    } catch (...) {
        return "";
    }
}

static void AlertComment_Set(HWND edit, const std::string& utf8) {
    if (!edit) return;
    try {
        std::wstring wide = StringToWide(AlertComment_Normalize(utf8));
        SetWindowTextW(edit, wide.c_str());
    } catch (...) {
        SetWindowTextW(edit, L"");
    }
}

// (Re)loads the popup for `symbol` and `conId`: updates the title and both edit fields
// from whatever is currently saved in the registry (empty if none), and
// focuses/selects the Alert Up field. Safe to call on an already-open popup
// (single-instance window) to repoint it at a different symbol.
static void AlertEditor_Populate(HWND hWnd, const std::string& symbol, int conId, double price) {
    alertsEditState.symbol = symbol;
    alertsEditState.conId  = conId;

    double shares = 0.0;
    const auto positions = api().positions();
    auto pos = positions->find(conId);
    if (pos != positions->end() && !pos->second.isWatchOnly)
        shares = pos->second.shares;

    SetWindowTextA(hWnd, std::format("{} {:.4g} @ {:.2f}", symbol, shares, price).c_str());

    std::string upStr, downStr, upComment, downComment;
    Settings_Alerts_Load(symbol, conId, upStr, downStr, upComment, downComment);

    HWND hUp   = GetDlgItem(hWnd, ID_ALERTS_UP_EDIT);
    HWND hDown = GetDlgItem(hWnd, ID_ALERTS_DOWN_EDIT);
    HWND hUpComment = GetDlgItem(hWnd, ID_ALERTS_UP_COMMENT_EDIT);
    HWND hDownComment = GetDlgItem(hWnd, ID_ALERTS_DOWN_COMMENT_EDIT);
    if (hUp)   SetWindowTextA(hUp,   upStr.c_str());
    if (hDown) SetWindowTextA(hDown, downStr.c_str());
    AlertComment_Set(hUpComment, upComment);
    AlertComment_Set(hDownComment, downComment);
    CenterEditText(hUp);
    CenterEditText(hDown);
    CenterEditText(hUpComment);
    CenterEditText(hDownComment);

    if (hUp) {
        SetForegroundWindow(hWnd);
        SetActiveWindow(hWnd);
        SetFocus(hUp);
        int len = GetWindowTextLengthA(hUp);
        SendMessageA(hUp, EM_SETSEL, 0, len);
    }
}

// ENTER: save both fields (empty = remove that direction's key) and close.
static void AlertEditor_SaveAndClose(HWND hWnd) {
    HWND hUp   = GetDlgItem(hWnd, ID_ALERTS_UP_EDIT);
    HWND hDown = GetDlgItem(hWnd, ID_ALERTS_DOWN_EDIT);
    HWND hUpComment = GetDlgItem(hWnd, ID_ALERTS_UP_COMMENT_EDIT);
    HWND hDownComment = GetDlgItem(hWnd, ID_ALERTS_DOWN_COMMENT_EDIT);

    std::string upText = EditText(hUp);
    std::string downText = EditText(hDown);
    std::string upComment = AlertComment_Get(hUpComment);
    std::string downComment = AlertComment_Get(hDownComment);

    auto trim = [](std::string s) -> std::string {
        size_t b = s.find_first_not_of(" \t\r\n");
        size_t e = s.find_last_not_of(" \t\r\n");
        return (b == std::string::npos) ? std::string() : s.substr(b, e - b + 1);
    };
    std::string upStr   = trim(std::move(upText));
    std::string downStr = trim(std::move(downText));

    auto validAlertPrice = [](const std::string& s) -> bool {
        if (s.empty()) return true;
        double v = 0.0;
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
        return ec == std::errc{} && ptr == s.data() + s.size() && std::isfinite(v) && v >= 0.0;
    };
    if (!validAlertPrice(upStr) || !validAlertPrice(downStr)) {
        MessageBoxA(hWnd, "Alert prices must be valid non-negative numbers (or empty to remove).",
                    "Invalid Alert Price", MB_OK | MB_ICONWARNING);
        return;
    }

    if (!alertsEditState.symbol.empty() && alertsEditState.conId > 0) {
        Settings_Alerts_Save(alertsEditState.symbol, alertsEditState.conId,
                             upStr, downStr, upComment, downComment);
        Alerts_NotifyChanged(alertsEditState.conId);

    }

    DestroyWindow(hWnd);
}

// Subclass shared by both edit fields:
//   ESC    -> close without saving
//   ENTER  -> save + close
//   TAB    -> toggle focus between Alert Up / Alert Down
static LRESULT CALLBACK AlertEditor_KeySubclassProc(HWND hCtrl, UINT msg, WPARAM wParam, LPARAM lParam,
                                                      UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    if (msg == WM_CHAR) {
        if (!IsAllowedNumericEditCharacter(wParam))
            return 0;
    }
    if (msg == WM_KEYDOWN) {
        HWND hParent = GetParent(hCtrl);
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hParent);  // close without saving
            return 0;
        }
        if (wParam == VK_RETURN) {
            AlertEditor_SaveAndClose(hParent);
            return 0;
        }
        if (wParam == VK_TAB) {
            HWND hUp   = GetDlgItem(hParent, ID_ALERTS_UP_EDIT);
            HWND hDown = GetDlgItem(hParent, ID_ALERTS_DOWN_EDIT);
            HWND hNext = (hCtrl == hUp) ? hDown : hUp;
            if (hNext) {
                SetFocus(hNext);
                int len = GetWindowTextLengthA(hNext);
                SendMessageA(hNext, EM_SETSEL, 0, len);
            }
            return 0;
        }
        if (wParam == VK_UP || wParam == VK_DOWN) {
            double val  = EditNum(hCtrl);
            double step = 1.0;
            val += (wParam == VK_UP) ? step : -step;
            if (val < 0.0) val = 0.0;
            std::string s = std::format("{:.0f}", val);
            SetWindowTextA(hCtrl, s.c_str());
            int len = GetWindowTextLengthA(hCtrl);
            SendMessageA(hCtrl, EM_SETSEL, len, len);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hCtrl, AlertEditor_KeySubclassProc, uIdSubclass);
    return DefSubclassProc(hCtrl, msg, wParam, lParam);
}

static LRESULT CALLBACK AlertEditor_CommentSubclassProc(HWND hCtrl, UINT msg, WPARAM wParam, LPARAM lParam,
                                                        UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    if (msg == WM_CHAR) {
        if (wParam == '\r' || wParam == '\n' || wParam == '\t' || wParam == 0x1B)
            return 0;
    }
    if (msg == WM_KEYDOWN) {
        HWND hParent = GetParent(hCtrl);
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hParent);
            return 0;
        }
        if (wParam == VK_RETURN) {
            AlertEditor_SaveAndClose(hParent);
            return 0;
        }
        if (wParam == VK_TAB) {
            HWND hUp = GetDlgItem(hParent, ID_ALERTS_UP_EDIT);
            HWND hDown = GetDlgItem(hParent, ID_ALERTS_DOWN_EDIT);
            HWND hNext = (hCtrl == GetDlgItem(hParent, ID_ALERTS_UP_COMMENT_EDIT)) ? hDown : hUp;
            if (hNext) {
                SetFocus(hNext);
                int len = GetWindowTextLengthA(hNext);
                SendMessageA(hNext, EM_SETSEL, 0, len);
            }
            return 0;
        }
    }
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hCtrl, AlertEditor_CommentSubclassProc, uIdSubclass);
    return DefSubclassProc(hCtrl, msg, wParam, lParam);
}

LRESULT CALLBACK WndProcAlertsEditor(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;

            int editH = 37;
            int editW = 130;

            CreateWindowA("STATIC", "Alert Up:",
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                12, 20, 80, 20, hWnd, NULL, hInst, NULL);
            HWND hUp = CreateWindowA("EDIT", "",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
                96, 12, editW, editH, hWnd, (HMENU)ID_ALERTS_UP_EDIT, hInst, NULL);

            CreateWindowA("STATIC", "Alert Down:",
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                12, 20 + editH + 8, 80, 20, hWnd, NULL, hInst, NULL);
            HWND hDown = CreateWindowA("EDIT", "",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
                96, 12 + editH + 8, editW, editH, hWnd, (HMENU)ID_ALERTS_DOWN_EDIT, hInst, NULL);

            HWND hUpComment = CreateWindowW(L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_LEFT | ES_MULTILINE,
                234, 12, 260, editH, hWnd, (HMENU)ID_ALERTS_UP_COMMENT_EDIT, hInst, NULL);
            HWND hDownComment = CreateWindowW(L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_LEFT | ES_MULTILINE,
                234, 12 + editH + 8, 260, editH, hWnd, (HMENU)ID_ALERTS_DOWN_COMMENT_EDIT, hInst, NULL);

            SetWindowSubclass(hUp,   AlertEditor_KeySubclassProc, 1, 0);
            SetWindowSubclass(hDown, AlertEditor_KeySubclassProc, 2, 0);
            SetWindowSubclass(hUpComment, AlertEditor_CommentSubclassProc, 3, 0);
            SetWindowSubclass(hDownComment, AlertEditor_CommentSubclassProc, 4, 0);
            SendMessage(hUpComment, EM_LIMITTEXT, 120, 0);
            SendMessage(hDownComment, EM_LIMITTEXT, 120, 0);

            SendMessage(hUp,   WM_SETFONT, (WPARAM)hFont16ptbold.get(), TRUE);
            SendMessage(hDown, WM_SETFONT, (WPARAM)hFont16ptbold.get(), TRUE);
            SendMessage(hUpComment, WM_SETFONT, (WPARAM)hFont14pt.get(), TRUE);
            SendMessage(hDownComment, WM_SETFONT, (WPARAM)hFont14pt.get(), TRUE);
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hWnd);
                return 0;
            }
            break;
        }

        case WM_DESTROY:
            alertsEditState.symbol.clear();
            alertsEditState.conId = 0;
            break;
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);
}


// Opens (or refocuses) the Alerts editor popup for `symbol` and `conId`. Single-instance:
// if already open (e.g. for a different symbol), it's repointed at `symbol`
// instead of a second window being created.
void StartAlertEditor(const std::string& symbol, int conId, double price) {
    HWND hWnd = StartGenericWindow(ALERTS_EDITOR_CLASS_NAME, "Edit Alerts", L"TWSAPIClientTradingFloor.Alerts", 530, 135);
    if (hWnd) {
        RECT rect = { 0, 0, 506, 101 };
        if (AdjustWindowRectEx(&rect,
                               GetWindowLong(hWnd, GWL_STYLE),
                               FALSE,
                               GetWindowLong(hWnd, GWL_EXSTYLE))) {
            int w = rect.right - rect.left;
            int h = rect.bottom - rect.top;
            SetWindowPos(hWnd, NULL, 0, 0, w, h,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        AlertEditor_Populate(hWnd, symbol, conId, price);
    }
}

// SetTimer callback to adjust opacity and hide the pre-created fullscreen overlay window
static VOID CALLBACK FlashTimerProc(HWND hwnd, UINT /*uMsg*/, UINT_PTR idEvent, DWORD /*dwTime*/) {
    if (idEvent != IDT_SCREEN_FLASH_TIMER) return;

    ULONGLONG elapsed = GetTickCount64() - s_flashStartTime;

    if (s_flashDurationMs <= 0 || elapsed >= (ULONGLONG)s_flashDurationMs) {
        KillTimer(hwnd, idEvent);
        SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
        ShowWindow(hwnd, SW_HIDE);
        return;
    }

    // Smoothly fade out opacity from peak alpha to 0
    float progress = (float)elapsed / (float)s_flashDurationMs;
    int currentAlpha = (int)(FLASH_PEAK_ALPHA * (1.0f - progress));
    if (currentAlpha < 0)   currentAlpha = 0;
    if (currentAlpha > 255) currentAlpha = 255;

    SetLayeredWindowAttributes(hwnd, 0, (BYTE)currentAlpha, LWA_ALPHA);
}

// Window procedure for the pre-created fullscreen flash overlay
LRESULT CALLBACK WndProcScreenFlashOverlay(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            HBRUSH hBrush = (HBRUSH)GetWindowLongPtr(hwnd, GWLP_USERDATA);
            if (!hBrush) hBrush = hBrushGreen;
            FillRect(hdc, &ps.rcPaint, hBrush);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_LBUTTONDOWN:
        case WM_KEYDOWN:
            KillTimer(hwnd, IDT_SCREEN_FLASH_TIMER);
            SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
            ShowWindow(hwnd, SW_HIDE);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, IDT_SCREEN_FLASH_TIMER);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// Pre-creates the layered fullscreen overlay window on the main UI thread
void CreateScreenFlashOverlay(HINSTANCE hInst = NULL) {
    if (hScreenFlashOverlay && IsWindow(hScreenFlashOverlay)) return;
    if (!hInst) hInst = GetModuleHandle(NULL);

    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w == 0 || h == 0) {
        x = 0; y = 0;
        w = GetSystemMetrics(SM_CXSCREEN);
        h = GetSystemMetrics(SM_CYSCREEN);
    }

    hScreenFlashOverlay = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        SCREEN_FLASH_OVERLAY_CLASS_NAME, "",
        WS_POPUP,
        x, y, w, h,
        NULL, NULL, hInst, NULL
    );

    if (hScreenFlashOverlay) {
        SetLayeredWindowAttributes(hScreenFlashOverlay, 0, 0, LWA_ALPHA);
        ShowWindow(hScreenFlashOverlay, SW_HIDE);
    }
}

// Destroys the pre-created overlay window before unregistering the class
void DestroyScreenFlashOverlay() {
    if (hScreenFlashOverlay && IsWindow(hScreenFlashOverlay)) {
        KillTimer(hScreenFlashOverlay, IDT_SCREEN_FLASH_TIMER);
        DestroyWindow(hScreenFlashOverlay);
        hScreenFlashOverlay = NULL;
    }
}

// Triggers a full screen flash (isGreen = true for green, false for red)
void FlashScreen(bool isGreen, int durationMs = 800) {
    if (!fullScreenAlerts) return;

    if (!hScreenFlashOverlay || !IsWindow(hScreenFlashOverlay)) return;

    // Cover all virtual screens (supports multi-monitor setups)
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w == 0 || h == 0) {
        x = 0; y = 0;
        w = GetSystemMetrics(SM_CXSCREEN);
        h = GetSystemMetrics(SM_CYSCREEN);
    }

    SetWindowPos(hScreenFlashOverlay, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);

    SetWindowLongPtr(hScreenFlashOverlay, GWLP_USERDATA, (LONG_PTR)(isGreen ? hBrushGreen.get() : hBrushRed.get()));
    InvalidateRect(hScreenFlashOverlay, NULL, TRUE);

    s_flashStartTime  = GetTickCount64();
    s_flashDurationMs = (durationMs > 0) ? durationMs : 800;

    SetLayeredWindowAttributes(hScreenFlashOverlay, 0, FLASH_PEAK_ALPHA, LWA_ALPHA);
    ShowWindow(hScreenFlashOverlay, SW_SHOWNOACTIVATE);
    UpdateWindow(hScreenFlashOverlay);

    SetTimer(hScreenFlashOverlay, IDT_SCREEN_FLASH_TIMER, 20, FlashTimerProc);
}

LRESULT CALLBACK WndProcAlertNotification(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            CREATESTRUCT* cs = (CREATESTRUCT*)lParam;
            AlertPopupData* data = (AlertPopupData*)cs->lpCreateParams;
            if (!data) return -1;
            SetWindowLongPtr(hWnd, GWLP_USERDATA, (LONG_PTR)data);

            int popupH = data->comment.empty() ? 127 : 167;
            SetWindowPos(hWnd, NULL, 0, 0, 300, popupH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT clientRect{};
            GetClientRect(hWnd, &clientRect);
            const int buttonHeight = 22;
            const int buttonY = clientRect.bottom - buttonHeight - 8;

            // Message text
            Ctl(hWnd, "STATIC", data->symbol.c_str(),
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                10, 20, 120, 40, ID_ALERT_SYMBOL, hFont21ptbold.get());

            Ctl(hWnd, "STATIC", std::format("{:.0f} @ ", data->shares).c_str(),
                WS_CHILD | WS_VISIBLE | SS_RIGHT,
                130, 29, 40, 40, 0, hFont11pt.get());
            
            Ctl(hWnd, "STATIC", data->msg.c_str(),
                WS_CHILD | WS_VISIBLE | SS_LEFT,
                170, 20, 120, 40, 0, hFont21ptbold.get());
            
            // Buttons
            Ctl(hWnd, "BUTTON", "Keep",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW,
                0, buttonY, (300 / 3) - 8, buttonHeight, ID_ALERT_KEEP_BTN, hFont11pt.get());

            Ctl(hWnd, "BUTTON", "Edit",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW,
                (300 / 3), buttonY, (300 / 3) - 8, buttonHeight, ID_ALERT_EDIT_BTN, hFont11pt.get());
            
            Ctl(hWnd, "BUTTON", "Delete",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW,
                (300 / 3) * 2, buttonY, (300 / 3) - 8, buttonHeight, ID_ALERT_DELETE_BTN, hFont11pt.get());

            if (!data->comment.empty()) {
                HWND hComment = CreateWindowExW(0, L"STATIC", L"",
                    WS_CHILD | WS_VISIBLE | SS_CENTER | SS_NOPREFIX,
                    10, buttonY - 40, 270, 36, hWnd, (HMENU)ID_ALERT_COMMENT, cs->hInstance, NULL);
                try {
                    std::wstring wide = StringToWide(data->comment);
                    SetWindowTextW(hComment, wide.c_str());
                } catch (...) {
                    SetWindowTextW(hComment, L"");
                }
                SendMessage(hComment, WM_SETFONT, (WPARAM)hFont12pt.get(), TRUE);
            }

            ShowWindow(hWnd, SW_SHOWNOACTIVATE);
            break;
        }

        case WM_CTLCOLORSTATIC: {
            int id = GetDlgCtrlID((HWND)lParam);
            if (id == ID_ALERT_SYMBOL) {
                AlertPopupData* data = (AlertPopupData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
                if (data) {
                    HDC hdc = (HDC)wParam;
                    SetTextColor(hdc, data->isUp ? COINS_CLR_GREEN : COINS_CLR_RED);
                    SetBkMode(hdc, TRANSPARENT);
                    return (LRESULT)ThemeBrush();
                }
            }
            break;
        }

        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            if (wmId == ID_ALERT_KEEP_BTN || wmId == ID_ALERT_DELETE_BTN || wmId == ID_ALERT_EDIT_BTN) {
                if (wmId == ID_ALERT_DELETE_BTN) {
                    AlertPopupData* data = (AlertPopupData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
                    if (data) {
                        std::string upStr, downStr, upComment, downComment;
                        Settings_Alerts_Load(data->symbol, data->conId, upStr, downStr, upComment, downComment);
                        if (data->isUp) {
                            upStr.clear();
                            upComment.clear();
                        } else {
                            downStr.clear();
                            downComment.clear();
                        }
                        Settings_Alerts_Save(data->symbol, data->conId, upStr, downStr, upComment, downComment);
                        Alerts_NotifyChanged(data->conId);
                    }
                }
                if (wmId == ID_ALERT_EDIT_BTN) {
                    AlertPopupData* data = (AlertPopupData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
                    if (data) {
                        StartAlertEditor(data->symbol, data->conId, data->price);
                    }
                }
                DestroyWindow(hWnd);
            }
            break;
        }

        case WM_KEYDOWN: {
            if (wParam == 'K') {
                SendMessage(hWnd, WM_COMMAND, ID_ALERT_KEEP_BTN, 0);
                return 0;
            }
            if (wParam == 'E') {
                SendMessage(hWnd, WM_COMMAND, ID_ALERT_EDIT_BTN, 0);
                return 0;
            }
            if (wParam == 'D') {
                SendMessage(hWnd, WM_COMMAND, ID_ALERT_DELETE_BTN, 0);
                return 0;
            }
            break;
        }

        case WM_DESTROY: {
            AlertPopupData* data = (AlertPopupData*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
            if (data) {
                SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
                delete data;
            }
            break;
        }
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);
}
