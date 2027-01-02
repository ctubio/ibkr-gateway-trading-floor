#pragma once

static const int windowMarketWidth  = 410;
static const int windowMarketHeight = 505;

static const size_t MAX_MARKET_WINDOWS = 3;

static std::string Market_Fmt(double v, int dec = 2) {
    if (v == 0.0) return "--";
    return FormatFixed(v, dec);
}
static std::string Market_FmtQty(double v) {
    if (v == 0.0) return "--";
    if (v == (long long)v) return FormatFixed(v, 0);
    return FormatFixed(v, 2);
}

static std::string Market_FmtSz(const TsState* st, double v) {
    if (st && st->isForex) return v == 0.0 ? "--" : formatVolume((long long)v);
    return Market_FmtQty(v);
}

void StartMarketSearch() {
    CreateWindowExA(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, MARKET_SEARCH_CLASS_NAME, "Market: Search Symbol",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        (GetSystemMetrics(SM_CXSCREEN) - 268) / 2, (GetSystemMetrics(SM_CYSCREEN) - 255) / 2, 268, 255,
        NULL, NULL, GetModuleHandle(NULL), NULL);
}

void StartMarket(const std::string& symbol = "", int conId = 0) {
    if (symbol.empty() || conId == 0) {
        StartMarketSearch();
        return;
    }
    Settings_Market_AddRecent(symbol, conId);
    std::string key = std::string(MARKET_CLASS_NAME) + "_" + symbol;

    // Already open for this symbol -- StartGenericWindow below will just
    // find and focus it; none of the capacity/position logic applies.
    bool alreadyOpen = false;
    for (const auto& [h, st] : marketStates) {
        if (st && st->symbol == symbol) {
            alreadyOpen = true;
            break;
        }
    }

    if (alreadyOpen) {
        StartGenericWindow(MARKET_CLASS_NAME, (symbol + " -- @ --").c_str(), L"TWSAPIClientTradingFloor.Market", windowMarketWidth, windowMarketHeight, NULL, key, NULL);
        return;
    }

    // ── max window slot layout ────────────────────────────────────────
    std::string flaggedKey = Settings_Market_GetOpenedLastKey();
    if (!flaggedKey.empty()) {
        HWND hFlaggedWnd = NULL;
        for (const auto& [h, st] : marketStates) {
            if (st && (std::string(MARKET_CLASS_NAME) + "_" + st->symbol == flaggedKey)) {
                hFlaggedWnd = h;
                break;
            }
        }

        if (hFlaggedWnd && IsWindow(hFlaggedWnd)) {
            // Flagged window is still open -- only steal its slot once
            // we're already at capacity.
            if (marketStates.size() >= MAX_MARKET_WINDOWS) {
                WINDOWPLACEMENT wp = { sizeof(WINDOWPLACEMENT) };
                if (GetWindowPlacement(hFlaggedWnd, &wp)) {
                    SaveWinPositionRaw(key,
                        wp.rcNormalPosition.left, wp.rcNormalPosition.top,
                        windowMarketWidth, windowMarketHeight);
                }
                DestroyWindow(hFlaggedWnd); // synchronous -- runs WM_DESTROY, which re-flags itself
            }
        } else {
            // Flagged window is already closed -- its slot is free.
            int fx = 0, fy = 0, fw = 0, fh = 0;
            if (LoadWinPosition(flaggedKey.c_str(), fx, fy, fw, fh))
                SaveWinPositionRaw(key, fx, fy, windowMarketWidth, windowMarketHeight);
        }
    }

    TradingAPI::MarketInitData* data = new TradingAPI::MarketInitData{symbol, conId, key};
    HWND hWnd = StartGenericWindow(MARKET_CLASS_NAME, (symbol + " -- @ --").c_str(), L"TWSAPIClientTradingFloor.Market", windowMarketWidth, windowMarketHeight, NULL, key, data);
    if (!hWnd || (TradingAPI::MarketInitData*)GetWindowLongPtr(hWnd, GWLP_USERDATA) != data) {
        delete data;
    }
}

void StartForexMarket() { StartMarket(FX_SYMBOL, FX_CONID); }

static bool Market_ShowRecentMenu(HWND hOwner, RecentMarketEntry& outEntry) {
    if (!hOwner || lockHotkeys) return false;

    const auto recent = Settings_Market_GetRecent();
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return false;

    const size_t count = std::min<size_t>(recent.size(), MAX_RECENT_MARKETS);
    if (count == 0) {
        AppendMenuA(hMenu, MF_STRING | MF_GRAYED, 0, "(No recent instruments)");
    } else {
        for (size_t i = 0; i < count; ++i) {
            AppendMenuA(hMenu, MF_STRING, static_cast<UINT>(i + 1), recent[i].symbol.c_str());
        }
    }

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hOwner);
    int cmd = TrackPopupMenu(hMenu,
        TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
        pt.x, pt.y, 0, hOwner, NULL);
    DestroyMenu(hMenu);

    if (cmd >= 1 && static_cast<size_t>(cmd) <= count) {
        outEntry = recent[static_cast<size_t>(cmd - 1)];
        return true;
    }
    return false;
}

#define ID_MARKET_TIMESALES_LIST_F0001 6004
#define ID_MARKET_TIMESALES_LIST_F0100 6005
#define ID_MARKET_TIMESALES_LIST_F1000 6006
#define ID_MARKET_SEARCH_INPUT         6007
#define ID_MARKET_SEARCH_LIST          6008
#define ID_MARKET_L2_LIST              6009   // Level 2 depth SysListView32 (left panel)
#define ID_MARKET_EXEC_LIST            6011   // Executions SysListView32 (far left panel)

#define TIMER_MARKET_SPEAKER    6020  // WM_TIMER id for per-market TTS (21s)
// 6021 is in use by TIMER_SAVE_WINPOS
#define TIMER_MARKET_PAINT      6022  // WM_TIMER id for throttled header repaint (30-60 FPS)
#define TIMER_MARKET_VOLDECAY   6023
#define MARKET_PAINT_TIMER_MS   33      // ~30 FPS

// ── Layout constants ─────────────────────────────────────────────────────────
// Header layout (left → right):
//   [speaker icon]   (far left, vertically centred)
//   [filter checkbox](far left, below speaker)
//   [O: x  C: x  H: x  L: x]  (row 1 of stats, after left controls)
//   [Pos: x  Avg: x]           (row 2 of stats)
//   <---- flexible gap ---->
//   [178.00  +1.00  0.56%]     (large last + change, right-aligned just left of Ask/Bid)
//   [Ask  182.87  x 154]       (row 1, right block)
//   [Bid  177.00  x 196]       (row 2, right block)
static const int HEADER_H = 52;   // two-row header height
static const int EXEC_W   = 126;  // Initial height-independent width for hExecList before
                                   // layout (now stacked under Level 2, sharing its column)
static const int L2_W     = 135;  // Fixed width of the Level 2 / Executions column (far left)
static const int ORDER_BAR_H = 84;

static const int MARKET_ORDER_ROW_H = 44;   // per-row height, matches Orders.h's EDIT_PANEL_H

// ── Custom caption (same technique as diamonds.h) ────────────────────────────
// The client area covers the title bar; DWM glass is extended behind it and we
// paint the icon, the title and the right-aligned stats ourselves.
static void Market_PaintCaption(HWND hWnd, HDC hdcWin, TsState* state) {
    if (!state) return;
    RECT rc;
    GetClientRect(hWnd, &rc);
    const int w = rc.right, capH = Caption_H(hWnd);
    if (w <= 0 || capH <= 0) return;

    RECT btn = {};
    DwmGetWindowAttribute(hWnd, DWMWA_CAPTION_BUTTON_BOUNDS, &btn, sizeof(btn));
    const int maxX  = (btn.left > 0 ? btn.left + 125 : w - 100); // intentionally over the grayed out maximize button
    const int iconW = GetSystemMetrics(SM_CXSMICON);
    int x = 8 + iconW + 8;

    if (!state->caption.Ensure(hdcWin, w, capH)) return;
    HDC mem = state->caption.dc;
    void* bits = state->caption.bits;
    std::memset(bits, 0, static_cast<size_t>(w) * capH * 4);

    HGDIOBJ oldFont = SelectObject(mem, hFont11ptbold.get());

    Caption_DrawIcon(hWnd, mem, bits, w, capH);

    if (!state->caption.theme)
        state->caption.theme = OpenThemeData(hWnd, L"CompositedWindow::Window");
    HTHEME theme = state->caption.theme;
    if (theme) {
        const COLORREF themeText = ThemeText();
        const TradingAPI::L1Book& L1 = state->l1Info;

        auto textWidth = [&](const std::wstring& ws) {
            SIZE sz = {};
            GetTextExtentPoint32W(mem, ws.c_str(), (int)ws.size(), &sz);
            return (int)sz.cx;
        };
        auto drawText = [&](const std::wstring& ws, COLORREF clr, int left, int right, UINT extra) {
            RECT r = { left, 2, right, capH };
            DTTOPTS opts = { sizeof(opts) };
            opts.dwFlags = DTT_COMPOSITED | DTT_TEXTCOLOR;
            opts.crText  = clr;
            DrawThemeTextEx(theme, mem, 0, 0, ws.c_str(), -1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | extra, &r, &opts);
        };

        // ── Left: "SYMBOL SHARES @ AVGPRICE" ─────────────────────────────────
        COLORREF symColor = themeText;
        if (L1.last > 0.0 && L1.vwap > 0.0) {
            if (L1.last >= L1.vwap) symColor = COINS_CLR_GREEN;
            else if (L1.last < L1.vwap) symColor = COINS_CLR_RED;
        }

        const std::string& fullTitle = state->titlebar.empty() ? state->symbol : state->titlebar;
        const bool hasSymPrefix = !state->symbol.empty() && fullTitle.rfind(state->symbol, 0) == 0;
        if (hasSymPrefix) {
            std::wstring symW = StringToWide(state->symbol);
            int symWpx = textWidth(symW);
            int symEnd = std::min(x + symWpx, maxX);
            if (symEnd > x) drawText(symW, symColor, x, symEnd, DT_END_ELLIPSIS);

            if (fullTitle.size() > state->symbol.size() && symEnd < maxX) {
                std::wstring restW = StringToWide(fullTitle.substr(state->symbol.size()));
                int restWpx = textWidth(restW);
                int restEnd = std::min(symEnd + restWpx, maxX);
                if (restEnd > symEnd) drawText(restW, themeText, symEnd, restEnd, DT_END_ELLIPSIS);
            }
        } else {
            std::wstring title = StringToWide(fullTitle);
            int titleW   = textWidth(title);
            int titleEnd = std::min(x + titleW, maxX);
            if (titleEnd > x) drawText(title, symColor, x, titleEnd, DT_END_ELLIPSIS);
        }

        // ── Right: chg | vwap diff | 5m volume (volume is the rightmost) ─────
        double chg = L1.change();
        double chgPct = L1.changePct();

        ULONGLONG now = GetTickCount64();
        const double vol5min = state->volRate.total(now);
        const double volRatio = state->volRate.ratio(now);
        COLORREF volColor = (volRatio >= 3.0) ? COINS_CLR_PINK
                          : (volRatio >= 1.5) ? COINS_CLR_PURPLE : COINS_CLR_BLUE;

        struct Seg { std::wstring text; COLORREF color; int w; int x; };
        Seg segs[2] = {
            { StringToWide(FormatFixed(chg, state->priceDec) + "  " + FormatFixed(chgPct, 2) + "%"),
              (chg >= 0.0) ? COINS_CLR_GREEN : COINS_CLR_RED, 0, maxX - 80 },
            { StringToWide(state->isForex ? "" : formatVolume((long long)vol5min)), volColor, 0, maxX },
        };

        for (int i = 0; i < 2; ++i) {
            segs[i].w = textWidth(segs[i].text);
            segs[i].x -= segs[i].w;
            drawText(segs[i].text, segs[i].color, segs[i].x, segs[i].x + segs[i].w + 2, 0);
        }
    }
    BitBlt(hdcWin, 0, 0, w, capH, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldFont);
}

// Recomputes hTotalLabel (price × qty notional) for one editable-order row.
static void Market_UpdateOrderRowTotalLabel(MarketOrderRow& row) {
    if (!row.hTotalLabel || !row.hPriceEdit || !row.hQtyEdit) return;
    double price = 0.0;
    if (row.trailStopPrice > 0) {
        price = row.trailStopPrice;
    } else {
        price = EditNum(row.hPriceEdit);
    }
    double qty = std::abs(EditNum(row.hQtyEdit));
    if (SetWindowTextAIfChanged(row.hTotalLabel, FormatWithCommas(price * qty)))
        InvalidateRect(row.hQtyEdit, NULL, TRUE);
}

static void Market_DestroyOrderRow(MarketOrderRow& row) {
    if (row.hPriceEdit)    DestroyWindow(row.hPriceEdit);
    if (row.hQtyEdit)      DestroyWindow(row.hQtyEdit);
    if (row.hTotalLabel)   DestroyWindow(row.hTotalLabel);
    if (row.hQtyTifLabel)  DestroyWindow(row.hQtyTifLabel);
    row = MarketOrderRow{};
}

// Builds the full TAB cycle for a Market window: each editable order row's
// Price then Qty (Qty skipped while partially filled, matching orders.h),
// followed by the order-entry bar's 4 fields (Price/Stop/Profit/Qty, Stop and
// Profit skipped overnight) when the bar is currently visible. Shared by both
// MarketOrderRow_EditSubclassProc and OrderBar_EditSubclassProc so TAB always
// wraps through the same combined sequence regardless of which field it's
// pressed from.
static std::vector<HWND> Market_BuildTabOrder(TsState* state) {
    std::vector<HWND> order;
    for (auto& row : state->orderRows) {
        if (row.hPriceEdit) order.push_back(row.hPriceEdit);
        if (!row.partialFill && row.hQtyEdit) order.push_back(row.hQtyEdit);
    }
    if (state->orderBarVisible) {
        if (state->hOrderPrice) order.push_back(state->hOrderPrice);
        if (!state->compactBar()) {
            if (state->hOrderStopPrice)   order.push_back(state->hOrderStopPrice);
            if (state->hOrderProfitPrice) order.push_back(state->hOrderProfitPrice);
        }
        if (state->hOrderQty) order.push_back(state->hOrderQty);
    }
    return order;
}

static void UpdateMarketRegistry() {
    std::vector<std::string> sessions;
    for (const auto& pair : marketStates) {
        if (pair.second && pair.second->conId != 0 && !pair.second->symbol.empty()) {
            sessions.push_back(std::to_string(pair.second->conId) + "." + pair.second->symbol);
        }
    }
    Settings_SaveMarket(sessions);
}

// ── Column definitions ────────────────────────────────────────────────────────
struct TsCol { const char* header; int width; int fmt; };
static const TsCol tsCols[] = {
    { "Price",    58, LVCFMT_RIGHT },
    { "Size",     46, LVCFMT_RIGHT },
    { "Time",     68, LVCFMT_LEFT  },
};
static const int TS_COL_COUNT = (int)(sizeof(tsCols) / sizeof(tsCols[0]));

// L2 column definitions: Size | Price, asks top / bids bottom.
struct L2Col { const char* header; int width; int fmt; };
static const L2Col l2Cols[] = {
    { "Size",  54, LVCFMT_RIGHT  },
    { "Price", 72, LVCFMT_CENTER },
};
static const int L2_COL_COUNT = (int)(sizeof(l2Cols) / sizeof(l2Cols[0]));

// ── Executions column definitions ─────────────────────────────────────────────
struct ExecCol { const char* header; int width; int fmt; };
static const ExecCol execCols[] = {
    { "Side",    0, LVCFMT_CENTER },
    { "Quote", 118, LVCFMT_RIGHT },
};
static const int EXEC_COL_COUNT = (int)(sizeof(execCols) / sizeof(execCols[0]));

static HWND Market_CreateL2List(HWND hParent, HINSTANCE hInst) {
    HWND hList = CreateWindowExA(
        0, "SysListView32", "",
        WS_CHILD | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | LVS_NOCOLUMNHEADER | LVS_NOSCROLL,
        0, 0, L2_W, 100, hParent, (HMENU)(intptr_t)ID_MARKET_L2_LIST, hInst, NULL);
    ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNA lvc = {};
    lvc.mask = LVCF_WIDTH | LVCF_TEXT | LVCF_FMT;
    for (int i = 0; i < L2_COL_COUNT; ++i) {
        lvc.cx = l2Cols[i].width; lvc.pszText = (LPSTR)l2Cols[i].header; lvc.fmt = l2Cols[i].fmt;
        ListView_InsertColumn(hList, i, &lvc);
        if (i == 0) {
            LVCOLUMN lvcUpdate = { 0 };
            lvcUpdate.mask = LVCF_FMT;
            lvcUpdate.fmt  = l2Cols[i].fmt;
            ListView_SetColumn(hList, i, &lvcUpdate);
        }
    }
    // Keep one stable display row for each supported book position.
    for (int i = 0; i < 12; ++i) {
        LVITEMA lvi = {};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = i;
        lvi.lParam = (i < 6) ? 1 : 2;
        lvi.pszText = (LPSTR)"";
        ListView_InsertItem(hList, &lvi);
        ListView_SetItemText(hList, i, 1, (LPSTR)"");
    }
    return hList;
}

static HWND Market_CreateExecList(HWND hParent, HINSTANCE hInst) {
    HWND hList = CreateWindowExA(
        0, "SysListView32", "",
        WS_CHILD | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | LVS_NOCOLUMNHEADER,
        0, 0, EXEC_W, 100, hParent, (HMENU)(intptr_t)ID_MARKET_EXEC_LIST, hInst, NULL);
    ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNA lvc = {};
    lvc.mask = LVCF_WIDTH | LVCF_TEXT | LVCF_FMT;
    for (int i = 0; i < EXEC_COL_COUNT; ++i) {
        lvc.cx = execCols[i].width; lvc.pszText = (LPSTR)execCols[i].header; lvc.fmt = execCols[i].fmt;
        ListView_InsertColumn(hList, i, &lvc);
        if (i == 0) {
            LVCOLUMN lvcUpdate = { 0 };
            lvcUpdate.mask = LVCF_FMT;
            lvcUpdate.fmt  = execCols[i].fmt;
            ListView_SetColumn(hList, i, &lvcUpdate);
        }
    }
    return hList;
}

static HWND TimeSales_CreateListView(HWND hParent, int id, HINSTANCE hInst) {
    RECT rc; GetClientRect(hParent, &rc);
    const int bodyW = rc.right;
    const int splitThick = 4;
    const int tsW = bodyW - L2_W - splitThick;
    int leftW  = (int)((tsW - splitThick) / 2);

    const int bodyH = rc.bottom - HEADER_H - ORDER_BAR_H;

    HWND hList = CreateWindowExA(
        0, "SysListView32", "",
        WS_CHILD | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | LVS_NOCOLUMNHEADER | LVS_NOSCROLL,
        0, 0, leftW, bodyH, hParent, (HMENU)(intptr_t)id, hInst, NULL);
    ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNA lvc = {};
    lvc.mask = LVCF_WIDTH | LVCF_TEXT | LVCF_FMT;
    const int colCount = TS_COL_COUNT - (id == ID_MARKET_TIMESALES_LIST_F0001 ? 1 : 0);
    for (int i = 0; i < colCount; ++i) {
        lvc.cx = tsCols[i].width; lvc.pszText = (LPSTR)tsCols[i].header; lvc.fmt = tsCols[i].fmt;
        ListView_InsertColumn(hList, i, &lvc);
    }
    return hList;
}

static inline int TimeToSeconds(const std::string& timeStr) {
    if (timeStr.size() >= 8 && timeStr[2] == ':' && timeStr[5] == ':') {
        int h = (timeStr[0] - '0') * 10 + (timeStr[1] - '0');
        int m = (timeStr[3] - '0') * 10 + (timeStr[4] - '0');
        int s = (timeStr[6] - '0') * 10 + (timeStr[7] - '0');
        return h * 3600 + m * 60 + s;
    }
    return 0;
}


static void TimeSales_InsertTick(HWND hList, const std::string& time, COLORREF color, const std::string& priceStr, const std::string& sizeStr, int timeSec) {
    LVITEMA lvi = {};
    lvi.mask = LVIF_TEXT | LVIF_PARAM;
    lvi.iItem = 0;
    lvi.pszText = (LPSTR)priceStr.c_str();
    lvi.lParam = (static_cast<LPARAM>(static_cast<uint32_t>(timeSec)) << 32) | static_cast<uint32_t>(color);
    ListView_InsertItem(hList, &lvi);
    ListView_SetItemText(hList, 0, 1, (LPSTR)sizeStr.c_str());
    if (!time.empty()) ListView_SetItemText(hList, 0, 2, (LPSTR)time.c_str());
}

static void Market_TrimTimeSalesLists(TsState* state) {
    if (!state) return;

    int limitLong  = state->orderBarVisible ? (state->compactBar() ? 20 : 18) : 23;
    int limitShort = state->orderBarVisible ? (state->compactBar() ?  9 :  8) : 11;
    auto trim = [&](HWND hList, int maxRows) {
        if (!hList) return;
        int count = ListView_GetItemCount(hList);
        if (count <= maxRows) return;
        for (int row = count - 1; row >= maxRows; --row)
            ListView_DeleteItem(hList, row);
    };

    trim(state->hTsList,      limitLong);
    trim(state->hTsListF100,  limitShort);
    trim(state->hTsListF1000, limitShort);
}

static void Market_RedrawHintsFor(TsState* state, HWND hEdit) {
    if (!state) return;
    auto redraw = [](HWND h) {
        if (!h || !IsWindowVisible(h)) return;
        InvalidateRect(h, NULL, TRUE);
        UpdateWindow(h);
    };
    if (hEdit == state->hOrderPrice) {
        redraw(state->hProfitLossPercentLabel);
        redraw(state->hProfitLossValueLabel);
    } else if (hEdit == state->hOrderQty) {
        redraw(state->hOptQtyLabel);
        redraw(state->hTotalLabel);
        redraw(state->hTotalQtyLabel);
    } else if (hEdit == state->hOrderStopPrice) {
        redraw(state->hOptStopLabel);
        redraw(state->hOptStopTarget);
    } else if (hEdit == state->hOrderProfitPrice) {
        redraw(state->hRRLabel);
        redraw(state->hOptProfitTarget);
    }
}

// ── Right block geometry (shared by paint and layout) ────────────────────────
// Ask/Bid block is fixed-width, anchored to the right edge.
// price(74) + " x "(16) + size(44) = 162 px + 6 margin = 168 from right
static const int RB_PRICE_W = 74;
static const int RB_SEP_W   = 16;
static const int RB_SIZE_W  = 44;
static const int RB_TOTAL   = RB_PRICE_W + RB_SEP_W + RB_SIZE_W;
static const int RB_MARGIN  = 4;

// Left controls block (speaker + checkbox): fixed width anchored to left edge.
static const int LC_MARGIN  = 4;    // left margin and gap between icon and stats

static void Market_TsColumnWidths(int tsW, int splitThick, int& leftW, int& rightW) {
    leftW = (tsW - splitThick) / 2;
    rightW = leftW;
    const int diff = (tsCols[2].width / 2) - 12;
    leftW -= diff; rightW += diff;
}

// ── Layout ────────────────────────────────────────────────────────────────────
// Positions every editable-order row directly above hTsList, within the same
// column (panelX/panelW match hTsList's x/width). Called from Market_Layout()
// whenever the row count or window size may have changed, including from
// OrderBar_Show()/Market_Layout_HideBar(), since those change ORDER_BAR_H and
// therefore bodyY/bodyH too.
static void Market_LayoutOrderRows(TsState* state, int panelX, int panelTop, int panelW) {
    const int editH      = 37;
    const int gap        = 4;
    const int hintH      = 16;
    const int hintMargin = 4;

    int totalEditsW = panelW - gap;
    if (totalEditsW < 20) totalEditsW = 20;
    int qtyW   = totalEditsW / 2;
    int priceW = totalEditsW - qtyW;
    int qtyX   = panelX;
    int priceX = qtyX + qtyW + gap;

    int hintW    = std::max(65, qtyW / 2 - 6);

    for (size_t i = 0; i < state->orderRows.size(); ++i) {
        auto& row  = state->orderRows[i];
        int rowTop = panelTop + (int)i * MARKET_ORDER_ROW_H;
        int editY  = rowTop + (MARKET_ORDER_ROW_H - editH) / 2;

        bool showQty = !row.partialFill;
        if (row.hQtyEdit) {
            SetWindowPos(row.hQtyEdit, NULL, qtyX, editY, qtyW - 4, editH, SWP_NOZORDER | SWP_NOACTIVATE);
            ShowWindow(row.hQtyEdit, showQty ? SW_SHOW : SW_HIDE);
        }
        if (row.hQtyTifLabel)
            SetWindowPos(row.hQtyTifLabel, NULL, qtyX + hintMargin, editY + 2, hintW, hintH, SWP_NOZORDER | SWP_NOACTIVATE);
        if (row.hTotalLabel)
            SetWindowPos(row.hTotalLabel, NULL, qtyX + hintMargin, editY + editH - hintH - 2, hintW, hintH, SWP_NOZORDER | SWP_NOACTIVATE);

        if (row.hPriceEdit)
            SetWindowPos(row.hPriceEdit, NULL, priceX - 4, editY, priceW + 4, editH, SWP_NOZORDER | SWP_NOACTIVATE);

        CenterEditText(row.hPriceEdit);
        if (showQty) CenterEditText(row.hQtyEdit);

        Market_UpdateOrderRowTotalLabel(row);
    }
}

static void Market_Layout(HWND hWnd, TsState* state, bool layoutOrderControls = true) {
    if (!state || !state->hTsList) return;
    RECT rc; GetClientRect(hWnd, &rc);

    const int hdrH  = Caption_H(hWnd) + HEADER_H;
    const int barH  = (state->orderBarVisible) ? ORDER_BAR_H / (state->compactBar() ? 2 : 1) : 0;
    const int bodyY = hdrH + barH;
    const int bodyH = std::max(0, static_cast<int>(rc.bottom) - hdrH - barH);
    const int bodyW = rc.right;

    const int splitThick = 4;

    // ── Left panel: Level 2 (top) / Executions (bottom), split by splitYExec ──
    int leftTopH = std::max(0, (int)(bodyH * state->splitYExec) - splitThick / 2);
    int leftBotH = std::max(0, bodyH - leftTopH - splitThick);

    // ── T&S area ──────────────────────────────────────────────────────────────
    const int tsX = L2_W + splitThick;
    const int tsW = bodyW - L2_W - splitThick;

    int leftW = 0, rightW = 0;
    Market_TsColumnWidths(tsW, splitThick, leftW, rightW);

    int ordersPanelH = (int)state->orderRows.size() * MARKET_ORDER_ROW_H;
    int tsTopY  = bodyY + ordersPanelH;

    int topH    = std::max(0, (int)(bodyH * state->splitY) - (splitThick / 2) - (ordersPanelH / 2));
    int botH    = std::max(0, bodyH - topH - splitThick - ordersPanelH);
    int tsListH = std::max(0, bodyH - ordersPanelH);

    ShowWindow(state->hTsList,      SW_SHOW);
    ShowWindow(state->hTsListF100,  SW_SHOW);
    ShowWindow(state->hTsListF1000, SW_SHOW);

    const UINT deferFlags = SWP_NOZORDER | SWP_NOACTIVATE;
    if (state->hL2List && state->hExecList && state->hTsList && state->hTsListF100 && state->hTsListF1000) {
        HDWP deferPos = BeginDeferWindowPos(5);
        if (deferPos) deferPos = DeferWindowPos(deferPos, state->hL2List, NULL, 0, bodyY, L2_W, leftTopH, deferFlags);
        if (deferPos) deferPos = DeferWindowPos(deferPos, state->hExecList, NULL, 0, bodyY + leftTopH + splitThick, L2_W, leftBotH, deferFlags);
        if (deferPos) deferPos = DeferWindowPos(deferPos, state->hTsList, NULL, tsX, tsTopY, leftW, tsListH, deferFlags);
        if (deferPos) deferPos = DeferWindowPos(deferPos, state->hTsListF100, NULL, tsX + leftW + splitThick, tsTopY, rightW, topH, deferFlags);
        if (deferPos) deferPos = DeferWindowPos(deferPos, state->hTsListF1000, NULL, tsX + leftW + splitThick, tsTopY + topH + splitThick, rightW, botH, deferFlags);
        if (!deferPos || !EndDeferWindowPos(deferPos)) {
            MoveWindow(state->hL2List,      0, bodyY,                     L2_W, leftTopH, TRUE);
            MoveWindow(state->hExecList,    0, bodyY + leftTopH + splitThick, L2_W, leftBotH, TRUE);
            MoveWindow(state->hTsList,      tsX, tsTopY,                  leftW, tsListH, TRUE);
            MoveWindow(state->hTsListF100,  tsX + leftW + splitThick, tsTopY, rightW, topH, TRUE);
            MoveWindow(state->hTsListF1000, tsX + leftW + splitThick, tsTopY + topH + splitThick, rightW, botH, TRUE);
        }
    }

    // LVS_NOSCROLL doesn't reliably clear an already-shown scrollbar after a
    // resize (e.g. restoring from the minimized state, where these lists were
    // squeezed to near-zero height while still holding a full set of rows).
    // Force it hidden explicitly.
    const int scrollSizes[4][2] = {
        { L2_W, leftTopH }, { leftW, tsListH }, { rightW, topH }, { rightW, botH }
    };
    bool scrollSizesChanged = false;
    for (int i = 0; i < 4; ++i) {
        if (state->scrollListSizes[i][0] != scrollSizes[i][0] ||
            state->scrollListSizes[i][1] != scrollSizes[i][1]) {
            scrollSizesChanged = true;
            break;
        }
    }
    if (scrollSizesChanged) {
        ShowScrollBar(state->hL2List,      SB_VERT, FALSE);
        ShowScrollBar(state->hTsList,      SB_VERT, FALSE);
        ShowScrollBar(state->hTsListF100,  SB_VERT, FALSE);
        ShowScrollBar(state->hTsListF1000, SB_VERT, FALSE);
        for (int i = 0; i < 4; ++i) {
            state->scrollListSizes[i][0] = scrollSizes[i][0];
            state->scrollListSizes[i][1] = scrollSizes[i][1];
        }
    }

    if (layoutOrderControls) {
        Market_LayoutOrderRows(state, tsX, bodyY, leftW + rightW);
    } else {
        return;
    }

    // ── Order entry bar ───────────────────────────────────────────────────────
    if (state->hOrderLabel && state->hOrderPrice && state->hOrderStopPrice && state->hOrderProfitPrice && state->hOrderQty) {
        const int m       = 8;
        int BAR_H         = (state->compactBar() ? ORDER_BAR_H / 2 : ORDER_BAR_H);
        const int barRows = state->compactBar() ? 1 : 2;
        const int editH   = (BAR_H - 6) / barRows;
        const int editGap = state->compactBar() ? 0 : 4;
        const int editY   = hdrH + (BAR_H - (editH * barRows + editGap)) / 2;
        const int lblY    = hdrH + (BAR_H - 18) / 2;
        const int lblW = 25;
        const int priceW = 180;
        const int startX = rc.right - (priceW * 2) - m;
        // riskW removed, no longer used now that hTotalLabel is a hint overlay

        // ── Hint overlay label geometry: 11pt, corner-anchored on their input ──
        const int hint2H = 32; // two-line hints (pct% \n value)
        const int hint1H = 16; // single-line hint (risk/reward ratio, notional value, etc.)
        const int hintW = std::max(40, priceW / 2 - 6);
        const int hintMargin = 4;

        const int qtyX   = startX;
        const int priceX = startX + priceW + m;

        SetWindowPos(state->hOrderLabel,       NULL, m - 3,  lblY,  lblW,   18,    SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(state->hOrderQty,         NULL, qtyX,   editY, priceW, editH, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(state->hOrderPrice,       NULL, priceX, editY, priceW, editH, SWP_NOZORDER | SWP_NOACTIVATE);

        // Qty input: notional value (price × qty), bottom-right hint, always
        // visible since the Qty input itself is always shown (overnight or not).
        SetWindowPos(state->hTotalLabel,    NULL, qtyX + priceW - hintW - hintMargin, editY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(state->hTotalQtyLabel, NULL, qtyX + priceW - hintW - hintMargin, editY + editH - hint2H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);

        if (!state->compactBar()) {
            const int stopY = editY + editH + 4;
            SetWindowPos(state->hOrderStopPrice,   NULL, startX,              stopY, priceW, editH, SWP_NOZORDER | SWP_NOACTIVATE);
            SetWindowPos(state->hOrderProfitPrice, NULL, startX + priceW + m, stopY, priceW, editH, SWP_NOZORDER | SWP_NOACTIVATE);

            // Price input: loss (bottom-left) / profit (bottom-right)
            SetWindowPos(state->hProfitLossPercentLabel, NULL, priceX + hintMargin, editY + editH - hint2H - 2, hintW, hint2H, SWP_NOZORDER | SWP_NOACTIVATE);
            SetWindowPos(state->hProfitLossValueLabel, NULL, priceX + priceW - hintW - hintMargin, editY + editH - hint2H - 2, hintW, hint2H, SWP_NOZORDER | SWP_NOACTIVATE);

            // Qty input: sizing at target risk (bottom-left)
            SetWindowPos(state->hOptQtyLabel, NULL, qtyX + hintMargin, editY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);

            // Stop input: stop distance at target risk (bottom-right)
            SetWindowPos(state->hOptStopLabel, NULL, startX + priceW - hintW - hintMargin, stopY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);
            
            // Stop input: stop distance at target risk (bottom-left)
            SetWindowPos(state->hOptStopTarget, NULL, startX + hintMargin, stopY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);

            // Profit input: risk/reward ratio (bottom-left)
            SetWindowPos(state->hRRLabel, NULL, startX + priceW + m + hintMargin, stopY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);

            // Profit input: risk/reward ratio (bottom-right)
            SetWindowPos(state->hOptProfitTarget, NULL, startX + priceW + m + priceW - hintW - hintMargin, stopY + editH - hint1H - 2, hintW, hint1H, SWP_NOZORDER | SWP_NOACTIVATE);
        }

        CenterEditText(state->hOrderPrice);
        CenterEditText(state->hOrderQty);
        if (!state->compactBar()) {
            CenterEditText(state->hOrderStopPrice);
            CenterEditText(state->hOrderProfitPrice);
        }
    }
}

// Recomputes and redraws the risk readout beside hOrderLabel from the current
// price / qty / stop-distance edit fields plus account NetLiquidation.
// hOrderStopPrice holds a price distance from entry (not an absolute stop price),
// matching how it is already fed into api().submitOrder() as stopPrice.
static std::optional<int> Market_CalcOptQty(const TsState* state, double price, double stopDist) {
    if (!state || state->l1Info.last <= 0.0) return std::nullopt;
    if (price <= 0.0) {
        stopDist = state->orderSide == "BUY" ? state->l1Info.last - stopDist : stopDist - state->l1Info.last;
    }
    if (stopDist <= 0.0 || !std::isfinite(stopDist) || NetLiquidation <= 0.0 || riskGateway <= 0.0)
        return std::nullopt;
    double rawOptQty = (NetLiquidation * riskGateway / 100.0) / stopDist;
    if (!std::isfinite(rawOptQty)) return std::nullopt;
    double clamped = std::clamp(rawOptQty, 0.0, 1e9);
    return static_cast<int>(clamped);
}

static void Market_UpdateOrderRiskLabel(TsState* state) {
    if (!state || !state->hTotalLabel || !state->hTotalQtyLabel || state->l1Info.last <= 0.0) return;

    double price      = EditNum(state->hOrderPrice);
    double qty        = std::abs(EditNum(state->hOrderQty));
    double stopDist   = EditNum(state->hOrderStopPrice);
    double profitDist = EditNum(state->hOrderProfitPrice);
    double stopDistOriginal = stopDist;
    std::string profitTargetValueStr = "";
    std::string stopTargetValueStr = "";
    if (price <= 0.0) {
        stopDist = state->orderSide == "BUY" ? state->l1Info.last - stopDist : stopDist - state->l1Info.last;
        profitDist = state->orderSide == "BUY" ? profitDist - state->l1Info.last : state->l1Info.last - profitDist;
    } else {
        stopTargetValueStr = std::format("{:.{}f}", state->orderSide == "BUY" ? price - stopDist : price + stopDist, state->priceDec);
        profitTargetValueStr = std::format("{:.{}f}", state->orderSide == "BUY" ? price + profitDist : price - profitDist, state->priceDec);
    }

    // ── hTotalLabel: Notional value only ─────────────────────────────────────
    std::string notionalText = (price > 0.0 && qty > 0.0) ? FormatWithCommas(price * qty) : "--";
    if (SetWindowTextAIfChanged(state->hTotalLabel, notionalText))
        InvalidateRect(state->hOrderQty, NULL, TRUE);

    std::string labelStr = std::format("{:.0f}", state->position + (state->orderSide == "BUY" ? qty : qty * -1));
    SetWindowTextAIfChanged(state->hTotalQtyLabel, labelStr);

    if (state->compactBar()) return; // stop/profit-dependent hints don't apply overnight

    // Loss @ stop distance, bottom-left of Price input
    std::string lossPctStr = "--", lossValueStr = "!!";
    if (stopDist > 0.0 && qty > 0.0) {
        double lossDollars = stopDist * qty;
        lossPctStr = (NetLiquidation > 0.0) ? std::format("{:.2f}%", lossDollars / NetLiquidation * 100.0) : "--";
        lossValueStr = std::format("{:.2f}", lossDollars);
    } else if (stopDist > 0.0) {
        lossValueStr = "--";
    }

    // Profit @ profit distance, bottom-right of Price input
    std::string profitPctStr = "--", profitValueStr = "--";
    if (profitDist > 0.0 && qty > 0.0) {
        double profitDollars = profitDist * qty;
        profitPctStr = (NetLiquidation > 0.0) ? std::format("{:.2f}%", profitDollars / NetLiquidation * 100.0) : "--";
        profitValueStr = std::format("{:.2f}", profitDollars);
    }

    std::string profitLossValueStr      = profitValueStr + "\r\n" + lossValueStr;
    std::string profitLossPercentageStr = profitPctStr + "\r\n" + lossPctStr;

    // Risk/reward ratio, bottom-left of Profit input
    std::string rrText = "x";
    COLORREF rrColor = COINS_CLR_ORANGE;
    if (stopDist > 0.0 && profitDist > 0.0 && qty > 0.0) {
        double rrRatio = profitDist / stopDist;
        rrText += std::format("{:.2f}", rrRatio);
        rrColor = rrRatio < 1.0 ? COINS_CLR_RED : (rrRatio >= 2.0 ? COINS_CLR_GREEN : COINS_CLR_ORANGE);
    }
    else rrText += "--";
    bool rrColorChanged = state->rrColor != rrColor;
    state->rrColor = rrColor;

    // Position size at target risk, bottom-left of Qty input
    std::string optQtyText = "--";
    COLORREF optQtyColor = COINS_CLR_GRAY;
    if (auto optQty = Market_CalcOptQty(state, price, stopDistOriginal)) {
        optQtyText = std::format("{}", *optQty);
        optQtyColor = qty > *optQty ? COINS_CLR_RED : COINS_CLR_GRAY;
    }
    bool optQtyColorChanged = state->optQtyColor != optQtyColor;
    state->optQtyColor = optQtyColor;

    // Stop distance at target risk, bottom-right of Stop input
    std::string optStopText = "--";
    COLORREF optStopColor = COINS_CLR_GRAY;
    {
        if (qty > 0.0 && NetLiquidation > 0.0) {
            double optStop = (NetLiquidation * riskGateway / 100.0) / qty;
            if (price <= 0.0) {
                optStop = state->orderSide == "BUY" ? state->l1Info.last - optStop : state->l1Info.last + optStop;
            }
            optStopText = std::format("{:.{}f}", optStop, state->priceDec);
            optStopColor = (price > 0 ? stopDistOriginal > optStop : (state->orderSide == "BUY" ? optStop > stopDistOriginal : stopDistOriginal > optStop)) ? COINS_CLR_RED : COINS_CLR_GRAY;
        }
    }
    bool optStopColorChanged = state->optStopColor != optStopColor;
    state->optStopColor = optStopColor;

    // Update text, and force the underlying edit to repaint first so the
    // transparent label never leaves stale text ghosted behind the new value.
    auto setHint = [](HWND hLabel, HWND hUnderEdit, const std::string& text, bool colorChanged = false) {
        if (!hLabel) return;
        bool textChanged = SetWindowTextAIfChanged(hLabel, text);
        if (textChanged || colorChanged) {
            if (hUnderEdit) InvalidateRect(hUnderEdit, NULL, TRUE);
            if (colorChanged && !textChanged) InvalidateRect(hLabel, NULL, TRUE);
        }
    };

    setHint(state->hProfitLossPercentLabel, state->hOrderPrice,       profitLossPercentageStr);
    setHint(state->hProfitLossValueLabel,   state->hOrderPrice,       profitLossValueStr);
    setHint(state->hOptStopTarget,          state->hOrderStopPrice,   stopTargetValueStr);
    setHint(state->hOptProfitTarget,        state->hOrderProfitPrice, profitTargetValueStr);
    setHint(state->hRRLabel,                state->hOrderProfitPrice, rrText,                   rrColorChanged);
    setHint(state->hOptQtyLabel,            state->hOrderQty,         optQtyText,               optQtyColorChanged);
    setHint(state->hOptStopLabel,           state->hOrderStopPrice,   optStopText,              optStopColorChanged);
}

void Market_Focus_OrderRow(TsState* state) {
    if (state->orderBarVisible && state->hOrderPrice) {
        SetFocus(state->hOrderPrice);
        int len = GetWindowTextLengthA(state->hOrderPrice);
        SendMessageA(state->hOrderPrice, EM_SETSEL, len, len);
    } else {
        HWND hTarget = NULL;
        for (auto it = state->orderRows.rbegin(); it != state->orderRows.rend(); ++it) {
            if (!it->hPriceEdit) continue;
            if (it->parentId == 0) {
                hTarget = it->hPriceEdit;
                break;
            }
            if (!hTarget) hTarget = it->hPriceEdit;
        }
        if (hTarget) {
            SetFocus(hTarget);
            int len = GetWindowTextLengthA(hTarget);
            SendMessageA(hTarget, EM_SETSEL, len, len);
        }
    }
}

static void OrderBar_Show(HWND hWnd, TsState* state, const std::string& side) {
    if (!state || !state->hOrderLabel) return;
    state->orderSide = side;
    state->orderBarVisible = true;
    Market_TrimTimeSalesLists(state);

    // Pre-fill price from current last / bid / ask
    double suggestedPrice = 0.0;
    if (side == "BUY"  && state->l1Info.bid > 0.0) suggestedPrice = state->l1Info.bid;
    else if (side == "SELL" && state->l1Info.ask > 0.0) suggestedPrice = state->l1Info.ask;
    else if (state->l1Info.last > 0.0) suggestedPrice = state->l1Info.last;
    
    SetWindowTextA(state->hOrderPrice, std::format("{:.{}f}", suggestedPrice, state->priceDec).c_str());
    int qty = (state->isForex ? FX_DEFAULT_QTY : qtyGateway) * (side == "BUY" ? 1 : -1);
    SetWindowTextA(state->hOrderQty, std::format("{:+}", qty).c_str());
    
    SetWindowTextA(state->hOrderLabel, side.substr(0, 1).c_str());
    InvalidateRect(state->hOrderLabel, NULL, TRUE);

    const int fullShow = state->compactBar() ? SW_HIDE : SW_SHOW;
    ShowWindow(state->hOrderLabel,    SW_SHOW);
    ShowWindow(state->hTotalLabel,    SW_SHOW);
    ShowWindow(state->hTotalQtyLabel, SW_SHOW);
    ShowWindow(state->hOrderPrice,    SW_SHOW);
    ShowWindow(state->hOrderQty,      SW_SHOW);

    for (HWND h : { state->hOrderStopPrice, state->hOrderProfitPrice,
                    state->hProfitLossPercentLabel, state->hProfitLossValueLabel,
                    state->hRRLabel, state->hOptQtyLabel, state->hOptStopLabel,
                    state->hOptStopTarget, state->hOptProfitTarget }) {
        ShowWindow(h, fullShow);
    }
    
    const double defStop = state->isForex ? FX_DEFAULT_STOP : stopGateway;
    const double defProfit = state->isForex ? FX_DEFAULT_PROFIT : profitGateway;
    SetWindowTextA(state->hOrderStopPrice,   std::format("{:.{}f}", state->compactBar() ? 0.0 : defStop, state->priceDec).c_str());
    SetWindowTextA(state->hOrderProfitPrice, std::format("{:.{}f}", state->compactBar() ? 0.0 : defProfit, state->priceDec).c_str());
    Market_UpdateOrderRiskLabel(state);

    Market_Layout(hWnd, state);
    PostMessage(hWnd, WM_ACTIVATE_ORDER_ROW, 0, 0);
}

void Market_Layout_HideBar(HWND hWnd, TsState* state) {
    for (HWND h : { state->hOrderLabel, state->hOrderPrice, state->hOrderQty,
                    state->hOrderStopPrice, state->hOrderProfitPrice,
                    state->hTotalLabel, state->hTotalQtyLabel,
                    state->hProfitLossPercentLabel, state->hProfitLossValueLabel,
                    state->hRRLabel, state->hOptQtyLabel, state->hOptStopLabel,
                    state->hOptStopTarget, state->hOptProfitTarget }) {
        ShowWindow(h, SW_HIDE);
    }
    state->orderBarVisible = false;
    Market_TrimTimeSalesLists(state);
    Market_Layout(hWnd, state);
    PostMessage(hWnd, WM_ACTIVATE_ORDER_ROW, 0, 0);
}

// Helper: handles Ctrl+Left/Right to toggle BUY/SELL order bar.
// isRight = true for right Ctrl (SELL), false for left Ctrl (BUY).
static void Market_HandleCtrlOrderBar(HWND hWnd, TsState* state, bool isRight) {
    if (!state) return;
    if (isRight) {
        if (state->orderBarVisible && state->orderSide == "SELL") {
            Market_Layout_HideBar(hWnd, state);
        } else {
            OrderBar_Show(hWnd, state, "SELL");
        }
    } else {
        if (state->orderBarVisible && state->orderSide == "BUY") {
            Market_Layout_HideBar(hWnd, state);
        } else {
            OrderBar_Show(hWnd, state, "BUY");
        }
    }
}
// ── Shared edit-field subclass (order bar + editable order rows) ─────────────
// One subclass proc serves every price/qty-style edit in a Market window:
//   - the 4 order-entry-bar edits (Price / Stop / Profit / Qty)
//   - the Price / Qty edits of each editable-order row
// uIdSubclass selects the field kind (step size / decimals):
enum MarketEditKind : UINT_PTR {
    MEDIT_PRICE = 1,   // step 0.01 (Shift: 1.0), 2 decimals   (Price, Stop, Profit)
    MEDIT_QTY   = 2    // step 1    (Shift: 10),  signed by side
};

// Returns the order row owning `hEdit`, or nullptr if it's an order-bar edit.
static MarketOrderRow* Market_FindOrderRow(TsState* st, HWND hEdit) {
    if (!st) return nullptr;
    for (auto& r : st->orderRows)
        if (r.hPriceEdit == hEdit || r.hQtyEdit == hEdit) return &r;
    return nullptr;
}

// Re-asserts the transparent hint labels on top of an edit after anything that
// could have changed its selection/focus (EDIT draws its selection highlight
// via GetDC, not necessarily through WM_PAINT).
static void Market_RedrawEditHints(TsState* st, MarketOrderRow* row, HWND hEdit) {
    if (!st) return;
    if (row) {
        auto redraw = [](HWND h) { if (h && IsWindowVisible(h)) { InvalidateRect(h, NULL, TRUE); UpdateWindow(h); } };
        redraw(row->hTotalLabel);
        redraw(row->hQtyTifLabel);
    } else {
        Market_RedrawHintsFor(st, hEdit);
    }
}

// ENTER on an order-bar field: validate, submit a new order, hide the bar.
static void Market_SubmitOrderBar(HWND hMarket, TsState* st) {
    if (!st || st->l1Info.last <= 0.0) return;
    const double safety = st->isForex ? FX_SAFETY : safetyGateway;

    double price       = EditNum(st->hOrderPrice);
    double qty         = std::abs(EditNum(st->hOrderQty));
    double stopPrice   = EditNum(st->hOrderStopPrice);
    double profitPrice = EditNum(st->hOrderProfitPrice);

    if (!std::isfinite(price) || !std::isfinite(qty) || !std::isfinite(stopPrice) || !std::isfinite(profitPrice))
        return;
    if (stopPrice < 0.0 || profitPrice < 0.0)
        return;

    if ((price > 0 || stopPrice > 0) && qty > 0) {
        auto fail = [&](const std::string& msg, const char* title) {
            MessageBoxA(hMarket, msg.c_str(), title, MB_ICONERROR);
        };

        const double minDist = st->isForex ? FX_TICK : 0.1;
        if (stopPrice > 0.0 && stopPrice < minDist) {
            fail(std::format("Stop must be at least {:.{}f}.", minDist, st->priceDec), "Invalid Stop Price"); return;
        }
        if (profitPrice > 0.0 && profitPrice < minDist) {
            fail(std::format("Profit must be at least {:.{}f}.", minDist, st->priceDec), "Invalid Profit Price"); return;
        }

        // Stop-loss and profit-taker edit fields are distances from the fill
        // price when an entry limit price is set (price > 0).  With price == 0,
        // they are market-order inputs and must instead be absolute prices.
        double stopPriceAwayFrom = price > 0 ? price : st->l1Info.last;
        if (price > 0 && stopPrice > 0)   stopPrice   = st->orderSide == "BUY" ? price - stopPrice   : price + stopPrice;
        if (price > 0 && profitPrice > 0) profitPrice = st->orderSide == "BUY" ? price + profitPrice : price - profitPrice;

        if (price > 0) {
            if (st->orderSide == "BUY") {
                if (price > st->l1Info.last + safety) {
                    fail(std::format("Entry price is more than {:.{}f} above the last price.\nPlease check the price.", safety, st->priceDec), "Invalid Entry Price"); return;
                }
                if (stopPrice > 0 && stopPrice >= price) {
                    fail("Stop price must be below the entry price for a BUY order.", "Invalid Stop Price"); return;
                }
                if (profitPrice > 0 && profitPrice <= price) {
                    fail("Profit price must be above the entry price for a BUY order.", "Invalid Profit Price"); return;
                }
            } else if (st->orderSide == "SELL") {
                if (price < st->l1Info.last - safety) {
                    fail(std::format("Entry price is more than {:.{}f} below the last price.\nPlease check the price.", safety, st->priceDec), "Invalid Entry Price"); return;
                }
                if (stopPrice > 0 && stopPrice <= price) {
                    fail("Stop price must be above the entry price for a SELL order.", "Invalid Stop Price"); return;
                }
                if (profitPrice > 0 && profitPrice >= price) {
                    fail("Profit price must be below the entry price for a SELL order.", "Invalid Profit Price"); return;
                }
            }
        } else {
            if (st->orderSide == "SELL") {
                if (stopPrice > 0 && stopPrice <= st->l1Info.last) {
                    fail("Stop price must be above the last price for a SELL order.", "Invalid Stop Price"); return;
                }
                if (profitPrice > 0 && profitPrice >= st->l1Info.last) {
                    fail("Profit price must be below the last price for a SELL order.", "Invalid Profit Price"); return;
                }
            } else if (st->orderSide == "BUY") {
                if (stopPrice > 0 && stopPrice >= st->l1Info.last) {
                    fail("Stop price must be below the last price for a BUY order.", "Invalid Stop Price"); return;
                }
                if (profitPrice > 0 && profitPrice <= st->l1Info.last) {
                    fail("Profit price must be above the last price for a BUY order.", "Invalid Profit Price"); return;
                }
            }
        }
        api().submitOrder(st->conId, st->symbol, st->orderSide, st->isOvernight, qty, price, stopPrice, stopPriceAwayFrom, profitPrice);
        st->focusNewOrderUntil = GetTickCount64() + 5000;
    }
    Market_Layout_HideBar(hMarket, st);
}

// ENTER on an editable-order row: modify that order in place.
static void Market_SubmitOrderRow(MarketOrderRow& row) {
    double price = EditNum(row.hPriceEdit);
    double qty   = row.originalQty;
    if (!row.partialFill) {
        qty = std::abs(EditNum(row.hQtyEdit));
    }
    if (price > 0.0 && qty > 0.0)
        api().modifyOrder(row.orderId, price, qty);
}

static LRESULT CALLBACK Market_EditSubclassProc(
    HWND hEdit, UINT msg, WPARAM wParam, LPARAM lParam,
    UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/)
{
    if (msg == WM_GETDLGCODE)
        return DefSubclassProc(hEdit, msg, wParam, lParam)
               | DLGC_WANTTAB | DLGC_WANTARROWS | DLGC_WANTALLKEYS;

    if (msg == WM_CHAR) {
        if (!IsAllowedNumericEditCharacter(wParam))
            return 0;
    }

    // Resolved once per message. row == nullptr  → order-bar edit,
    //                            row != nullptr  → editable-order-row edit.
    HWND hMarket = GetParent(hEdit);
    auto mIt = marketStates.find(hMarket);
    TsState* st = (mIt != marketStates.end()) ? mIt->second : nullptr;
    MarketOrderRow* row = Market_FindOrderRow(st, hEdit);

    if (msg == WM_KEYDOWN && st) {
        // ESC on an editable-order row cancels just that order.
        // Shift+ESC falls through to the parent (cancel all orders for the symbol).
        if (wParam == VK_ESCAPE && row && !(GetKeyState(VK_SHIFT) & 0x8000)) {
            if (lockHotkeys) return 0;
            api().cancelOrder(row->orderId, true);
            PostMessage(hMarket, WM_ACTIVATE_ORDER_ROW, 0, 0);
            return 0;
        }

        // ── Shift+ESC: cancel every order for this symbol ────────────────────
        // ── CTRL: toggle BUY/SELL order bar (falls through to default) ───────
        if (wParam == VK_ESCAPE || wParam == VK_CONTROL || wParam == 'X' || wParam == 'E' || wParam == 'A' || wParam == 'N' || wParam == 'M' || wParam == 'S' || wParam == 'Z' || wParam == 'Q') { // intentionally intercepting on edit controls
            SendMessage(hMarket, WM_KEYDOWN, wParam, lParam);
            return 0;
        }

        // ── TAB: cycle through the combined rows + bar sequence ──────────────
        if (wParam == VK_TAB) {
            std::vector<HWND> order = Market_BuildTabOrder(st);
            for (size_t i = 0; i < order.size(); ++i) {
                if (order[i] == hEdit) {
                    HWND hNext = order[(i + 1) % order.size()];
                    if (hNext) {
                        SetFocus(hNext);
                        int len = GetWindowTextLengthA(hNext);
                        SendMessageA(hNext, EM_SETSEL, len, len);
                    }
                    break;
                }
            }
            Market_RedrawEditHints(st, row, hEdit);
            InvalidateRect(hEdit, NULL, TRUE);
            return 0;
        }

        // ── ENTER: the only place the two kinds really differ ────────────────
        if (wParam == VK_RETURN) {
            if (lockHotkeys) return 0;
            if (row) Market_SubmitOrderRow(*row);
            else     Market_SubmitOrderBar(hMarket, st);
            return 0;
        }

        // ── UP / DOWN: step the value ────────────────────────────────────────
        if (wParam == VK_UP || wParam == VK_DOWN) {
            const bool isPrice = (uIdSubclass == MEDIT_PRICE);
            const std::string& action = row ? row->action : st->orderSide;

            double val = EditNum(hEdit);
            if (!isPrice) val = std::abs(val);

            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            double step = isPrice ? (st->isForex ? (shift ? 0.0001 : FX_TICK) : (shift ? 1.0 : 0.01))
                                  : (st->isForex ? (shift ? 10000.0 : 1000.0) : (shift ? 10.0 : 1.0));
            val += (wParam == VK_UP) ? step : -step;
            if (val < 0.0) val = 0.0;

            std::string s = isPrice ? std::format("{:.{}f}", val, st->priceDec)
                                    : std::format("{:+}", val * (action == "BUY" ? 1 : -1));
            SetWindowTextA(hEdit, s.c_str());
            int len = GetWindowTextLengthA(hEdit);
            SendMessageA(hEdit, EM_SETSEL, len, len);

            if (row) Market_UpdateOrderRowTotalLabel(*row);
            else     Market_UpdateOrderRiskLabel(st);
            Market_RedrawEditHints(st, row, hEdit);
            InvalidateRect(hEdit, NULL, TRUE);
            return 0;
        }

        // Other keys (Left/Right/Home/End/...) fall to the catch-all below.
    }

    // Plain hover (no button held) can't change the selection, skip it so we
    // don't force a repaint on every hover pixel.
    if (msg == WM_MOUSEMOVE && !(wParam & MK_LBUTTON))
        return DefSubclassProc(hEdit, msg, wParam, lParam);

    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hEdit, Market_EditSubclassProc, uIdSubclass);

    LRESULT res = DefSubclassProc(hEdit, msg, wParam, lParam);

    // Catch-all: typed chars, selection keys, mouse click/drag/dblclick, focus.
    // Re-look-up the row since the default handler may have run arbitrary code.
    if (msg != WM_NCDESTROY) {
        auto it2 = marketStates.find(hMarket);
        TsState* st2 = (it2 != marketStates.end()) ? it2->second : nullptr;
        Market_RedrawEditHints(st2, Market_FindOrderRow(st2, hEdit), hEdit);
    }
    return res;
}

static std::string Market_OrderTifTypeBadge(const TradingAPI::OrderInfo& o) {
    std::string badge;
    if (!o.tif.empty() && o.tif != "GTC") badge += o.tif.front();
    if (!o.orderType.empty() && o.orderType != "LMT") badge += o.orderType.front();
    return badge;
}

static std::string Market_FormatOrderPrice(const TradingAPI::OrderInfo& o) {
    return std::format("{:.{}f}", o.price > 0.0 ? o.price : 0.0, PriceDecimals(o.conId));
}

// Creates one editable-order row's controls (unpositioned, Market_LayoutOrderRows
// places them) and pre-fills price/qty from the given order snapshot, mirroring
// Orders_ShowInlinePanel() in orders.h minus its hOrderTypeHint label.
static MarketOrderRow Market_CreateOrderRow(HWND hWnd, HINSTANCE hInst, const TradingAPI::OrderInfo& o, bool autoFocus = true) {
    MarketOrderRow row;
    row.orderId     = o.orderId;
    row.parentId    = o.parentId;
    row.action      = o.action;
    row.orderType   = o.orderType;
    row.tif         = o.tif;
    row.partialFill = (o.status == "Partially Filled");
    row.originalQty = o.totalQty;
    row.trailStopPrice = o.trailStopPrice;
    const std::string badge = Market_OrderTifTypeBadge(o);

    row.hPriceEdit = CreateWindowA("EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
        0, 0, 10, 10, hWnd, NULL, hInst, NULL);
    row.hQtyEdit = CreateWindowA("EDIT", "",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_RIGHT | ES_MULTILINE,
        0, 0, 10, 10, hWnd, NULL, hInst, NULL);
    row.hQtyTifLabel = CreateWindowExA(WS_EX_TRANSPARENT, "STATIC", badge.c_str(),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        0, 0, 10, 10, hWnd, NULL, hInst, NULL);
    row.hTotalLabel = CreateWindowExA(WS_EX_TRANSPARENT, "STATIC", "0",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        0, 0, 10, 10, hWnd, NULL, hInst, NULL);

    SendMessage(row.hPriceEdit,    WM_SETFONT, (WPARAM)hFont16ptbold.get(), TRUE);
    SendMessage(row.hQtyEdit,      WM_SETFONT, (WPARAM)hFont16ptbold.get(), TRUE);
    SendMessage(row.hTotalLabel,   WM_SETFONT, (WPARAM)hFont11ptbold.get(), TRUE);
    SendMessage(row.hQtyTifLabel,  WM_SETFONT, (WPARAM)hFont11ptbold.get(), TRUE);

    SetWindowSubclass(row.hPriceEdit, Market_EditSubclassProc, MEDIT_PRICE, 0);
    SetWindowSubclass(row.hQtyEdit,   Market_EditSubclassProc, MEDIT_QTY,   0);

    std::string priceStr = Market_FormatOrderPrice(o);
    SetWindowTextA(row.hPriceEdit, priceStr.c_str());
    std::string qtyStr = std::format("{:+}", o.totalQty * (o.action == "BUY" ? 1 : -1));
    SetWindowTextA(row.hQtyEdit, qtyStr.c_str());

    if (autoFocus) {
        HWND focus = GetFocus();
        if (!focus || focus == hWnd) SetFocus(row.hPriceEdit);
    }

    return row;
}

// ── Search Popup ──────────────────────────────────────────────────────────────
struct TsSearchState {
    Model::Token symbolResultsToken;
    std::vector<std::string> results;
};

// Shared helper: parse selected result and launch market, then close search dialog
static void TsSearch_SelectAndLaunch(HWND hWnd, int sel) {
    HWND hParent = GetParent(hWnd);
    auto* state = reinterpret_cast<TsSearchState*>(GetWindowLongPtr(hParent, GWLP_USERDATA));
    if (state && sel != LB_ERR && sel < (int)state->results.size()) {
        std::string r = state->results[sel];
        auto dot = r.find('.');
        if (dot != std::string::npos) {
            try {
                int cid = std::stoi(r.substr(0, dot));
                std::string rest = r.substr(dot + 1);
                auto d2 = rest.find('.');
                StartMarket((d2 != std::string::npos) ? rest.substr(0, d2) : rest, cid);
            } catch (const std::exception&) {}
        }
        DestroyWindow(GetParent(hWnd));
    }
}

LRESULT CALLBACK TsSearchEditSubclass(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (msg == WM_KEYDOWN) {
        HWND hTsSearchList = GetDlgItem(GetParent(hWnd), ID_MARKET_SEARCH_LIST);
        bool vis = IsWindowVisible(hTsSearchList);
        if (wParam == VK_DOWN && vis) {
            int count = SendMessage(hTsSearchList, LB_GETCOUNT, 0, 0);
            int sel = SendMessage(hTsSearchList, LB_GETCURSEL, 0, 0);
            if (sel + 1 < count) SendMessage(hTsSearchList, LB_SETCURSEL, sel + 1, 0);
            return 0;
        }
        if (wParam == VK_UP && vis) {
            int sel = SendMessage(hTsSearchList, LB_GETCURSEL, 0, 0);
            if (sel > 0) SendMessage(hTsSearchList, LB_SETCURSEL, sel - 1, 0);
            return 0;
        }
        if (wParam == VK_RETURN && vis) {
            int sel = SendMessage(hTsSearchList, LB_GETCURSEL, 0, 0);
            if (sel == LB_ERR && SendMessage(hTsSearchList, LB_GETCOUNT, 0, 0) > 0) sel = 0;
            TsSearch_SelectAndLaunch(hWnd, sel);
            return 0;
        }
        if (wParam == VK_ESCAPE) { DestroyWindow(GetParent(hWnd)); return 0; }
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hWnd, TsSearchEditSubclass, uIdSubclass);
    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

LRESULT CALLBACK TsSearchListSubclass(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    (void)dwRefData;
    if (msg == WM_LBUTTONUP) {
        int sel = SendMessage(hWnd, LB_GETCURSEL, 0, 0);
        if (sel != LB_ERR) {
            TsSearch_SelectAndLaunch(hWnd, sel);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hWnd, TsSearchListSubclass, uIdSubclass);
    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

LRESULT CALLBACK WndProcTsSearch(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE: {
            HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;
            auto* state = new TsSearchState();
            SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
            HWND hTsSearchEdit = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_UPPERCASE | ES_AUTOHSCROLL, 10, 10, 240, 24, hWnd, (HMENU)ID_MARKET_SEARCH_INPUT, hInst, NULL);
            SetWindowSubclass(hTsSearchEdit, TsSearchEditSubclass, 1, 0);
            HWND hTsSearchList = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 10, 40, 240, 180, hWnd, (HMENU)ID_MARKET_SEARCH_LIST, hInst, NULL);
            SetWindowSubclass(hTsSearchList, TsSearchListSubclass, 2, 0);
            SendMessage(hTsSearchList, WM_SETFONT, (WPARAM)hFont14pt.get(), TRUE);
            state->symbolResultsToken = api().model().onTopic(Topic::SymbolResults, [hWnd] {
                auto* state = reinterpret_cast<TsSearchState*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
                if (!state) return;
                state->results = *api().symbolsSnap();
                HWND hTsSearchList = GetDlgItem(hWnd, ID_MARKET_SEARCH_LIST);
                SendMessage(hTsSearchList, LB_RESETCONTENT, 0, 0);
                for (const auto& r : state->results) {
                    auto d = r.find('.');
                    std::string disp = (d != std::string::npos) ? r.substr(d + 1) : r;
                    SendMessageA(hTsSearchList, LB_ADDSTRING, 0, (LPARAM)disp.c_str());
                }
            });
            SetFocus(hTsSearchEdit);
            break;
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == ID_MARKET_SEARCH_INPUT && HIWORD(wParam) == EN_CHANGE) {
                std::string text = EditText(GetDlgItem(hWnd, ID_MARKET_SEARCH_INPUT));
                if (!text.empty()) { api().searchSymbols(hWnd, text.c_str()); }
                else {
                    SendMessage(GetDlgItem(hWnd, ID_MARKET_SEARCH_LIST), LB_RESETCONTENT, 0, 0);
                    auto* state = reinterpret_cast<TsSearchState*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
                    if (state) state->results.clear();
                }
            }
            break;
        case WM_DESTROY: {
            auto* state = reinterpret_cast<TsSearchState*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
            if (state) {
                state->symbolResultsToken.reset();
                delete state;
                SetWindowLongPtr(hWnd, GWLP_USERDATA, 0);
            }
            break;
        }
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);
}

// Height of the order entry bar when visible (0 otherwise).
static int Market_OrderBarH(const TsState* state) {
    return (state && state->orderBarVisible)
        ? ORDER_BAR_H / (state->compactBar() ? 2 : 1)
        : 0;
}

// Height of the body area (Level 2 / T&S / Executions), identical to the
// bodyH that Market_Layout() uses. Shared so splitter hit-testing and drag
// math always agree with where the splitters are actually drawn.
static int Market_BodyH(HWND hWnd, const TsState* state) {
    RECT rc; GetClientRect(hWnd, &rc);
    const int hdrH = Caption_H(hWnd) + HEADER_H;
    return rc.bottom - hdrH - Market_OrderBarH(state);
}

// Vertical space taken by the editable-order rows above hTsList. Market_Layout
// places the T&S lists below them and subtracts half of it from F100's height,
// so hit-testing and dragging must match. Does not affect the left (L2/Exec) splitter.
static int Market_OrdersPanelH(const TsState* state) {
    return state ? (int)state->orderRows.size() * MARKET_ORDER_ROW_H : 0;
}

static int HitTestSplitter(HWND hWnd, TsState* state, int x, int y) {
    RECT rc; GetClientRect(hWnd, &rc);
    const int capH       = Caption_H(hWnd);
    const int barH       = Market_OrderBarH(state);
    const int bodyH      = Market_BodyH(hWnd, state);
    const int splitThick = 4;

    int relY = y - capH - HEADER_H - barH;
    if (relY < 0 || relY > bodyH) return 0;

    // Left column (L2 / Executions) splitter, x within [0, L2_W)
    if (x >= 0 && x < L2_W) {
        int leftSplitYPos = (int)(bodyH * state->splitYExec);
        if (relY >= leftSplitYPos - splitThick && relY <= leftSplitYPos + splitThick)
            return 2;
        return 0;
    }

    // Right T&S column splitter (hTsListF100 / hTsListF1000)
    const int tsX = L2_W + splitThick;
    const int tsW = rc.right - tsX;
    int relX = x - tsX;
    if (relX < 0) return 0;

    int leftW = 0, rightW = 0;
    Market_TsColumnWidths(tsW, splitThick, leftW, rightW);
    const int ordersPanelH = Market_OrdersPanelH(state);
    int rightSplitYPos = ordersPanelH + (int)(bodyH * state->splitY) - ordersPanelH / 2;

    if (relX >= leftW + splitThick && relY >= ordersPanelH && relY >= rightSplitYPos - splitThick && relY <= rightSplitYPos + splitThick)
        return 1;

    return 0;
}

// ── L2 list refresh ───────────────────────────────────────────────────────────
// Renders asks (red) on top, bids (blue) below in a single Price/Size list.
// lParam: 1 = ask row, 2 = bid row  (used by NM_CUSTOMDRAW for colouring).
static void Market_OnBook(TsState* state, const L2Book& book) {
    if (!state || !state->hL2List) return;
    for (int row = 0; row < 12; ++row) {
        const auto& snapshotRow = book.rows[static_cast<size_t>(row)];
        const bool populated = snapshotRow.populated && snapshotRow.price > 0.0 && snapshotRow.size > 0.0;
        const double newPrice = populated ? snapshotRow.price : 0.0;
        const double newSize = populated ? snapshotRow.size : 0.0;
        if (state->l2Price[row] != newPrice)
            state->l2TickAt[row] = 0;
        state->l2Size[row] = newSize;
        state->l2Price[row] = newPrice;
    }

    // Bars are relative to the biggest row, so any change can rescale all rows.
    InvalidateRect(state->hL2List, NULL, FALSE);
}

// ── Open-orders + executions list refresh ─────────────────────────────────────
// Renders this window's currently open (editable) orders first, bold,
// "QTY @ PRICE", sourced from state->openOrdersSummary,
// followed by every already-executed order for the current symbol, exactly
// as before.
// lParam per row: 1 = BUY execution, 2 = SELL execution, 3 = BUY open order
// (bold), 4 = SELL open order (bold), see NM_CUSTOMDRAW below.
static void Market_RefreshExec(HWND hWnd, TsState* state) {
    if (!state || !state->hExecList) return;
    const int dec = state->priceDec;

    HWND hList = state->hExecList;
    // ── Executions (as before) ───────────────────────────────────────────────
    auto executions = api().executions();
    struct ExecRow {
        int side;
        std::string action;
        std::string quote;
    };
    std::vector<ExecRow> rows;
    rows.reserve(state->openOrdersSummary.size() + executions->size());
    std::string signature;
    auto addRow = [&](int side, std::string action, std::string quote) {
        signature += std::format("{}:{}:{}:{}:{};", side, action.size(), action, quote.size(), quote);
        rows.push_back({ side, std::move(action), std::move(quote) });
    };

    for (const auto& o : state->openOrdersSummary) {
        std::string quoteStr;
        if (o.trailStopPrice > 0.0)
            quoteStr = std::format("{} | {}", FormatFixed(o.trailStopPrice, dec), FormatFixed(o.price, dec));
        else if (o.price > 0)
            quoteStr = FormatFixed(o.price, dec);
        else
            quoteStr = std::format("{:.0f} @ MKT", o.totalQty);
        if (o.status != "Submitted" && o.orderType == "LMT")
            quoteStr += "?";
        addRow(o.action == "BUY" ? 3 : 4, o.action, std::move(quoteStr));
    }

    for (const auto& o : *executions) {
        if (state->isForex ? (o.conId != state->conId) : (o.symbol != state->symbol)) continue;

        // Normalise side: execDetails stores "BOT"/"SLD", openOrder stores "BUY"/"SELL"
        std::string side = o.action;
        if (side == "BOT") side = "BUY";
        else if (side == "SLD") side = "SELL";

        std::string quoteStr;
        if (o.price > 0)
            quoteStr = std::format("{:.0f} @ {}", o.filledQty > 0 ? o.filledQty : o.totalQty, FormatFixed(o.price, dec));
        else if (o.avgFillPx > 0)
            quoteStr = std::format("{:.0f} @ {}", o.filledQty > 0 ? o.filledQty : o.totalQty, FormatFixed(o.avgFillPx, dec));
        else
            quoteStr = std::format("{:.0f} @ --", o.filledQty > 0 ? o.filledQty : o.totalQty);
        int rowSide = side == "BUY" ? 1 : 2;
        addRow(rowSide, std::move(side), std::move(quoteStr));
    }

    if (signature == state->execSignature) return;
    state->execSignature = std::move(signature);

    SendMessage(hList, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(hList);
    int row = 0;
    for (const auto& execRow : rows) {
        LVITEMA lvi = {}; lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem  = row;
        lvi.lParam = execRow.side;
        lvi.pszText = (LPSTR)execRow.action.c_str();
        ListView_InsertItem(hList, &lvi);
        ListView_SetItemText(hList, row, 1, (LPSTR)execRow.quote.c_str());
        ++row;
    }
    SendMessage(hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hList, NULL, FALSE);
}

// Rebuilds state->orderRows from orderSort(*api().orders()), keeping it limited
// to editable orders (api().orderIsEditable()) belonging to this window's
// conId (falling back to a symbol match for the rare case an order hasn't
// had its conId populated yet, mirrors Market_RefreshExec's symbol match).
// Existing rows are matched by orderId and left with their current
// price/qty text untouched (the user may be mid-edit), only metadata
// (tif/orderType/partialFill) is refreshed. Rows for orders that disappeared
// (filled/cancelled/no longer editable) are destroyed; rows for newly
// editable orders are created and pre-filled fresh. Relayout only when the
// row count or a row's partial-fill state changes.
static void Market_SyncOrderRows(HWND hWnd, TsState* state) {
    if (!state) return;
    HINSTANCE hInst = (HINSTANCE)GetWindowLongPtr(hWnd, GWLP_HINSTANCE);
    const size_t originalRowCount = state->orderRows.size();
    bool layoutNeeded = false;
    const ULONGLONG now = GetTickCount64();
    const bool waitingForNewOrder = state->focusNewOrderUntil && now <= state->focusNewOrderUntil;
    if (state->focusNewOrderUntil && !waitingForNewOrder)
        state->focusNewOrderUntil = 0;
    int focusNewOrderId = -1;
    HWND focusNewEdit = NULL;

    auto orders = orderSort(*api().orders());
    std::vector<TradingAPI::OrderInfo> matched;
    for (auto& o : orders) {
        if (!api().orderIsEditable(o.status)) continue;
        bool matches = (state->conId > 0 && o.conId == state->conId) ||
                       (o.conId <= 0 && !o.symbol.empty() && o.symbol == state->symbol);
        if (matches) matched.push_back(o);
    }

    // ── Feed hExecList's bold "open orders" rows from the same `matched` ────
    // list above, no extra API call. orderSort() already orders by
    // priority (submitted/partial first) then orderId desc, so the bold rows
    // land in that order at the top of the exec list.
    state->openOrdersSummary.clear();
    state->openOrdersSummary.reserve(matched.size());
    for (auto& o : matched) {
        MarketOpenOrderSummary sum;
        sum.orderId        = o.orderId;
        sum.action         = o.action;
        sum.totalQty       = o.totalQty;
        sum.price          = o.price;
        sum.trailStopPrice = o.trailStopPrice;
        sum.status         = o.status;
        sum.orderType      = o.orderType;
        state->openOrdersSummary.push_back(sum);
    }
    Market_RefreshExec(hWnd, state);

    std::unordered_set<int> matchedIds;
    for (auto& o : matched) matchedIds.insert(o.orderId);

    for (int i = (int)state->orderRows.size() - 1; i >= 0; --i) {
        if (!matchedIds.count(state->orderRows[i].orderId)) {
            Market_DestroyOrderRow(state->orderRows[i]);
            state->orderRows.erase(state->orderRows.begin() + i);
            layoutNeeded = true;
        }
    }

    for (auto& o : matched) {
        MarketOrderRow* existing = nullptr;
        for (auto& row : state->orderRows) {
            if (row.orderId == o.orderId) { existing = &row; break; }
        }
        if (existing) {
            bool partialFill = (o.status == "Partially Filled");
            if (existing->partialFill != partialFill)
                layoutNeeded = true;
            existing->partialFill = partialFill;
            existing->originalQty = o.totalQty;
            existing->trailStopPrice = o.trailStopPrice;
            existing->orderType   = o.orderType;
            existing->tif         = o.tif;
            existing->parentId    = o.parentId;

            // Refresh price/qty from the live order, but never while the user is
            // actively typing in that field.
            if (existing->hPriceEdit && GetFocus() != existing->hPriceEdit) {
                std::string priceStr = Market_FormatOrderPrice(o);
                if (SetWindowTextAIfChanged(existing->hPriceEdit, priceStr))
                    CenterEditText(existing->hPriceEdit);
            }
            if (existing->hQtyEdit && !existing->partialFill && GetFocus() != existing->hQtyEdit) {
                std::string qtyStr = std::format("{:+}", o.totalQty * (o.action == "BUY" ? 1 : -1));
                if (SetWindowTextAIfChanged(existing->hQtyEdit, qtyStr))
                    CenterEditText(existing->hQtyEdit);
            }

            SetWindowTextAIfChanged(existing->hQtyTifLabel, Market_OrderTifTypeBadge(o));
            Market_UpdateOrderRowTotalLabel(*existing); // keep the notional hint in sync too
        } else {
            const bool allowAutoFocus = !(waitingForNewOrder && o.parentId != 0);
            MarketOrderRow newRow = Market_CreateOrderRow(hWnd, hInst, o, allowAutoFocus);
            state->orderRows.push_back(newRow);
            layoutNeeded = true;
            if (waitingForNewOrder && o.parentId == 0 && o.orderId > focusNewOrderId && newRow.hPriceEdit) {
                focusNewOrderId = o.orderId;
                focusNewEdit = newRow.hPriceEdit;
            }
        }
    }

    /*/ Newest order (highest orderId) first, so the top row is the last order placed.
    // Layout, TAB order (Market_BuildTabOrder) and initial focus (Market_Focus_OrderRow)
    // all iterate orderRows in vector order, so they follow automatically.
    std::stable_sort(state->orderRows.begin(), state->orderRows.end(),
        [](const MarketOrderRow& a, const MarketOrderRow& b) {
            return a.orderId > b.orderId;
        });*/

    if (state->orderRows.size() != originalRowCount) layoutNeeded = true;
    if (layoutNeeded) Market_Layout(hWnd, state);

    if (focusNewEdit) {
        state->focusNewOrderUntil = 0;
        if (!state->orderBarVisible) {
            SetFocus(focusNewEdit);
            int len = GetWindowTextLengthA(focusNewEdit);
            SendMessageA(focusNewEdit, EM_SETSEL, len, len);
        }
    }
}

// ── Header paint ──────────────────────────────────────────────────────────────
//
// Fixed-position zones (never move with resize):
//   [LC_MARGIN .. LC_MARGIN] , speaker icon (top half) + checkbox (bottom half)
//   [rc.right - RB_TOTAL - RB_MARGIN .. rc.right - RB_MARGIN] , Ask/Bid block
//
// Stats block starts at STATS_X, two rows:
//   Row 1 (top half):    O:  C:  H:  L:
//   Row 2 (bottom half): Pos:  Avg:
//
// Last+Change block: right-aligned to just left of the Ask/Bid block.
//   Drawn as: large last price then smaller change/pct%, right edge = RB_X - 8.
//   Left edge is flexible, the block is right-justified into whatever space remains.
//
static void Market_PaintHeader(HWND hWnd, TsState* state) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hWnd, &ps);

    // Double-buffering: draw the entire header to a memory DC then blit once
    RECT rc; GetClientRect(hWnd, &rc);
    HDC hdcOrig = hdc;

    // Width is fixed for the life of this window (non-resizable), so the
    // memory DC/bitmap only need to be created once and reused every paint.
    if (!state->hdcHeaderMem)
        state->hdcHeaderMem.reset(CreateCompatibleDC(hdcOrig));
    if (!state->hbmHeader || state->headerBmpW != rc.right) {
        state->hbmHeader.reset(rc.right > 0 ? CreateCompatibleBitmap(hdcOrig, rc.right, HEADER_H) : NULL);
        state->headerBmpW = rc.right;
    }
    HDC hdcMem = state->hdcHeaderMem.get();
    if (!hdcMem || !state->hbmHeader) {
        EndPaint(hWnd, &ps);
        return;
    }
    HBITMAP hbmOld = (HBITMAP)SelectObject(hdcMem, state->hbmHeader.get());
    if (!hbmOld || hbmOld == HGDI_ERROR) {
        EndPaint(hWnd, &ps);
        return;
    }
    hdc = hdcMem; // redirect all subsequent drawing to the memory DC

    const COLORREF textColor  = darkMode ? DM_TEXT : GetSysColor(COLOR_WINDOWTEXT);
    const COLORREF labelColor = darkMode ? RGB(160,160,160) : RGB(110,110,110);

    // Fill background
    RECT hdrRc = { 0, 0, rc.right, HEADER_H };
    FillRect(hdc, &hdrRc, ThemeBrush());
    SetBkMode(hdc, TRANSPARENT);

    const TradingAPI::L1Book& L1 = state->l1Info;

    const int rowH = HEADER_H / 2;   // height of each of the two stat rows

    // ── Pre-measure the Last + PnL block so the sparkline can end where it begins ──
    const int RB_X     = rc.right - RB_TOTAL - RB_MARGIN - 2;   // left edge of Ask/Bid block
    const int LC_RIGHT = RB_X - 10;                             // right edge of last+PnL block
    const int STATS_X  = LC_MARGIN;

    double dPnL = state->dailyPnL;
    double uPnL = state->unrealizedPnL;
    std::string bufD = FormatFixed(dPnL, 2, true);
    std::string bufU = FormatFixed(uPnL, 2, true);

    std::string lastStr = Market_Fmt(L1.last > 0.0 ? L1.last : L1.prevClose, state->priceDec);
    SIZE lastSz = {}, bufDSz = {}, bufUSz = {};
    SelectObject(hdc, hFont21ptbold.get());
    GetTextExtentPoint32A(hdc, lastStr.c_str(), (int)lastStr.size(), &lastSz);
    SelectObject(hdc, hFont11ptbold.get());
    GetTextExtentPoint32A(hdc, bufD.c_str(), (int)bufD.size(), &bufDSz);
    GetTextExtentPoint32A(hdc, bufU.c_str(), (int)bufU.size(), &bufUSz);

    int lcBlockW = std::max(lastSz.cx, bufDSz.cx + bufUSz.cx + 7) + 7;
    int lcX = LC_RIGHT - lcBlockW;
    if (lcX < STATS_X) lcX = STATS_X;

    // Sparkline spans from the left edge of the header up to the Last block.
    // Drawn first so all labels paint on top of it.
    const int sparkW = std::max(1, lcX - (int)rc.left);
    state->sparkline.Draw(hdc, rc, (float)sparkW, HEADER_H - 2);

    // ── Color helpers ─────────────────────────────────────────────────────────
    COLORREF lowColor = COINS_CLR_GRAY;
    COLORREF highColor = COINS_CLR_GRAY;
    if (L1.low > 0.0 && L1.high > 0.0 && L1.last > 0.0) {
        bool closerToLow = std::abs(L1.last - L1.low) <= std::abs(L1.high - L1.last);
        lowColor = closerToLow ? COINS_CLR_ORANGE : COINS_CLR_YELLOW;
        highColor = closerToLow ? COINS_CLR_YELLOW : COINS_CLR_ORANGE;
    }
    // COLORREF posColor  = (state->position > 0.0) ? COINS_CLR_GREEN : (state->position < 0.0) ? COINS_CLR_RED : textColor;
    // COLORREF avgPrColor = textColor;
    // if (displayLast > 0.0 && state->avgPrice > 0.0) avgPrColor = (displayLast >= state->avgPrice) ? COINS_CLR_GREEN : COINS_CLR_RED;


    // Ask (top row, red)
    {
        SetTextColor(hdc, COINS_CLR_RED);

        SelectObject(hdc, hFont16ptbold.get());
        std::string askStr = Market_Fmt(L1.ask, state->priceDec);
        RECT pr = { RB_X, 1, RB_X + RB_PRICE_W, rowH };
        DrawTextA(hdc, askStr.c_str(), -1, &pr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SelectObject(hdc, hFont11ptbold.get());
        std::string askSzStr = " x " + Market_FmtSz(state, L1.askSize);
        RECT sr = { RB_X + RB_PRICE_W, 1, RB_X + RB_TOTAL, rowH };
        DrawTextA(hdc, askSzStr.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    // Bid (bottom row, blue)
    {
        SetTextColor(hdc, COINS_CLR_BLUE);

        SelectObject(hdc, hFont16ptbold.get());
        std::string bidStr = Market_Fmt(L1.bid, state->priceDec);
        RECT pr = { RB_X, rowH, RB_X + RB_PRICE_W, HEADER_H - 1 };
        DrawTextA(hdc, bidStr.c_str(), -1, &pr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SelectObject(hdc, hFont11ptbold.get());
        std::string bidSzStr = " x " + Market_FmtSz(state, L1.bidSize);
        RECT sr = { RB_X + RB_PRICE_W, rowH, RB_X + RB_TOTAL, HEADER_H - 1 };
        DrawTextA(hdc, bidSzStr.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(hdc, hFont11ptbold.get());
    
    // Determine Colors
    COLORREF dPnlColor = (dPnL > 0.0) ? COINS_CLR_GREEN : (dPnL < 0.0 ? COINS_CLR_RED : (L1.last > 0.0 ? textColor : COINS_CLR_GRAY));
    COLORREF uPnlColor = (uPnL > 0.0) ? COINS_CLR_GREEN : (uPnL < 0.0 ? COINS_CLR_RED : (L1.last > 0.0 ? textColor : COINS_CLR_GRAY));

    // Row 1: O  C  H  L
    struct StatItem { const char* label; std::string value; COLORREF color; const wchar_t* wIcon = nullptr; };
    StatItem row1[] = {
        //{ "", Market_Fmt(L1.prevClose), closeColor  },
        { "", " " + Market_Fmt(L1.high, state->priceDec),      highColor,SPEAKER_GLYPH  },
        //{ " P:", Market_FmtQty(state->position),      textColor  },
        
        { "", "",    highColor, LOCATE_GLYPH  },
        //{ "", (L1.last > 0 && L1.vwap > 0) ? " " + Market_Fmt(L1.last - L1.vwap) : " --",    vwapColor, LOCATE_GLYPH  },
        //{ "", formatVolume((long long)volRates.vol5min), rateColor(volRates.volRatio) },
    };

    std::string imbStr;
    COLORREF imbColor = textColor;
    if (std::isfinite(L1.auctionImbalance) && L1.auctionImbalance != 0.0 &&
        std::fabs(L1.auctionImbalance) <= static_cast<double>(LLONG_MAX / 2)) {
        imbStr = " " + formatVolume(std::llabs(static_cast<long long>(std::llround(L1.auctionImbalance))));
        imbColor = (L1.auctionImbalance > 0.0) ? COINS_CLR_GREEN : COINS_CLR_RED;
    }

    // Row 2: Pos  Avg  Vol-rate  Freq-rate
    StatItem row2[] = {
        //{ "", Market_Fmt(L1.open),  openColor},
        { "", " " + Market_Fmt(L1.low, state->priceDec),   lowColor, MOON_GLYPH   },
        { "", "",               imbColor, FLAG_GLYPH  },
        { "", imbStr,               imbColor   },
        //{ "", chgStr,               (chg >= 0.0) ? COINS_CLR_GREEN : COINS_CLR_RED, FLAG_GLYPH  },
    };

    // Helper: draw a row of stat pairs starting at (startX, y0).
    // Returns the x position after the last pair.
    auto drawStatRow = [&](StatItem* items, int count, int startX, int y0, int y1) -> int {
        int cx = startX;
        const int GAP = 8;
        for (int i = 0; i < count; i++) {
            if (items[i].wIcon) {
                SelectObject(hdc, hFont_Icons);
                SIZE iconSz;
                GetTextExtentPoint32W(hdc, items[i].wIcon, lstrlenW(items[i].wIcon), &iconSz);
                bool isFlagIcon = (wcscmp(items[i].wIcon, FLAG_GLYPH) == 0);
                bool isLocateIcon = (wcscmp(items[i].wIcon, LOCATE_GLYPH) == 0);
                bool isSpeakerIcon = (wcscmp(items[i].wIcon, SPEAKER_GLYPH) == 0);
                bool isMoonIcon = (wcscmp(items[i].wIcon, MOON_GLYPH) == 0);
                RECT ir = { cx, y0, cx + iconSz.cx, y1 };
                if (isFlagIcon) {
                    if (!state->isForex) state->flagRect = ir;
                    SetTextColor(hdc, state->hasAlert ? COINS_CLR_YELLOW : labelColor);
                } else if (isLocateIcon) {
                    state->locateRect = ir;
                    SetTextColor(hdc, state->minimized ? (darkMode ? COINS_CLR_WHITE : COINS_CLR_BLACK) : labelColor);
                } else if (isSpeakerIcon) {
                    state->speakerRect = ir;
                    SetTextColor(hdc, state->ttsOn ? (darkMode ? COINS_CLR_WHITE : COINS_CLR_BLACK) : COINS_CLR_GRAY);
                } else if (isMoonIcon) {
                    state->moonRect = ir;
                    COLORREF moonColor = COINS_CLR_GRAY;
                    if (g_moonMode == MOON_MAX_REBATE_GTC) moonColor = COINS_CLR_WHITE;
                    else if (g_moonMode == MOON_SMART_DAY) moonColor = COINS_CLR_YELLOW;
                    SetTextColor(hdc, moonColor);
                } else {
                    SetTextColor(hdc, labelColor);
                }
                DrawTextW(hdc, items[i].wIcon, -1, &ir, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                cx += iconSz.cx + 2; // small gap after icon
                SelectObject(hdc, hFont11ptbold);
            }

            // label
            if (items[i].label && items[i].label[0] != '\0') {
                std::string labStr = std::string(items[i].label) + " ";
                SIZE lblSz;
                GetTextExtentPoint32A(hdc, labStr.c_str(), (int)labStr.size(), &lblSz);
                SetTextColor(hdc, labelColor);
                RECT lr = { cx, y0, cx + lblSz.cx, y1 };
                DrawTextA(hdc, labStr.c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                cx += lblSz.cx;
            }

            // value
            if (!items[i].value.empty()) {
                SIZE valSz;
                GetTextExtentPoint32A(hdc, items[i].value.c_str(), (int)items[i].value.size(), &valSz);
                SetTextColor(hdc, items[i].color);
                RECT vr = { cx, y0, cx + valSz.cx + 2, y1 };
                DrawTextA(hdc, items[i].value.c_str(), -1, &vr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                cx += valSz.cx + GAP;
            }
        }
        return cx;
    };
    drawStatRow(row1, std::size(row1), STATS_X, 0,    rowH);
    drawStatRow(row2, std::size(row2), STATS_X, rowH, HEADER_H - 1);


    if (lcX < LC_RIGHT) {
        // Draw large last price (vertically centred, full header height)
        SelectObject(hdc, hFont21ptbold.get());
        SetTextColor(hdc, L1.halted || L1.last <= 0.0 ? COINS_CLR_GRAY : textColor);
        RECT lastRc = { lcX, 0, LC_RIGHT, HEADER_H - 7 };
        DrawTextA(hdc, lastStr.c_str(), -1, &lastRc, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

        // Remember this rect so WM_LBUTTONDOWN/WM_SETCURSOR can hit-test clicks
        // on the big last-price display to toggle TTS (same action as the speaker icon).
        state->lastPriceRect = lastRc;

        //{ "D:", bufD,                 dPnlColor  },
        //{ "U:", bufU,                 uPnlColor  },
        // Draw change/pct% in smaller font immediately to below
        SelectObject(hdc, hFont11ptbold.get());

        SetTextColor(hdc, uPnlColor);
        int bufUX = lcX;
        if (bufUX < LC_RIGHT) {
            RECT bufURc = { bufUX, 0, LC_RIGHT, HEADER_H - 3 };
            DrawTextA(hdc, bufU.c_str(), -1, &bufURc, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
        }
        SetTextColor(hdc, dPnlColor);
        int bufDX = lcX;
        if (bufDX < LC_RIGHT) {
            RECT bufDRc = { bufDX, 0, LC_RIGHT - bufUSz.cx - 7, HEADER_H - 3 };
            DrawTextA(hdc, bufD.c_str(), -1, &bufDRc, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
        }
    } else {
        // Nothing drawn this frame, disable the click target so a stale rect
        // from a previous (wider) layout can't be hit-tested.
        SetRectEmpty(&state->lastPriceRect);
    }

    /* ── Bottom separator ──────────────────────────────────────────────────────
    SelectObject(hdc, hFont11ptbold.get());
    HPEN hOldPen = (HPEN)SelectObject(hdc, darkMode ? hBorderPen : hBorderPenLight);
    MoveToEx(hdc, 0, HEADER_H - 1, NULL);
    LineTo(hdc, rc.right, HEADER_H - 1);
    SelectObject(hdc, hOldPen);*/

    // Blit the composed header to the window in a single operation
    BitBlt(hdcOrig, 0, Caption_H(hWnd), rc.right, HEADER_H, hdc, 0, 0, SRCCOPY);

    SelectObject(hdcMem, hbmOld); // deselect; DC/bitmap are cached and reused next paint

    // Custom title bar (icon + title + right-aligned stats)
    Market_PaintCaption(hWnd, hdcOrig, state);

    EndPaint(hWnd, &ps);
}

// ── Market TTS helpers ────────────────────────────────────────────────────────
// Speech goes through the shared SharedTtsEngine (shared.h). This window just
// tracks whether it currently holds a reference to it.
static void Market_SpeakLast(TsState* state) {
    if (!state->ttsOn) return;
    if (state->l1Info.last <= 0.0) return;
    std::string s = std::format("{:.{}f}", state->l1Info.last, state->priceDec);
    if (!state->isForex) {
    size_t dotPos = s.find(".00");
    if (dotPos != std::string::npos) {
        s.erase(dotPos);
    }
    }
    s.erase(std::remove(s.begin(), s.end(), ','), s.end());
    std::replace(s.begin(), s.end(), '.', ',');
    SharedTts().Speak(s);
}

static void Market_Minimize(HWND hWnd, TsState* state) {
    state->minimized = !state->minimized;
    if (!state->symbol.empty()) {
        std::string windowKey = std::format("{}_{}", MARKET_CLASS_NAME, state->symbol);
        RegSetDword(windowKey.c_str(), "Minimized", state->minimized ? 1 : 0);
    }
    if (state->orderBarVisible && state->minimized) {
        Market_Layout_HideBar(hWnd, state);
    }
    RECT windowRect, clientRect; 
    GetClientRect(hWnd, &clientRect);
    GetWindowRect(hWnd, &windowRect);
    MoveWindow(hWnd, windowRect.left, windowRect.top, windowMarketWidth, state->minimized ?     (windowRect.bottom - windowRect.top) - clientRect.bottom + Caption_H(hWnd) + HEADER_H : windowMarketHeight
, TRUE);    state->marketHdrDirty = true;
    Market_Layout(hWnd, state);
}

static void Market_ToggleTTS(HWND hWnd, TsState* state) {
    state->ttsOn = !state->ttsOn;
    if (state->ttsOn) {
        if (!SharedTts().Acquire()) { state->ttsOn = false; return; }
        SetTimer(hWnd, TIMER_MARKET_SPEAKER, 21000, NULL);
        Market_SpeakLast(state);
    } else {
        KillTimer(hWnd, TIMER_MARKET_SPEAKER);
        SharedTts().Release();
    }
    state->marketHdrDirty = true;
}

static void Market_ApplyMoonMode(HWND hWnd, TsState* state) {
    bool newOvernight = (g_moonMode == MOON_SMART_DAY);
    bool barModeChanged = (state->isOvernight != newOvernight);
    state->isOvernight = newOvernight;
    if (state->orderBarVisible && barModeChanged) {
        Market_Layout_HideBar(hWnd, state);
        OrderBar_Show(hWnd, state, state->orderSide);
    }
    state->marketHdrDirty = true;
}

static void Market_ToggleOVN(HWND hWnd, TsState* state) {
    MoonMode_Cycle();
    Market_ApplyMoonMode(hWnd, state);
    SetFocus(hWnd);
}

static COLORREF L2_Mix(COLORREF a, COLORREF b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    return RGB(GetRValue(a) + (int)((GetRValue(b) - GetRValue(a)) * t),
               GetGValue(a) + (int)((GetGValue(b) - GetGValue(a)) * t),
               GetBValue(a) + (int)((GetBValue(b) - GetBValue(a)) * t));
}

using L2PaintFrame = TsState::L2PaintFrame;

static L2PaintFrame Market_BeginL2Paint(const TsState* st) {
    L2PaintFrame f;
    GetClientRect(st->hL2List, &f.cl);
    double sum = 0.0;
    int n = 0;
    for (int i = 0; i < 12; ++i) {
        if (st->l2Size[i] > 0.0) {
            f.maxSize = std::max(f.maxSize, st->l2Size[i]);
            sum += st->l2Size[i];
            ++n;
        }
    }
    f.avg = n ? sum / n : 0.0;
    f.now = GetTickCount64();
    return f;
}

static void Market_PaintL2Row(TsState* st, NMLVCUSTOMDRAW* cd, const L2PaintFrame& frame) {
    const int row = (int)cd->nmcd.dwItemSpec;
    if (row < 0 || row >= 12) return;

    HDC hdc = cd->nmcd.hdc;
    RECT rc = {};
    if (!ListView_GetItemRect(st->hL2List, row, &rc, LVIR_BOUNDS)) return;
    rc.left = 0;
    rc.right = frame.cl.right - 5;
    if (rc.bottom <= rc.top || rc.right <= rc.left) return;

    const bool ask = row < 6;
    const COLORREF accent = ask ? COINS_CLR_RED : COINS_CLR_BLUE;
    const COLORREF bg = darkMode ? DM_BG : GetSysColor(COLOR_WINDOW);

    const double maxSize = frame.maxSize;
    const double avg = frame.avg;
    const double size = st->l2Size[row];
    const bool wall = avg > 0.0 && size >= avg * 1.5;

    float flash = 0.0f;
    ULONGLONG age = frame.now - st->l2TickAt[row];
    if (st->l2TickAt[row] && age < 300)
        flash = 1.0f - (float)age / 300.0f;

    HBRUSH dc = (HBRUSH)GetStockObject(DC_BRUSH);
    SetDCBrushColor(hdc, L2_Mix(bg, accent, 0.30f * flash));
    FillRect(hdc, &rc, dc);

    auto drawDivider = [&]() {
        if (row == 5) {
            RECT line = { rc.left, rc.bottom - 1, rc.right, rc.bottom + 1 };
            SetDCBrushColor(hdc, darkMode ? DM_BORDER : RGB(180, 180, 180));
            FillRect(hdc, &line, dc);
        }
    };

    if (size <= 0.0 || maxSize <= 0.0) {
        drawDivider();
        return;
    }

    float frac = (float)std::sqrt(size / maxSize);
    RECT bar = rc;
    bar.right = bar.left + std::max(2, (int)((rc.right - rc.left) * frac));
    float strength = (darkMode ? 0.42f : 0.50f) + 0.25f * flash;
    SetDCBrushColor(hdc, L2_Mix(bg, accent, strength));
    FillRect(hdc, &bar, dc);

    RECT edge = bar;
    edge.left = std::max(bar.left, bar.right - 2);
    SetDCBrushColor(hdc, accent);
    FillRect(hdc, &edge, dc);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, wall ? ThemeText() : L2_Mix(accent, ThemeText(), 0.25f));
    //SelectObject(hdc, best ? hFont12ptbold.get() : hFont11ptbold.get());
    SelectObject(hdc, hFont11pt.get());

    std::string sz = Market_FmtSz(st, size), px = Market_Fmt(st->l2Price[row], st->priceDec);
    RECT tl = rc; tl.right -= 80;
    RECT tr = rc; tr.right -= 10;
    DrawTextA(hdc, sz.c_str(), -1, &tl, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextA(hdc, px.c_str(), -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    drawDivider();
}

static void Market_PaintL2Pressure(TsState* st, HDC hdc, const RECT& cl) {
    double askTot = 0.0, bidTot = 0.0;
    for (int i = 0; i < 12; ++i)
        (i < 6 ? askTot : bidTot) += st->l2Size[i];

    int bottom = cl.bottom;

    RECT strip = { cl.right - 4, 0, cl.right, bottom };
    HBRUSH dc = (HBRUSH)GetStockObject(DC_BRUSH);
    double total = askTot + bidTot;
    if (total <= 0.0) {
        SetDCBrushColor(hdc, darkMode ? DM_BG2 : RGB(230, 230, 230));
        FillRect(hdc, &strip, dc);
        return;
    }
    int split = (int)(bottom * (askTot / total));
    RECT top = strip; top.bottom = split;
    RECT bot = strip; bot.top = split;
    const COLORREF bg = darkMode ? DM_BG : GetSysColor(COLOR_WINDOW);
    SetDCBrushColor(hdc, L2_Mix(bg, COINS_CLR_RED, 0.50f)); FillRect(hdc, &top, dc);
    SetDCBrushColor(hdc, L2_Mix(bg, COINS_CLR_BLUE, 0.50f)); FillRect(hdc, &bot, dc);
}

// ── Window procedure ──────────────────────────────────────────────────────────
static void Market_OnConnectionChanged(HWND hWnd, TsState* state) {
    if (api().isMarketDataConnected() && api().isTradingConnected()) {
        api().setMarketWindow(hWnd, state->conId, state->symbol);
        Market_SyncOrderRows(hWnd, state);
    } else {
        if (state->hTsList)     ListView_DeleteAllItems(state->hTsList);
        if (state->hTsListF100) ListView_DeleteAllItems(state->hTsListF100);
        if (state->hTsListF1000) ListView_DeleteAllItems(state->hTsListF1000);
        if (state->hL2List) {
            std::fill(std::begin(state->l2Size), std::end(state->l2Size), 0.0);
            std::fill(std::begin(state->l2Price), std::end(state->l2Price), 0.0);
            std::fill(std::begin(state->l2TickAt), std::end(state->l2TickAt), 0);
            InvalidateRect(state->hL2List, NULL, FALSE);
        }
        if (state->hExecList)    ListView_DeleteAllItems(state->hExecList);
        // Editable-orders panel is stale without a live connection, drop it.
        for (auto& row : state->orderRows) Market_DestroyOrderRow(row);
        state->orderRows.clear();
        state->openOrdersSummary.clear();
        state->execSignature.clear();
        Market_Layout(hWnd, state);
        state->l1Info = TradingAPI::L1Book{};
        state->volRate.clear();      // stale on disconnect, avoid a phantom ratio off a frozen history
        RECT hdrRc; GetClientRect(hWnd, &hdrRc); hdrRc.bottom = Caption_H(hWnd) + HEADER_H;
        InvalidateRect(hWnd, &hdrRc, FALSE);
    }
}

static void Market_OnQuote(TsState* state) {
    if (!state || !state->conId) return;
    auto quote = api().quote(state->conId);
    if (!quote) return;

    const auto& fresh = *quote;
    if (fresh.last      > 0.0) state->l1Info.last      = fresh.last;
    if (fresh.last      > 0.0) state->sparkline.AddPrice(state->l1Info.last);
    if (fresh.open      > 0.0) state->l1Info.open      = fresh.open;
    if (fresh.prevClose > 0.0) state->l1Info.prevClose = fresh.prevClose;
    if (fresh.high      > 0.0) state->l1Info.high      = fresh.high;
    if (fresh.low       > 0.0) state->l1Info.low       = fresh.low;
    state->l1Info.bid     = fresh.bid;
    state->l1Info.ask     = fresh.ask;
    state->l1Info.bidSize          = fresh.bidSize;
    state->l1Info.askSize          = fresh.askSize;
    state->l1Info.auctionImbalance = fresh.auctionImbalance;
    if (fresh.vwap      > 0.0) state->l1Info.vwap      = fresh.vwap;
    state->marketHdrDirty = true;
}

static void Market_OnPnl(TsState* state) {
    if (!state || !state->conId) return;
    auto pos = api().positions();
    auto it = pos->find(state->conId);
    if (it != pos->end()) {
        state->position      = it->second.shares;
        state->avgPrice      = it->second.avgCost;
        state->exchange      = it->second.exchange;
        state->dailyPnL      = it->second.pnlSingle.dailyPnL;
        state->unrealizedPnL = it->second.pnlSingle.unrealizedPnL;
    }

    std::string titlebar = state->symbol + " " + (state->conId == FX_CONID ? "" : Market_FmtQty(state->position) + " @ " + Market_Fmt(state->avgPrice, state->priceDec));
    if (state->titlebar != titlebar) {
        state->titlebar = titlebar;
        SetWindowTextA(state->hWnd, state->titlebar.c_str());
    }
    state->marketHdrDirty = true;
}

static void Market_OnTicks(TsState* state, std::span<const Tick> ticks) {
    if (!state || ticks.empty()) return;
    const ULONGLONG now = GetTickCount64();
    const double eps = (state->isForex ? FX_TICK : 0.01) * 0.25;
    bool anyL2Match = false;
    bool anyInserted = false;
    for (const Tick& tick : ticks) {
        if (tick.price > 0.0 && state->hL2List) {
            for (int i = 0; i < 12; ++i) {
                if (state->l2Price[i] > 0.0 && std::fabs(state->l2Price[i] - tick.price) <= eps) {
                    state->l2TickAt[i] = now;
                    anyL2Match = true;
                }
            }
        }

        COLORREF side = ThemeText();
        if (state->l1Info.ask > 0 && state->l1Info.bid > 0 && state->l1Info.last > 0) {
            if      (std::fabs(tick.price - state->l1Info.bid) <= eps) side = COINS_CLR_RED;
            else if (std::fabs(tick.price - state->l1Info.ask) <= eps) side = COINS_CLR_GREEN;
            else if (tick.price <  state->l1Info.bid - eps)            side = COINS_CLR_RED_DARK;
            else if (tick.price >  state->l1Info.ask + eps)            side = COINS_CLR_GREEN_DARK;
            else if (tick.price <  state->l1Info.last - eps)           side = COINS_CLR_RED_DARK2;
            else if (tick.price >  state->l1Info.last + eps)           side = COINS_CLR_GREEN_DARK2;
        }
        state->lastTimeSec = TimeToSeconds(tick.time);
        std::string timeStr = tick.time.substr(0, 5);
        std::string priceStr = FormatFixed(tick.price, state->priceDec);
        std::string sizeStr = FormatFixed(tick.size, 0);
        if (tick.size >= 1.0)    { TimeSales_InsertTick(state->hTsList, "", side, priceStr, sizeStr, state->lastTimeSec); anyInserted = true; }
        if (tick.size >= 100.0)  { TimeSales_InsertTick(state->hTsListF100, timeStr, side, priceStr, sizeStr, state->lastTimeSec); anyInserted = true; }
        if (tick.size >= 1000.0) { TimeSales_InsertTick(state->hTsListF1000, timeStr, side, priceStr, sizeStr, state->lastTimeSec); anyInserted = true; }

        state->volRate.add(now, tick.size);
        state->marketHdrDirty = true;
    }
    if (anyL2Match)
        InvalidateRect(state->hL2List, NULL, FALSE);
    if (anyInserted)
        Market_TrimTimeSalesLists(state);
}

LRESULT CALLBACK WndProcMarket(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    TsState* state = nullptr;
    if (message != WM_CREATE) {
        auto it = marketStates.find(hWnd);
        if (it != marketStates.end()) state = it->second;
    }

    switch (message) {
    case WM_CREATE: {
        HINSTANCE hInst = ((LPCREATESTRUCT)lParam)->hInstance;
        TradingAPI::MarketInitData* data = (TradingAPI::MarketInitData*)(((LPCREATESTRUCT)lParam)->lpCreateParams);
        SetWindowLongPtr(hWnd, GWLP_USERDATA, (LONG_PTR)data);
        state = new TsState();
        state->hWnd = hWnd;
        if (data) {
            state->symbol = data->symbol;
            state->conId  = data->conId;
            state->isForex  = IsForexConId(state->conId);
            state->priceDec = PriceDecimals(state->conId);
            Settings_Market_SaveOpenDate(data->winKey);
            Settings_Market_SetOpenedLast(data->winKey);

            std::string alertUp, alertDown;
            state->hasAlert = Settings_Alerts_Load(state->symbol, state->conId, alertUp, alertDown);
        }
        marketStates[hWnd] = state;

        Caption_UpdateMargins(hWnd);
        SetWindowPos(hWnd, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

        // ── Lists ─────────────────────────────────────────────────────────────
        state->hExecList    = Market_CreateExecList(hWnd, hInst);
        state->hL2List      = Market_CreateL2List(hWnd, hInst);
        state->hTsList      = TimeSales_CreateListView(hWnd, ID_MARKET_TIMESALES_LIST_F0001, hInst);
        state->hTsListF100  = TimeSales_CreateListView(hWnd, ID_MARKET_TIMESALES_LIST_F0100, hInst);
        state->hTsListF1000 = TimeSales_CreateListView(hWnd, ID_MARKET_TIMESALES_LIST_F1000, hInst);
        SetWindowSubclass(state->hTsList,      ListViewForwardKey_SubclassProc, 10, 0);
        SetWindowSubclass(state->hTsListF100,  ListViewForwardKey_SubclassProc, 11, 0);
        SetWindowSubclass(state->hTsListF1000, ListViewForwardKey_SubclassProc, 12, 0);
        SetWindowSubclass(state->hL2List,      ListViewForwardKey_SubclassProc, 13, 0);
        SetWindowSubclass(state->hExecList,    ListViewForwardKey_SubclassProc, 14, 0);

        SendMessage(state->hTsList,      WM_SETFONT, (WPARAM)hFont11pt.get(), TRUE);
        SendMessage(state->hTsListF100,  WM_SETFONT, (WPARAM)hFont11pt.get(), TRUE);
        SendMessage(state->hTsListF1000, WM_SETFONT, (WPARAM)hFont11pt.get(), TRUE);
        SendMessage(state->hL2List,      WM_SETFONT, (WPARAM)hFont11pt.get(), TRUE);
        SendMessage(state->hExecList,    WM_SETFONT, (WPARAM)hFont12pt.get(), TRUE);

        ShowWindow(state->hTsList, SW_SHOW);
        ShowWindow(state->hL2List, SW_SHOW);
        ShowWindow(state->hExecList, SW_SHOW);

        // ── Order entry bar (hidden until Ctrl key pressed) ───────────────────
        state->hOrderLabel = Ctl(hWnd, "STATIC", "BUY",
            WS_CHILD | SS_CENTER | SS_CENTERIMAGE,
            0, 0, 42, 26, 0, hFont16ptbold.get());

        state->hOrderPrice = Ctl(hWnd, "EDIT", "0.00",
            WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
            0, 0, 10, 10, 0, hFont16ptbold.get());
        SetWindowSubclass(state->hOrderPrice,       Market_EditSubclassProc, MEDIT_PRICE, 0);

        state->hOrderQty = Ctl(hWnd, "EDIT", "1",
            WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
            0, 0, 10, 10, 0, hFont16ptbold.get());
        SetWindowSubclass(state->hOrderQty,         Market_EditSubclassProc, MEDIT_QTY,   0);

        state->hOrderStopPrice = Ctl(hWnd, "EDIT", "0.00",
            WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
            0, 0, 10, 10, 0, hFont16ptbold.get());
        SetWindowSubclass(state->hOrderStopPrice,   Market_EditSubclassProc, MEDIT_PRICE, 0);

        state->hOrderProfitPrice = Ctl(hWnd, "EDIT", "0.00",
            WS_CHILD | WS_CLIPSIBLINGS | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER | ES_MULTILINE,
            0, 0, 10, 10, 0, hFont16ptbold.get());
        SetWindowSubclass(state->hOrderProfitPrice, Market_EditSubclassProc, MEDIT_PRICE, 0);

        // ── Hint overlay labels ─────────────────────────────────────────────
        // Created AFTER the edits above, so they sit on top in z-order.
        // WS_EX_TRANSPARENT means they never erase their own background, the
        // edit's own painted content (color, caret, selection highlight)
        // shows through underneath the label text. Combined with
        // WS_CLIPSIBLINGS on the edits above, the edit's own repaints never
        // draw over the area a label occupies, so a label is never hidden.
        auto makeHintLabel = [&](UINT align) -> HWND {
            return Ctl(hWnd, "STATIC", "",
                WS_CHILD | align | SS_NOPREFIX,
                0, 0, 10, 10, 0, hFont11ptbold.get(), WS_EX_TRANSPARENT);
        };
        state->hProfitLossPercentLabel = makeHintLabel(SS_LEFT);
        state->hProfitLossValueLabel = makeHintLabel(SS_RIGHT);
        state->hRRLabel   = makeHintLabel(SS_LEFT);
        state->hOptStopTarget   = makeHintLabel(SS_LEFT);
        state->hOptProfitTarget   = makeHintLabel(SS_RIGHT);
        state->hOptQtyLabel = makeHintLabel(SS_LEFT);
        state->hOptStopLabel = makeHintLabel(SS_RIGHT);
        state->hTotalLabel  = makeHintLabel(SS_RIGHT);
        state->hTotalQtyLabel = makeHintLabel(SS_RIGHT);

        // Restore global moon mode & per-window minimized state
        state->isOvernight = (g_moonMode == MOON_SMART_DAY);
        if (!state->symbol.empty()) {
            std::string windowKey = std::format("{}_{}", MARKET_CLASS_NAME, state->symbol);
            if (RegGetDword(windowKey.c_str(), "Minimized", 0)) {
                state->minimized = false;
                Market_Minimize(hWnd, state);
            }
        }

        state->connectionToken = api().model().onTopic(Topic::Connection, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_OnConnectionChanged(hWnd, it->second);
        });
        state->alertsToken = api().model().onTopic(Topic::Alerts, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it == marketStates.end() || !it->second || it->second->symbol.empty()) return;
            std::string alertUp, alertDown;
            it->second->hasAlert = Settings_Alerts_Load(
                it->second->symbol, it->second->conId, alertUp, alertDown);
            it->second->marketHdrDirty = true;
        });
        state->ttsVoiceToken = api().model().onTopic(Topic::TtsVoice, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it == marketStates.end() || !it->second) return;
            SharedTts().ReapplySavedVoice();
            if (it->second->ttsOn) Market_SpeakLast(it->second);
        });
        state->moonModeToken = api().model().onTopic(Topic::MoonMode, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it == marketStates.end() || !it->second) return;
            Market_ApplyMoonMode(hWnd, it->second);
        });
        state->executionsToken = api().model().onTopic(Topic::Executions, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_RefreshExec(hWnd, it->second);
        });
        state->quoteToken = api().model().onQuote(state->conId, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_OnQuote(it->second);
        });
        state->pnlToken = api().model().onPnl(state->conId, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_OnPnl(it->second);
        });
        state->ordersToken = api().model().onOrdersFor(state->conId, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_SyncOrderRows(hWnd, it->second);
        });
        state->ticksToken = api().model().onTicks(state->conId, [hWnd](std::span<const Tick> ticks) {
            auto it = marketStates.find(hWnd);
            if (it != marketStates.end())
                Market_OnTicks(it->second, ticks);
        });
        state->bookToken = api().model().onBook(state->conId, [hWnd] {
            auto it = marketStates.find(hWnd);
            if (it == marketStates.end()) return;
            const auto book = api().book(it->second->conId);
            if (book)
                Market_OnBook(it->second, *book);
        });
        api().setMarketWindow(hWnd, state->conId, state->symbol);
        SetTimer(hWnd, TIMER_MARKET_PAINT, MARKET_PAINT_TIMER_MS, NULL);
        SetTimer(hWnd, TIMER_MARKET_VOLDECAY, 1000, NULL);
        state->sparkline.Attach(SparkHistoryStore::Acquire(state->conId));
        Market_OnQuote(state);
        Market_OnPnl(state);
        // Seed the editable-orders panel
        Market_SyncOrderRows(hWnd, state);
        UpdateMarketRegistry();
        Market_Layout(hWnd, state);
        break;
    }
    case WM_NCRBUTTONUP: {
        if (state && wParam == HTCAPTION) {
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hWnd, &pt);
            const UINT dpi = GetDpiForWindow(hWnd);
            const int capH = Caption_H(hWnd);
            RECT iconRc = Caption_IconRect(hWnd, capH);
            const int pad = MulDiv(4, dpi, 96);
            iconRc.left = std::max<LONG>(0, iconRc.left - pad);
            iconRc.top = 0;
            iconRc.right += pad;
            iconRc.bottom = capH;
            if (PtInRect(&iconRc, pt)) {
                const std::string currentSymbol = state->symbol;
                RecentMarketEntry entry;
                if (Market_ShowRecentMenu(hWnd, entry)) {
                    if (!IsWindow(hWnd) || entry.symbol == currentSymbol)
                        return 0;

                    for (const auto& [h, st] : marketStates) {
                        if (st && st->symbol == entry.symbol) {
                            StartMarket(entry.symbol, entry.conId);
                            return 0;
                        }
                    }

                    DestroyWindow(hWnd); // synchronous -- sets OpenedLast and saves this window's position
                    StartMarket(entry.symbol, entry.conId);
                }
                return 0;
            }
        }
        break;
    }

    case WM_NCCALCSIZE:
    case WM_NCHITTEST:
    case WM_NCMOUSEMOVE:
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONUP:
    case WM_NCMOUSELEAVE:
    case WM_ERASEBKGND: {
        LRESULT result = 0;
        if (Caption_HandleNcMessages(hWnd, message, wParam, lParam, result)) return result;
        break;
    }

    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_MINIMIZE) {
            ShowWindow(hWnd, SW_HIDE);
            return 0;
        }
        break;

    case WM_SIZE:
        Caption_UpdateMargins(hWnd);
        break;

    case WM_PAINT:
        if (state) Market_PaintHeader(hWnd, state);
        else { PAINTSTRUCT ps; BeginPaint(hWnd, &ps); EndPaint(hWnd, &ps); }
        return 0;

    // Push this window's symbol to every other TWS-linked window/app whenever
    // this Market window becomes the active one (mirrors the same call made
    // on row selection in the Diamonds list, see WM_NOTIFY/LVN_ITEMCHANGED there).
    case WM_ACTIVATE:
        if (state && LOWORD(wParam) != WA_INACTIVE && state->conId != 0) {
            api().updateDisplayGroup(state->conId);
            PostMessage(hWnd, WM_ACTIVATE_ORDER_ROW, 0, 0);
        }
        break;

    case WM_ACTIVATE_ORDER_ROW:
        if (state && state->conId != 0) {
            Market_Focus_OrderRow(state);
        }
        break;
            
    case WM_KEYDOWN: {
        if (!lockHotkeys && state && state->minimized && wParam == 'M') {
            Market_Minimize(hWnd, state);
            return 0;
        }
        if (lockHotkeys || !state || state->minimized) break;
        if (wParam == 'X') {
            if (!state->isForex) Fundamentals_Analyze(hWnd, state->symbol);
            return 0;
        }
        if (wParam == 'E') {
            HWND hAlert = FindWindowA(ALERT_NOTIFY_CLASS_NAME, NULL);
            if (hAlert && IsWindow(hAlert))
                PostMessage(hAlert, WM_COMMAND, ID_ALERT_EDIT_BTN, 0);
            return 0;
        }
        if (wParam == 'A') {
            if (!state->isForex) StartAlertEditor(state->symbol, state->conId, state->l1Info.last);
            return 0;
        }
        if (wParam == 'N') {
            Market_ToggleOVN(hWnd, state);
            return 0;
        }
        if (wParam == 'M') {
            Market_Minimize(hWnd, state);
            return 0;
        }
        if (wParam == 'S') {
            Market_ToggleTTS(hWnd, state);
            return 0;
        }
        if (wParam == 'Z') {
            if (state->orderBarVisible && !state->compactBar()) {
                std::string zero = std::format("{:.{}f}", 0.0, state->priceDec);
                auto setZero = [&](HWND hEdit) {
                    if (!hEdit) return;
                    SetWindowTextA(hEdit, zero.c_str());
                    if (GetFocus() == hEdit) {
                        int len = GetWindowTextLengthA(hEdit);
                        SendMessageA(hEdit, EM_SETSEL, len, len);
                    }
                };
                setZero(state->hOrderStopPrice);
                setZero(state->hOrderProfitPrice);
                Market_UpdateOrderRiskLabel(state);
                Market_RedrawHintsFor(state, state->hOrderStopPrice);
                Market_RedrawHintsFor(state, state->hOrderProfitPrice);
                if (state->hOrderStopPrice)   InvalidateRect(state->hOrderStopPrice, NULL, TRUE);
                if (state->hOrderProfitPrice) InvalidateRect(state->hOrderProfitPrice, NULL, TRUE);
            }
            return 0;
        }
        if (wParam == 'Q') {
            if (state->orderBarVisible && state->hOrderQty) {
                double price = EditNum(state->hOrderPrice);
                const bool stopVisible = state->hOrderStopPrice && IsWindowVisible(state->hOrderStopPrice);
                double stopDist = stopVisible ? EditNum(state->hOrderStopPrice)
                                              : (state->isForex ? FX_DEFAULT_STOP : stopGateway);
                double calcPrice = (stopVisible || price > 0.0) ? price : state->l1Info.last;
                if (auto optQty = Market_CalcOptQty(state, calcPrice, stopDist); optQty && *optQty > 0) {
                    int signedQty = (state->orderSide == "BUY" ? 1 : -1) * (*optQty);
                    SetWindowTextA(state->hOrderQty, std::format("{:+}", signedQty).c_str());
                    if (GetFocus() == state->hOrderQty) {
                        int len = GetWindowTextLengthA(state->hOrderQty);
                        SendMessageA(state->hOrderQty, EM_SETSEL, len, len);
                    }
                    Market_UpdateOrderRiskLabel(state);
                    Market_RedrawHintsFor(state, state->hOrderQty);
                    InvalidateRect(state->hOrderQty, NULL, TRUE);
                }
            }
            return 0;
        }
        if (wParam == VK_TAB) {
            PostMessage(hWnd, WM_ACTIVATE_ORDER_ROW, 0, 0);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            if (state) {
                // Only Shift+ESC cancels all orders for this symbol.
                // Plain ESC only acts on an order row via Market_EditSubclassProc.
                if (GetKeyState(VK_SHIFT) & 0x8000)
                    api().cancelOrders(state->conId);
            }
            return 0;
        }
        if (wParam == VK_CONTROL) { // intentionally flashing on repeated hits
            bool isRight = (lParam & (1 << 24)) != 0;
            Market_HandleCtrlOrderBar(hWnd, state, isRight);
        }
        break;
    }

    case WM_COMMAND: {
        // Order-bar edits have no control ID (created with a NULL HMENU), so
        // identify them by HWND (lParam) instead of LOWORD(wParam).
        if (state && HIWORD(wParam) == EN_CHANGE) {
            HWND hCtrl = (HWND)lParam;
            if (hCtrl == state->hOrderPrice || hCtrl == state->hOrderQty || hCtrl == state->hOrderStopPrice || hCtrl == state->hOrderProfitPrice)
                Market_UpdateOrderRiskLabel(state);
            for (auto& row : state->orderRows) {
                if (hCtrl == row.hPriceEdit || hCtrl == row.hQtyEdit) {
                    Market_UpdateOrderRowTotalLabel(row);
                    break;
                }
            }
        }
        break;
    }

    // Paint order-bar edit backgrounds by orderSide.
    // Price: BUY = dark green, SELL = dark red
    // Stop: BUY = dark red, SELL = dark green
    // Profit: BUY = dark red, SELL = dark green
    // Qty (and anything else) falls through to the default dark/light handling.
    case WM_CTLCOLOREDIT: {
        if (state) {
            HWND hCtrl = (HWND)lParam;
            HDC hdc = (HDC)wParam;
            bool isBuy = (state->orderSide == "BUY");

            if (hCtrl == state->hOrderPrice) {
                SetTextColor(hdc, DM_TEXT);
                SetBkColor(hdc, isBuy ? COINS_BG_DARK_GREEN : COINS_BG_DARK_RED);
                return (LRESULT)(isBuy ? hBrushDarkGreen.get() : hBrushDarkRed.get());
            }
            if (hCtrl == state->hOrderStopPrice || hCtrl == state->hOrderProfitPrice) {
                SetTextColor(hdc, DM_TEXT);
                SetBkColor(hdc, isBuy ? COINS_BG_DARK_RED : COINS_BG_DARK_GREEN);
                return (LRESULT)(isBuy ? hBrushDarkRed.get() : hBrushDarkGreen.get());
            }
            for (auto& row : state->orderRows) {
                if (hCtrl == row.hPriceEdit) {
                    bool rowIsBuy = (row.action == "BUY");
                    SetTextColor(hdc, DM_TEXT);
                    SetBkColor(hdc, rowIsBuy ? COINS_BG_DARK_GREEN : COINS_BG_DARK_RED);
                    return (LRESULT)(rowIsBuy ? hBrushDarkGreen.get() : hBrushDarkRed.get());
                }
            }
        }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        if (state) {
            HWND hCtrl = (HWND)lParam;
            HDC hdc = (HDC)wParam;
            COLORREF clr = ThemeText();
            bool transparent = false;

            if (hCtrl == state->hProfitLossPercentLabel || hCtrl == state->hProfitLossValueLabel || hCtrl == state->hOptStopTarget || hCtrl == state->hOptProfitTarget) {
                clr = COINS_CLR_ORANGE;
                transparent = true;
            } else if (hCtrl == state->hRRLabel) {
                clr = state->rrColor;
                transparent = true;
            } else if (hCtrl == state->hOptQtyLabel) {
                clr = state->optQtyColor;
                transparent = true;
            } else if (hCtrl == state->hOptStopLabel) {
                clr = state->optStopColor;
                transparent = true;
            } else if (hCtrl == state->hOrderLabel || hCtrl == state->hTotalQtyLabel || hCtrl == state->hTotalLabel) {
                clr = state->orderSide == "BUY" ? COINS_CLR_GREEN : COINS_CLR_RED;
                transparent = hCtrl != state->hOrderLabel;
            } else {
                bool matchedRow = false;
                for (auto& row : state->orderRows) {
                    if (hCtrl == row.hTotalLabel || hCtrl == row.hQtyTifLabel) {
                        clr = (row.action == "BUY") ? COINS_CLR_GREEN : COINS_CLR_RED;
                        transparent = true; matchedRow = true;
                        break;
                    }
                }
                if (!matchedRow) break;
            }

            SetTextColor(hdc, clr);
            if (transparent) {
                SetBkMode(hdc, TRANSPARENT);
                return (LRESULT)GetStockObject(NULL_BRUSH); // no fill = truly transparent
            }
            SetBkColor(hdc, darkMode ? DM_BG : GetSysColor(COLOR_BTNFACE));
            return (LRESULT)ThemeBrush();
        }
        break;
    }

    case WM_TIMER:
        if (wParam == TIMER_MARKET_SPEAKER && state && state->ttsOn) {
            Market_SpeakLast(state);
        }
        if (wParam == TIMER_MARKET_PAINT) {
            if (state && state->orderBarVisible && state->marketHdrDirty)
                Market_UpdateOrderRiskLabel(state);
            if (state && state->marketHdrDirty) {
                RECT hdrRc; GetClientRect(hWnd, &hdrRc); hdrRc.bottom = Caption_H(hWnd) + HEADER_H;
                InvalidateRect(hWnd, &hdrRc, FALSE);
                state->marketHdrDirty = false;
            }
            if (state && state->hL2List) {
                ULONGLONG now = GetTickCount64();
                for (int i = 0; i < 12; ++i) {
                    if (state->l2TickAt[i] && now - state->l2TickAt[i] < 320) {
                        InvalidateRect(state->hL2List, NULL, FALSE);
                        break;
                    }
                }
            }
        }
        if (wParam == TIMER_MARKET_VOLDECAY && state)
            state->marketHdrDirty = true;
        break;

    case WM_NOTIFY: {
        NMHDR* hdr = (NMHDR*)lParam;
        
        if (hdr->code == NM_DBLCLK) {
            if (state)
                Settings_Market_SetOpenedLast(std::string(MARKET_CLASS_NAME) + "_" + state->symbol);
        }

        if (hdr->code != NM_CUSTOMDRAW) break;

        if (hdr->idFrom == ID_MARKET_TIMESALES_LIST_F0001 || hdr->idFrom == ID_MARKET_TIMESALES_LIST_F0100 || hdr->idFrom == ID_MARKET_TIMESALES_LIST_F1000) {
            NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)lParam;
            switch (cd->nmcd.dwDrawStage) {
                case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
                case CDDS_PREPAINT:     return CDRF_NOTIFYITEMDRAW;
                case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
                    cd->nmcd.uItemState &= ~CDIS_SELECTED;
                    if (darkMode)
                        cd->clrTextBk = RowBg(cd->nmcd.dwItemSpec);
                    LPARAM itemParam = cd->nmcd.lItemlParam;
                    COLORREF rowColor = static_cast<COLORREF>(itemParam & 0xFFFFFFFF);
                    int tickTimeSec = static_cast<int>(itemParam >> 32);
                    if (state && cd->iSubItem == 0) {
                        int diff = state->lastTimeSec - tickTimeSec;
                        if (diff < 0) diff += 86400;
                        bool isMatch = (diff >= 0 && diff <= 1);
                        if (isMatch) {
                            cd->clrText = ThemeText();
                        } else {
                            cd->clrText = COINS_CLR_GRAY;
                        }
                    }
                    else if (rowColor && cd->iSubItem != 0)
                        cd->clrText = rowColor;
                    else
                        cd->clrText = ThemeText();
                    return CDRF_DODEFAULT;
            }
            break;
        }

        if (hdr->idFrom == ID_MARKET_L2_LIST) {
            NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)lParam;
            switch (cd->nmcd.dwDrawStage) {
                case CDDS_PREPAINT:
                    if (state) state->l2PaintFrame = Market_BeginL2Paint(state);
                    return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
                case CDDS_ITEMPREPAINT:
                    if (state) Market_PaintL2Row(state, cd, state->l2PaintFrame);
                    return CDRF_SKIPDEFAULT;
                case CDDS_POSTPAINT:
                    if (state) Market_PaintL2Pressure(state, cd->nmcd.hdc, state->l2PaintFrame.cl);
                    return CDRF_DODEFAULT;
            }
            break;
        }

        if (hdr->idFrom == ID_MARKET_EXEC_LIST) {
            NMLVCUSTOMDRAW* cd = (NMLVCUSTOMDRAW*)lParam;
            switch (cd->nmcd.dwDrawStage) {
                case CDDS_PREPAINT:     return CDRF_NOTIFYITEMDRAW;
                case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
                case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
                    // lParam: 1=BUY execution, 2=SELL execution,
                    // 3=BUY open order (bold), 4=SELL open order (bold).
                    LPARAM side = cd->nmcd.lItemlParam;
                    bool isOpenOrder = (side == 3 || side == 4);
                    bool isBuy       = (side == 1 || side == 3);
                    COLORREF clr = isBuy ? COINS_CLR_BLUE : COINS_CLR_RED;
                    COLORREF bg  = darkMode
                        ? RowBg(cd->nmcd.dwItemSpec)
                        : (cd->nmcd.dwItemSpec % 2 == 0 ? COINS_CLR_GRAY : COINS_CLR_WHITE);
                    cd->nmcd.uItemState &= ~CDIS_SELECTED;
                    cd->clrTextBk = bg;
                    cd->clrText   = clr;
                    if (isOpenOrder) {
                        SelectObject(cd->nmcd.hdc, hFont12ptbold.get());
                        return CDRF_NEWFONT;
                    }
                    return CDRF_DODEFAULT;
                }
            }
            break;
        }
        break;
    }

    case WM_THEMECHANGED:
        if (state && state->caption.theme) {
            CloseThemeData(state->caption.theme);
            state->caption.theme = NULL;
        }
        if (state) state->marketHdrDirty = true;
        break;

    case WM_SETCURSOR: {
        if (state && LOWORD(lParam) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hWnd, &pt);
            int hit = HitTestSplitter(hWnd, state, pt.x, pt.y);
            pt.y -= Caption_H(hWnd);   // header rects are stored header-local
            if (hit == 1 || hit == 2) { SetCursor(LoadCursor(NULL, IDC_SIZENS)); return TRUE; }
            if (PtInRect(&state->lastPriceRect, pt) || PtInRect(&state->flagRect, pt) || PtInRect(&state->locateRect, pt) || PtInRect(&state->speakerRect, pt) || PtInRect(&state->moonRect, pt)) {
                SetCursor(LoadCursor(NULL, IDC_HAND));
                return TRUE;
            }
        }
        break;
    }

    case WM_LBUTTONDOWN: {
        if (state) {
            int x = (short)LOWORD(lParam);
            int y = (short)HIWORD(lParam);
            state->dragMode = HitTestSplitter(hWnd, state, x, y);
            if (state->dragMode != 0) {
                SetCapture(hWnd);
            } else {
                POINT pt = { x, y - Caption_H(hWnd) };   // header rects are header-local
                if (PtInRect(&state->lastPriceRect, pt) || PtInRect(&state->speakerRect, pt)) {
                    Market_ToggleTTS(hWnd, state);
                } else if (PtInRect(&state->flagRect, pt)) {
                    StartAlertEditor(state->symbol, state->conId, state->l1Info.last);
                } else if (PtInRect(&state->locateRect, pt)) {
                    Market_Minimize(hWnd, state);
                } else if (PtInRect(&state->moonRect, pt)) {
                    Market_ToggleOVN(hWnd, state);
                }
            }
        }
        break;
    }

    case WM_MOUSEMOVE: {
        if (state && state->dragMode != 0) {
            const int capH  = Caption_H(hWnd);
            const int barH  = Market_OrderBarH(state);
            const int bodyH = Market_BodyH(hWnd, state);
            int y = (short)HIWORD(lParam) - capH - HEADER_H - barH;

            auto toFraction = [&](int yPos) -> float {
                float f = (bodyH > 0) ? (float)yPos / (float)bodyH : 0.5f;
                return std::max(0.1f, std::min(0.9f, f));
            };

            if (state->dragMode == 1)
                state->splitY     = toFraction(y - Market_OrdersPanelH(state) / 2);
            else if (state->dragMode == 2)
                state->splitYExec = toFraction(y);

            Market_Layout(hWnd, state, false);
            RECT bodyRc;
            GetClientRect(hWnd, &bodyRc);
            bodyRc.top = Caption_H(hWnd) + HEADER_H + barH;
            InvalidateRect(hWnd, &bodyRc, FALSE);
        }
        break;
    }

    case WM_CAPTURECHANGED:
        if (state) state->dragMode = 0;
        break;

    case WM_LBUTTONUP: {
        if (state && state->dragMode != 0) {
            state->dragMode = 0;
            ReleaseCapture();
        }
        break;
    }

    case WM_DESTROY:
        KillTimer(hWnd, TIMER_MARKET_PAINT);
        KillTimer(hWnd, TIMER_MARKET_VOLDECAY);
        if (state) {
            state->connectionToken.reset();
            state->alertsToken.reset();
            state->ttsVoiceToken.reset();
            state->moonModeToken.reset();
            state->executionsToken.reset();
            state->quoteToken.reset();
            state->pnlToken.reset();
            state->ordersToken.reset();
            state->ticksToken.reset();
            state->bookToken.reset();
        }
        api().unsetMarketWindow(hWnd);
        if (state) {
            if (state->ttsOn) {
                KillTimer(hWnd, TIMER_MARKET_SPEAKER);
                SharedTts().Release();
                state->ttsOn = false;
            }
            state->hdcHeaderMem.reset();
            state->hbmHeader.reset();
            state->caption.Free(true);
            // Row controls are children of hWnd, DestroyWindow(hWnd) tears them
            // down (and unsubclasses them via their own WM_NCDESTROY) automatically.
            state->orderRows.clear();
            // This slot is now free -- point OpenedLast at it so the next
            // market window opened reuses this position (see StartMarket).
            if (!appShuttingDown && !state->symbol.empty())
                Settings_Market_SetOpenedLast(std::string(MARKET_CLASS_NAME) + "_" + state->symbol);
            delete state;
            marketStates.erase(hWnd);
        }
        if (!appShuttingDown)
            UpdateMarketRegistry();
        break;
    }
    return HandleCommonMessages(hWnd, message, wParam, lParam);   
}