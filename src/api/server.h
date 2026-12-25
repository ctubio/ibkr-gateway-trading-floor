#pragma once

// ─── Lightweight HTTP API Server ─────────────────────────────────────────────
//
//  Serves endpoints over a background thread using raw Winsock (no extra libs):
//
//    GET  /balance            → JSON object with account number, PnL, and summary map
//    GET  /positions          → JSON array of all positions from api().positions()
//    GET  /position/{SYMBOL}  → JSON object for the single position matching SYMBOL
//    GET  /today              → Plain-text market news for today (TraderTV watchlist)
//    GET  /week               → Plain-text market news for today + 4 previous trading days
//    POST /trade              → Queue an untransmitted IBKR order for operator review
//                               Body: {"symbol":"AAPL","side":"BUY","quantity":10,"price":175.50}
//                               Also forwards the order to the external coins at
//                               http://192.168.1.105:2025/paper?action=place_trade
//    POST /alerts             → Set/edit/delete the Alert Up / Alert Down of a symbol
//                               Body: {"symbol":"AAPL","up":210.5,"down":""}
//
//  The server listens on 0.0.0.0:PORT (default 4011), but accepts TCP clients
//  only from HTTP_ALLOWED_CLIENT_IPV4. Call HttpServer_Start() once after
//  WinMain initialises and HttpServer_Stop() before the process exits. Winsock
//  is initialized by WinMain for the lifetime of the application.
//
//  News content is cached in the Windows Registry under:
//    HKCU\Software\ibkr-gateway-trading-floor\News
//  One REG_SZ value per day (key = YYYY-MM-DD). Values older than 7 days are
//  purged automatically at the end of every /today or /week request.
//
//  JSON handling is powered by nlohmann/json.
// ─────────────────────────────────────────────────────────────────────────────

// ── Config ────────────────────────────────────────────────────────────────────

static constexpr unsigned short HTTP_SERVER_PORT = 4011;
static constexpr size_t HTTP_MAX_BODY_SIZE = 64 * 1024;
static constexpr size_t HTTP_MAX_HEADER_SIZE = 32 * 1024;
static constexpr size_t HTTP_CLIENT_WORKER_COUNT = 8;
static constexpr size_t HTTP_CLIENT_QUEUE_LIMIT = 16;
static constexpr const char* HTTP_ALLOWED_CLIENT_IPV4 = "192.168.1.105";

// ── Internal state ────────────────────────────────────────────────────────────

static SOCKET            httpListenSocket = INVALID_SOCKET;
static std::thread       httpThread;
static std::vector<std::thread> httpClientWorkers;
static std::queue<SOCKET> httpClientQueue;
static std::mutex        httpClientQueueMutex;
static std::condition_variable httpClientQueueCv;
static std::atomic<bool> httpRunning{ false };

// ── JSON helpers (using nlohmann/json) ────────────────────────────────────────

// Convert one PositionInfo to a JSON object.
static json PositionToJson(const TradingAPI::PositionInfo& p) {
    const auto quote = api().quote(p.conId);
    const TradingAPI::L1Book l1 = quote ? *quote : TradingAPI::L1Book{};

    double unrealizedPct = 0;
    double costBasis = p.avgCost * std::fabs(p.shares);
    if (costBasis > 0.0) {
        unrealizedPct = p.pnlSingle.unrealizedPnL / costBasis * 100.0;
    }

    auto weekChangePct = [&](double closeAgo) -> double {
        return (closeAgo > 0.0 && l1.last > 0.0) ? (l1.last - closeAgo) / closeAgo * 100.0 : 0.0;
    };
    double week13Pct = weekChangePct(p.closeAgo13Week);
    double week26Pct = weekChangePct(p.closeAgo26Week);
    double week52Pct = weekChangePct(p.closeAgo52Week);

    json j;
    j["conId"] = p.conId;
    j["symbol"] = p.symbol;
    j["exchange"] = p.exchange;
    j["shares"] = p.shares;
    j["avgCost"] = p.avgCost;
    j["last"] = l1.last;
    j["vwap"] = l1.vwap;
    j["marketValue"] = p.shares * l1.last;
    j["week13_low"] = l1.low13;
    j["week26_low"] = l1.low26;
    j["week52_low"] = l1.low52;
    j["week13_high"] = l1.high13;
    j["week26_high"] = l1.high26;
    j["week52_high"] = l1.high52;
    j["week13Change_pct"] = std::format("{:+.2f}%", week13Pct);
    j["week26Change_pct"] = std::format("{:+.2f}%", week26Pct);
    j["week52Change_pct"] = std::format("{:+.2f}%", week52Pct);
    j["dailyChange_pct"] = std::format("{:+.2f}%", l1.changePct());
    j["dailyPnL"] = p.pnlSingle.dailyPnL;
    j["unrealizedPnL"] = p.pnlSingle.unrealizedPnL;
    j["unrealizedPnL_pct"] = std::format("{:+.2f}%", unrealizedPct);
    return j;
}

// ── HTTP framing helpers ──────────────────────────────────────────────────────

static std::string MakeHttpResponse(int status, const std::string& statusText,
                                    const std::string& body) {
    std::string resp;
    resp += "HTTP/1.1 " + std::to_string(status) + " " + statusText + "\r\n";
    resp += "Content-Type: application/json\r\n";
    resp += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    resp += "Cache-Control: no-store\r\n";
    resp += "X-Content-Type-Options: nosniff\r\n";
    resp += "Connection: close\r\n";
    resp += "\r\n";
    resp += body;
    return resp;
}

static std::string MakePlainText(const std::string& body) {
    std::string resp;
    resp += "HTTP/1.1 200 OK\r\n";
    resp += "Content-Type: text/plain; charset=utf-8\r\n";
    resp += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    resp += "Cache-Control: no-store\r\n";
    resp += "X-Content-Type-Options: nosniff\r\n";
    resp += "Connection: close\r\n";
    resp += "\r\n";
    resp += body;
    return resp;
}

static std::string MakeOk(const std::string& body) {
    return MakeHttpResponse(200, "OK", body);
}

static std::string MakeNotFound(const std::string& msg = "{\"error\":\"not found\"}") {
    return MakeHttpResponse(404, "Not Found", msg);
}

static std::string MakeMethodNotAllowed() {
    return MakeHttpResponse(405, "Method Not Allowed", "{\"error\":\"method not allowed\"}");
}

static std::string MakeBadGateway(const std::string& body) {
    return MakeHttpResponse(502, "Bad Gateway", body);
}

static bool HttpGetHeader(const std::string& raw, const char* name, std::string& value) {
    const size_t headEnd = raw.find("\r\n\r\n");
    const std::string_view head(raw.data(), headEnd == std::string::npos ? raw.size() : headEnd);
    const size_t nameLen = strlen(name);

    size_t pos = head.find("\r\n");
    while (pos != std::string_view::npos) {
        const size_t ls = pos + 2;
        const size_t le = head.find("\r\n", ls);
        const std::string_view line = head.substr(
            ls, le == std::string_view::npos ? std::string_view::npos : le - ls);
        if (line.size() > nameLen && line[nameLen] == ':' &&
            _strnicmp(line.data(), name, nameLen) == 0) {
            const size_t b = line.find_first_not_of(" \t", nameLen + 1);
            const size_t e = line.find_last_not_of(" \t\r");
            value = (b == std::string_view::npos)
                ? ""
                : std::string(line.substr(b, e - b + 1));
            return true;
        }
        pos = le;
    }
    return false;
}

enum class HttpFramingResult { Ok, BadRequest, PayloadTooLarge };

static HttpFramingResult HttpParseRequestFraming(
    const std::string& raw, const std::string& method, size_t& contentLength) {
    const size_t headEnd = raw.find("\r\n\r\n");
    const size_t requestLineEnd = raw.find("\r\n");
    if (headEnd == std::string::npos || requestLineEnd == std::string::npos ||
        requestLineEnd > headEnd)
        return HttpFramingResult::BadRequest;

    bool hasContentLength = false;
    size_t pos = requestLineEnd + 2;
    while (pos < headEnd) {
        const size_t lineEnd = raw.find("\r\n", pos);
        if (lineEnd == std::string::npos || lineEnd > headEnd)
            return HttpFramingResult::BadRequest;
        const std::string_view line(raw.data() + pos, lineEnd - pos);
        if (line.empty() || line.front() == ' ' || line.front() == '\t')
            return HttpFramingResult::BadRequest;

        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0)
            return HttpFramingResult::BadRequest;
        const std::string_view name = line.substr(0, colon);
        const std::string_view value = line.substr(colon + 1);
        if (name.size() == 17 && _strnicmp(name.data(), "Transfer-Encoding", 17) == 0)
            return HttpFramingResult::BadRequest;
        if (name.size() == 14 && _strnicmp(name.data(), "Content-Length", 14) == 0) {
            if (hasContentLength)
                return HttpFramingResult::BadRequest;
            hasContentLength = true;

            const size_t first = value.find_first_not_of(" \t");
            const size_t last = value.find_last_not_of(" \t");
            if (first == std::string_view::npos)
                return HttpFramingResult::BadRequest;
            const std::string_view number = value.substr(first, last - first + 1);
            const char* begin = number.data();
            const char* end = begin + number.size();
            auto [parsed, error] = std::from_chars(begin, end, contentLength);
            if (error == std::errc::result_out_of_range ||
                contentLength > HTTP_MAX_BODY_SIZE)
                return HttpFramingResult::PayloadTooLarge;
            if (error != std::errc{} || parsed != end)
                return HttpFramingResult::BadRequest;
        }
        pos = lineEnd + 2;
    }

    if ((method == "POST" && !hasContentLength) ||
        (method != "POST" && hasContentLength && contentLength != 0))
        return HttpFramingResult::BadRequest;
    return HttpFramingResult::Ok;
}

static int HttpResolveConIdForSymbol(const std::string& symbol) {
    const auto positions = api().positions();
    for (const auto& [id, position] : *positions) {
        std::string positionSymbol = position.symbol;
        std::transform(positionSymbol.begin(), positionSymbol.end(), positionSymbol.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (positionSymbol == symbol) return id;
    }
    return api().resolveConId(symbol);
}

static bool HttpSendAll(SOCKET socket, const char* data, size_t size) {
    size_t sent = 0;
    while (sent < size) {
        const int chunk = static_cast<int>(std::min<size_t>(size - sent, 1024 * 1024));
        const int n = send(socket, data + sent, chunk, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

// ── Endpoint handlers ─────────────────────────────────────────────────────────

// GET /chart/year/{SYMBOL}  →  plain-text CSV of historical bars. Blocks this
// connection's worker thread (never the UI thread) until the async TWS response
// arrives or times out.
static std::string HandleGetHistory(const std::string& symbol, const std::string& timeframe) {
    auto rows = api().getHistoricalDataSync(symbol, timeframe);
    if (rows.empty()) {
        return MakeNotFound(
            "{\"error\":\"no historical data available (unknown symbol, or the "
            "request may have timed out)\"}");
    }
    std::string body = "Date,Open,High,Low,Close,Wap,Volume,TradesCount\n";
    for (const auto& row : rows) { body += row; body += "\n"; }
    return MakePlainText(body);
}

// GET /account  →  JSON object with account number, PnL, and full summary map
static std::string HandleGetBalance() {
    const auto account = api().account();
    std::string acc = account->accountId;
    double daily = account->daily;
    double unrealized = account->unrealized;
    double realized = account->realized;
    std::map<std::string, std::string> summary = account->summary;

    const char* summaryFields[] = {
        "NetLiquidation", "AccruedDividend", "GrossPositionValue", "BuyingPower",
        "MaintMarginReq", "AccruedCash", "EUR_CashBalance", "USD_CashBalance",
        "BASE_CashBalance"
    };
    std::map<std::string, double> numericSummary;
    for (const char* field : summaryFields) {
        auto it = summary.find(field);
        if (it == summary.end() || it->second.empty()) {
            numericSummary.emplace(field, 0.0);
            continue;
        }
        size_t parsed = 0;
        double value = 0.0;
        try {
            value = std::stod(it->second, &parsed);
        } catch (const std::invalid_argument&) {
            return MakeBadGateway(json{
                {"error", "invalid account summary value"},
                {"field", field}
            }.dump());
        } catch (const std::out_of_range&) {
            return MakeBadGateway(json{
                {"error", "invalid account summary value"},
                {"field", field}
            }.dump());
        }
        if (parsed != it->second.size() || !std::isfinite(value)) {
            return MakeBadGateway(json{
                {"error", "invalid account summary value"},
                {"field", field}
            }.dump());
        }
        numericSummary.emplace(field, value);
    }
    
    json j;
    j["accountNumber"] = acc;
    j["NetLiquidation"] = numericSummary.at("NetLiquidation");
    
    j["pnl"]["dailyPnL"] = daily;
    j["pnl"]["unrealizedPnL"] = unrealized;
    j["pnl"]["realizedPnL"] = realized;
    j["pnl"]["AccruedDividend"] = numericSummary.at("AccruedDividend");

    j["margin"]["GrossPositionValue"] = numericSummary.at("GrossPositionValue");
    j["margin"]["BuyingPower"] = numericSummary.at("BuyingPower");
    j["margin"]["MaintMarginReq"] = numericSummary.at("MaintMarginReq");
    j["margin"]["AccruedCash"] = numericSummary.at("AccruedCash");

    j["cash"]["EUR_CashBalance"] = numericSummary.at("EUR_CashBalance");
    j["cash"]["USD_CashBalance"] = numericSummary.at("USD_CashBalance");
    j["cash"]["TOTAL_CashBalance"] = numericSummary.at("BASE_CashBalance");

    return MakeOk(j.dump());
}

// GET /positions  →  JSON array of all positions
static std::string HandleGetPositions() {
    const auto positions = api().positions();

    json arr = json::array();
    for (const auto& [conId, pos] : *positions) {
        arr.push_back(PositionToJson(pos));
    }
    return arr.dump();
}

// GET /position/{SYMBOL}  →  JSON object for a single position (or empty on miss)
static std::string HandleGetPositionBySymbol(const std::string& symbol) {
    std::string upper = symbol;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    const auto positions = api().positions();
    for (const auto& [conId, pos] : *positions) {
        std::string posSymbol = pos.symbol;
        std::transform(posSymbol.begin(), posSymbol.end(), posSymbol.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (posSymbol == upper) {
            return PositionToJson(pos).dump();
        }
    }
    return "";
}

// ── News fetch helpers (mirrors fetch_news.py logic) ─────────────────────────

// Month names table (matches Python MONTHS dict)
static const char* s_monthNames[] = {
    "", "january", "february", "march", "april",
    "may", "june", "july", "august",
    "september", "october", "november", "december"
};

// Format a date as "Month D, YYYY" (no leading zero on day, matching Python)
static std::string News_FormatHeader(SYSTEMTIME st) {
    return std::string(s_monthNames[st.wMonth][0] ? (std::string() + (char)toupper(s_monthNames[st.wMonth][0]) + (s_monthNames[st.wMonth] + 1)) : "")
        + " " + std::to_string(st.wDay)
        + ", " + std::to_string(st.wYear);
}

// Load a cached news entry from the registry; returns empty string on miss
static std::string News_LoadCache(const std::string& dateKey) {
    HKEY hKey;
    std::string fullPath = std::string(APP_REG_ROOT) + "\\" + NEWS_CACHE_SUBKEY;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return "";

    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExA(hKey, dateKey.c_str(), NULL, &type, NULL, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0) {
        RegCloseKey(hKey);
        return "";
    }
    std::vector<char> buf(static_cast<size_t>(size) + 1, '\0');
    DWORD readSize = size;
    LSTATUS st = RegQueryValueExA(hKey, dateKey.c_str(), NULL, &type, (LPBYTE)buf.data(), &readSize);
    RegCloseKey(hKey);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return "";
    return std::string(buf.data(), strnlen(buf.data(), readSize));
}

// Save a news entry to the registry under the News subkey
static void News_SaveCache(const std::string& dateKey, const std::string& content) {
    HKEY hKey;
    std::string fullPath = std::string(APP_REG_ROOT) + "\\" + NEWS_CACHE_SUBKEY;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0, NULL,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(hKey, dateKey.c_str(), 0, REG_SZ,
                       (const BYTE*)content.c_str(), (DWORD)content.size() + 1);
        RegCloseKey(hKey);
    }
}

// Delete registry values whose key name (YYYY-MM-DD) is older than max_age_days.
// Returns the number of entries deleted.
static int News_CleanupCache(int maxAgeDays = 7) {
    HKEY hKey;
    std::string fullPath = std::string(APP_REG_ROOT) + "\\" + NEWS_CACHE_SUBKEY;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, fullPath.c_str(), 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &hKey) != ERROR_SUCCESS)
        return 0;

    // Compute cutoff as a YYYYMMDD integer for easy comparison
    SYSTEMTIME now;
    GetLocalTime(&now);
    // Roll back maxAgeDays days using FileTime arithmetic
    FILETIME nowFT, cutoffFT;
    SystemTimeToFileTime(&now, &nowFT);
    ULONGLONG ns100 = ((ULONGLONG)nowFT.dwHighDateTime << 32) | nowFT.dwLowDateTime;
    ns100 -= (ULONGLONG)maxAgeDays * 24ULL * 3600ULL * 10000000ULL;
    cutoffFT.dwHighDateTime = (DWORD)(ns100 >> 32);
    cutoffFT.dwLowDateTime  = (DWORD)(ns100 & 0xFFFFFFFF);
    SYSTEMTIME cutoffST;
    FileTimeToSystemTime(&cutoffFT, &cutoffST);
    char cutoffBuf[12];
    snprintf(cutoffBuf, sizeof(cutoffBuf), "%04d-%02d-%02d",
             cutoffST.wYear, cutoffST.wMonth, cutoffST.wDay);
    std::string cutoff(cutoffBuf);

    // Enumerate all values and collect names to delete
    std::vector<std::string> toDelete;
    DWORD index = 0;
    char valueName[256];
    while (true) {
        DWORD nameSize = sizeof(valueName);
        LSTATUS status = RegEnumValueA(hKey, index++, valueName, &nameSize,
                                       NULL, NULL, NULL, NULL);
        if (status == ERROR_MORE_DATA) continue;
        if (status != ERROR_SUCCESS) break;
        std::string name(valueName, nameSize);
        if (name.size() == 10 && name < cutoff)
            toDelete.push_back(name);
    }

    for (const auto& name : toDelete)
        RegDeleteValueA(hKey, name.c_str());

    RegCloseKey(hKey);
    return (int)toDelete.size();
}

// ─────────────────────────────────────────────────────────────────────────────
// The helpers below re-implement, in C++, the HTML → text pipeline from
// fetch_tradertv_watchlist.py (extract_main_content / format_market_cells /
// add_section_linebreaks / remove_click_to_watch / remove_inline_sources /
// remove_attribution_footers / clean_whitespace). News_FetchContent() below
// calls them in the same order the Python script's process_watchlist() does.
// ─────────────────────────────────────────────────────────────────────────────

// ── Minimal HTML entity decoding (mirrors BeautifulSoup's automatic decoding) ──
static void Utf8AppendCodepoint(std::string& out, unsigned int cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return;
    if (cp <= 0x7F) {
        out += (char)cp;
    } else if (cp <= 0x7FF) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

static std::string HtmlDecodeEntities(const std::string& in) {
    static const std::unordered_map<std::string, unsigned int> namedEntities = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
        {"nbsp", 0x00A0}, {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026},
        {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"rdquo", 0x201D}, {"ldquo", 0x201C},
        {"copy", 0x00A9}, {"reg", 0x00AE}, {"trade", 0x2122}, {"deg", 0x00B0},
        {"bull", 0x2022}, {"middot", 0x00B7}, {"euro", 0x20AC}, {"pound", 0x00A3},
        {"cent", 0x00A2}, {"times", 0x00D7}, {"divide", 0x00F7},
    };

    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ) {
        if (in[i] == '&') {
            size_t semi = in.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 12) {
                std::string body = in.substr(i + 1, semi - i - 1);
                if (!body.empty() && body[0] == '#') {
                    bool hex = (body.size() > 1 && (body[1] == 'x' || body[1] == 'X'));
                    std::string numPart = body.substr(hex ? 2 : 1);
                    if (!numPart.empty()) {
                        unsigned int cp = 0;
                        auto [ptr, ec] = std::from_chars(
                            numPart.data(), numPart.data() + numPart.size(), cp, hex ? 16 : 10);
                        if (ec == std::errc{} && ptr == numPart.data() + numPart.size() &&
                            cp > 0 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                            Utf8AppendCodepoint(out, cp);
                            i = semi + 1;
                            continue;
                        }
                    }
                } else {
                    auto it = namedEntities.find(body);
                    if (it != namedEntities.end()) {
                        Utf8AppendCodepoint(out, it->second);
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out += in[i++];
    }
    return out;
}

// ── Tiny attribute / class helpers ────────────────────────────────────────────
static std::string HtmlExtractAttr(const std::string& tag, const std::string& attrName) {
    std::string lowerTag = tag;
    std::transform(lowerTag.begin(), lowerTag.end(), lowerTag.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string needle = attrName + "=";
    size_t pos = lowerTag.find(needle);
    while (pos != std::string::npos) {
        if (pos == 0 || isspace((unsigned char)tag[pos - 1])) {
            size_t valStart = pos + needle.size();
            if (valStart < tag.size() && (tag[valStart] == '"' || tag[valStart] == '\'')) {
                char quote = tag[valStart];
                size_t valEnd = tag.find(quote, valStart + 1);
                if (valEnd != std::string::npos)
                    return tag.substr(valStart + 1, valEnd - valStart - 1);
            }
        }
        pos = lowerTag.find(needle, pos + 1);
    }
    return "";
}

static bool HtmlClassHasToken(const std::string& classAttr, const std::string& token) {
    std::istringstream iss(classAttr);
    std::string cls;
    while (iss >> cls) {
        if (cls == token) return true;
    }
    return false;
}

// Strips tags from an HTML fragment, decodes entities, and joins the
// remaining non-empty trimmed text runs with `sep`, mirrors
// element.get_text(sep, strip=True) closely enough for cell-text parsing.
static std::string HtmlStripTagsToPlainText(const std::string& fragment, const std::string& sep) {
    std::string out;
    bool first = true;
    size_t i = 0;
    while (i < fragment.size()) {
        size_t lt = fragment.find('<', i);
        std::string chunk = (lt == std::string::npos) ? fragment.substr(i) : fragment.substr(i, lt - i);
        std::string decoded = HtmlDecodeEntities(chunk);
        size_t s = decoded.find_first_not_of(" \t\r\n");
        size_t e = decoded.find_last_not_of(" \t\r\n");
        if (s != std::string::npos) {
            if (!first) out += sep;
            out += decoded.substr(s, e - s + 1);
            first = false;
        }
        if (lt == std::string::npos) break;
        size_t gt = fragment.find('>', lt);
        if (gt == std::string::npos) break;
        i = gt + 1;
    }
    return out;
}

// ── Generic "find element body" with proper nested-tag depth tracking ────────
// Finds the first <tagName ...> whose opening tag satisfies `matches`, then
// returns the substring of HTML between it and its correctly-nested matching
// close tag (mirrors soup.find(tagName, class_=...) + reading that element's contents).
static std::string HtmlFindElementBodyIf(const std::string& html, const std::string& tagName,
                                          const std::function<bool(const std::string&)>& matches) {
    using RegexPair = std::pair<std::regex, std::regex>;
    static std::mutex regexCacheMutex;
    static std::map<std::string, RegexPair> regexCache;
    const RegexPair* patterns;
    {
        std::lock_guard<std::mutex> lock(regexCacheMutex);
        auto it = regexCache.find(tagName);
        if (it == regexCache.end()) {
            it = regexCache.emplace(
                tagName,
                RegexPair{
                    std::regex("<" + tagName + R"(\b[^>]*>)", std::regex::icase),
                    std::regex("<\\s*(/?)\\s*" + tagName + R"(\b[^>]*>)", std::regex::icase)
                }).first;
        }
        patterns = &it->second;
    }

    const std::regex& openRe = patterns->first;
    auto begin = std::sregex_iterator(html.begin(), html.end(), openRe);
    auto end   = std::sregex_iterator();

    for (auto it = begin; it != end; ++it) {
        std::string tag = it->str();
        if (!matches(tag)) continue;
        if (tag.size() >= 2 && tag[tag.size() - 2] == '/') continue; // self-closed, no body

        size_t contentStart = (size_t)it->position() + tag.size();
        const std::regex& tagRe = patterns->second;
        int depth = 1;
        auto tb = std::sregex_iterator(html.begin() + contentStart, html.end(), tagRe);
        auto te = std::sregex_iterator();
        for (auto tit = tb; tit != te; ++tit) {
            std::string t = tit->str();
            bool isClose    = (*tit)[1].length() > 0;
            bool selfClosed = (t.size() >= 2 && t[t.size() - 2] == '/');
            if (isClose) {
                if (--depth == 0) {
                    size_t closeStart = contentStart + (size_t)tit->position();
                    return html.substr(contentStart, closeStart - contentStart);
                }
            } else if (!selfClosed) {
                depth++;
            }
        }
        return html.substr(contentStart); // unterminated, take the rest of the document
    }
    return "";
}

// Primary: soup.find("div", class_="content")
static std::string HtmlFindContentDiv(const std::string& html) {
    return HtmlFindElementBodyIf(html, "div", [](const std::string& tag) {
        return HtmlClassHasToken(HtmlExtractAttr(tag, "class"), "content");
    });
}

// Fallback: any div whose class merely *contains* one of these words
// (approximates the div[class*='content'] / [class*='post-body'] / [class*='article-body'] selectors).
static std::string HtmlFindDivByClassSubstring(const std::string& html, const std::vector<std::string>& needles) {
    return HtmlFindElementBodyIf(html, "div", [&](const std::string& tag) {
        std::string classAttr = HtmlExtractAttr(tag, "class");
        std::transform(classAttr.begin(), classAttr.end(), classAttr.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const auto& n : needles)
            if (classAttr.find(n) != std::string::npos) return true;
        return false;
    });
}

static std::string HtmlFindElementBody(const std::string& html, const std::string& tagName) {
    return HtmlFindElementBodyIf(html, tagName, [](const std::string&) { return true; });
}

// Mirrors extract_main_content()'s selector fallback chain: div.content →
// div[class*='content'/'post-body'/'article-body'] → <article> → <body> → whole document.
static std::string HtmlLocateArticleBody(const std::string& html) {
    std::string body = HtmlFindContentDiv(html);
    if (!body.empty()) return body;

    body = HtmlFindDivByClassSubstring(html, {"content", "post-body", "article-body"});
    if (!body.empty()) return body;

    body = HtmlFindElementBody(html, "article");
    if (!body.empty()) return body;

    body = HtmlFindElementBody(html, "body");
    return body.empty() ? html : body;
}

static size_t HtmlFindAsciiCaseInsensitive(const std::string& haystack, const char* needle, size_t startPos) {
    const size_t nlen = strlen(needle);
    if (nlen == 0 || startPos + nlen > haystack.size()) return std::string::npos;
    for (size_t i = startPos; i + nlen <= haystack.size(); ++i) {
        if (_strnicmp(haystack.data() + i, needle, nlen) == 0) return i;
    }
    return std::string::npos;
}

// ── format_market_cells(): reformat <td class="market-cell"> content as "name: value" ──
static std::string HtmlFormatMarketCells(const std::string& html) {
    static const std::regex tdOpenRe(R"(<td\b[^>]*>)", std::regex::icase);
    static const std::regex valueStartRe(R"(^[+\-\$0-9])");

    std::string out;
    out.reserve(html.size());
    size_t lastCopied = 0;

    auto begin = std::sregex_iterator(html.begin(), html.end(), tdOpenRe);
    auto end   = std::sregex_iterator();

    for (auto it = begin; it != end; ++it) {
        std::string tag = it->str();
        if (!HtmlClassHasToken(HtmlExtractAttr(tag, "class"), "market-cell")) continue;

        size_t tagStart = (size_t)it->position();
        if (tagStart < lastCopied) continue;
        size_t cellStart = tagStart + tag.size();
        size_t closeTag = HtmlFindAsciiCaseInsensitive(html, "</td", cellStart);
        if (closeTag == std::string::npos) continue;
        size_t closeTagEnd = html.find('>', closeTag);
        if (closeTagEnd == std::string::npos) continue;
        closeTagEnd += 1;

        std::string cellText = HtmlStripTagsToPlainText(html.substr(cellStart, closeTag - cellStart), " ");

        std::istringstream iss(cellText);
        std::vector<std::string> words;
        std::string w;
        while (iss >> w) words.push_back(w);
        if (words.size() < 2) continue; // matches Python's "continue", cell left untouched

        int splitIdx = -1;
        for (int i = 0; i < (int)words.size(); ++i) {
            if (std::regex_search(words[i], valueStartRe) ||
                words[i] == "Near" || words[i] == "Slightly" || words[i] == "Small-cap") {
                splitIdx = i;
                break;
            }
        }

        std::string name, value;
        if (splitIdx > 0 && splitIdx < (int)words.size()) {
            for (int i = 0; i < splitIdx; ++i) { if (i) name += " "; name += words[i]; }
            for (int i = splitIdx; i < (int)words.size(); ++i) { if (i > splitIdx) value += " "; value += words[i]; }
        } else {
            for (int i = 0; i + 1 < (int)words.size(); ++i) { if (i) name += " "; name += words[i]; }
            value = words.back();
        }

        out.append(html, lastCopied, cellStart - lastCopied);
        out += name + ": " + value;
        out.append(html, closeTag, closeTagEnd - closeTag);
        lastCopied = closeTagEnd;
    }
    out.append(html, lastCopied, html.size() - lastCopied);
    return out;
}

// ── add_section_linebreaks() + content_div.get_text("\n", strip=True) ────────
static const char* const kNewsSectionHeaders[] = {
    "Sector & Theme Watch",
    "Premarket Trading",
    "Stocks in Focus",
    "More Stocks to Watch",
    "Economic Events - ET",
    "Earnings Today",
};

// Walks the (already cell-formatted) article HTML, skipping tags/comments and
// the contents of <script>/<style>, joining each non-empty stripped text run
// with "\n", mirroring get_text("\n", strip=True). A blank line is inserted
// immediately before any run containing one of kNewsSectionHeaders, and before
// the start of any <div class="sector-theme"> / <div class="story-card">,
// mirroring the MARKER insertion + text.replace(MARKER, "\n\n") in the Python.
static std::string HtmlExtractTextWithSectionBreaks(const std::string& html) {
    std::string out;
    bool pendingBreak = false;
    bool firstPiece = true;

    auto emit = [&](const std::string& raw) {
        size_t b = raw.find_first_not_of(" \t\r\n");
        size_t e = raw.find_last_not_of(" \t\r\n");
        if (b == std::string::npos) return;
        std::string s = raw.substr(b, e - b + 1);

        for (const char* h : kNewsSectionHeaders) {
            if (s.find(h) != std::string::npos) { pendingBreak = true; break; }
        }

        if (!firstPiece) out += "\n";
        if (pendingBreak) { out += "\n\n"; pendingBreak = false; }
        out += s;
        firstPiece = false;
    };

    size_t i = 0;
    while (i < html.size()) {
        size_t lt = html.find('<', i);
        std::string chunk = (lt == std::string::npos) ? html.substr(i) : html.substr(i, lt - i);
        if (!chunk.empty()) emit(HtmlDecodeEntities(chunk));
        if (lt == std::string::npos) break;

        size_t gt = html.find('>', lt);
        if (gt == std::string::npos) break;
        std::string tag = html.substr(lt, gt - lt + 1);
        std::string lowerTag = tag;
        std::transform(lowerTag.begin(), lowerTag.end(), lowerTag.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (lowerTag.rfind("<!--", 0) == 0) {
            size_t closePos = html.find("-->", lt);
            i = (closePos == std::string::npos) ? html.size() : closePos + 3;
            continue;
        }
        if (lowerTag.rfind("<script", 0) == 0 || lowerTag.rfind("<style", 0) == 0) {
            bool isScript = lowerTag.rfind("<script", 0) == 0;
            size_t closePos = HtmlFindAsciiCaseInsensitive(html, isScript ? "</script" : "</style", gt + 1);
            if (closePos == std::string::npos) { i = html.size(); }
            else {
                size_t closeGt = html.find('>', closePos);
                i = (closeGt == std::string::npos) ? html.size() : closeGt + 1;
            }
            continue;
        }
        if (lowerTag.size() > 4 && lowerTag.compare(0, 4, "<div") == 0 &&
            (lowerTag[4] == ' ' || lowerTag[4] == '\t' || lowerTag[4] == '>' || lowerTag[4] == '/')) {
            std::string classAttr = HtmlExtractAttr(tag, "class");
            if (HtmlClassHasToken(classAttr, "sector-theme") || HtmlClassHasToken(classAttr, "story-card"))
                pendingBreak = true;
        }

        i = gt + 1;
    }
    return out;
}

// ── remove_click_to_watch() ───────────────────────────────────────────────────
static std::string News_RemoveClickToWatch(const std::string& text) {
    static const std::vector<std::regex> patterns = {
        std::regex(R"(\[CLICK TO WATCH NOW\]\([^)]+\))", std::regex::icase),
        std::regex(R"(CLICK TO WATCH NOW)", std::regex::icase),
        std::regex(R"(Click to watch now)", std::regex::icase),
        std::regex(R"(https://youtube\.com/live/[^\s]+)", std::regex::icase),
    };
    std::string result = text;
    for (const auto& re : patterns)
        result = std::regex_replace(result, re, "");
    return result;
}

// ── remove_inline_sources() ───────────────────────────────────────────────────
// Every citation on the site is rendered as a separate <a> link, so once tags
// are stripped each source name lands on its own text line, joined to its
// neighbours by a literal ";" line wherever the page shows "A; B; C" between
// links (e.g. "AP" / ";" / "WSJ" / ";" / "Barron's"). That lone-";" line
// never occurs in ordinary prose, so rather than whitelisting every outlet
// name (the previous approach, it broke the moment an un-listed source, e.g.
// "AP", "MarketBeat", "TradingView premarket screen", "NYSE trading
// calendar", showed up and leaked straight through, along with everything
// after it), detect and drop the whole contiguous NAME/";"/NAME/";"/... run,
// from the name right before the first ";" to the name right after the last
// ";". This also catches the unlabelled reference list beehiiv appends after
// "AFTER HOURS:" in Earnings Today, which has the identical NAME/";" shape
// but no "Sources:" label at all. A bare "Sources:"/"Source:" label (with or
// without a following ";"-joined run) is always dropped too, along with the
// single citation immediately after it.
static std::string News_RemoveInlineSources(const std::string& text) {
    std::vector<std::string> lines;
    {
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) lines.push_back(line);
    }

    auto strip = [](const std::string& s) -> std::string {
        size_t b = s.find_first_not_of(" \t\r\n");
        size_t e = s.find_last_not_of(" \t\r\n");
        return (b == std::string::npos) ? std::string() : s.substr(b, e - b + 1);
    };

    size_t n = lines.size();
    std::vector<bool> drop(n, false);
    static const std::regex sourcesLabelRe(R"(^Sources?:$)", std::regex::icase);

    for (size_t i = 0; i < n; ++i) {
        std::string cur = strip(lines[i]);

        if (std::regex_match(cur, sourcesLabelRe)) {
            drop[i] = true;
            if (i + 1 < n && !strip(lines[i + 1]).empty()) drop[i + 1] = true; // bare single source
            continue;
        }

        if (cur != ";" || drop[i]) continue;

        // Walk left absorbing NAME/";" pairs.
        size_t first = i;
        while (first > 0) {
            std::string prev = strip(lines[first - 1]);
            if (prev.empty() || prev == ";") break;
            --first;
            if (first > 0 && strip(lines[first - 1]) == ";") { --first; continue; }
            break;
        }
        // Walk right absorbing NAME/";" pairs.
        size_t last = i;
        while (last + 1 < n) {
            std::string next = strip(lines[last + 1]);
            if (next.empty() || next == ";") break;
            ++last;
            if (last + 1 < n && strip(lines[last + 1]) == ";") { ++last; continue; }
            break;
        }

        for (size_t k = first; k <= last; ++k) drop[k] = true;
        if (first > 0 && std::regex_match(strip(lines[first - 1]), sourcesLabelRe))
            drop[first - 1] = true;
    }

    std::vector<std::string> output;
    for (size_t i = 0; i < n; ++i)
        if (!drop[i]) output.push_back(lines[i]);

    std::string result;
    for (size_t idx = 0; idx < output.size(); ++idx) { if (idx) result += "\n"; result += output[idx]; }
    return result;
}

// ── remove_attribution_footers() ──────────────────────────────────────────────
static std::string News_RemoveAttributionFooters(const std::string& text) {
    static const std::vector<std::regex> footerMarkers = {
        std::regex(R"(^Principal sources:)", std::regex::icase),
        std::regex(R"(^Sources:)", std::regex::icase),
        std::regex(R"(^Source:)", std::regex::icase),
        std::regex(R"(^\[Source\])", std::regex::icase),
        std::regex(R"(^<<<END_EXTERNAL)", std::regex::icase),
        std::regex(R"(^SECURITY NOTICE:)", std::regex::icase),
        std::regex(R"(^<<<EXTERNAL_UNTRUSTED_CONTENT)", std::regex::icase),
        std::regex(R"(^---)", std::regex::icase),
        std::regex(R"(^\[NYSE holiday)", std::regex::icase),
        std::regex(R"(^\[Trading Economics)", std::regex::icase),
        std::regex(R"(^\[MarketWatch)", std::regex::icase),
        std::regex(R"(^\[WSJ)", std::regex::icase),
        std::regex(R"(^\[Barron)", std::regex::icase),
        std::regex(R"(^\[MarketWatch movers)", std::regex::icase),
        std::regex(R"(^\[WSJ stocks)", std::regex::icase),
    };

    std::vector<std::string> lines;
    {
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) lines.push_back(line);
    }

    std::vector<std::string> output;
    bool footerStarted = false;
    for (const auto& line : lines) {
        size_t b = line.find_first_not_of(" \t\r\n");
        size_t e = line.find_last_not_of(" \t\r\n");
        std::string stripped = (b == std::string::npos) ? "" : line.substr(b, e - b + 1);

        for (const auto& marker : footerMarkers) {
            if (std::regex_search(stripped, marker)) { footerStarted = true; break; }
        }
        if (!footerStarted) output.push_back(line);
    }

    std::string result;
    for (size_t i = 0; i < output.size(); ++i) { if (i) result += "\n"; result += output[i]; }
    return result;
}

// ── Site-chrome trimming (nav / title / byline / footer boilerplate) ────────
// beehiiv's post template can (and, as of ~Aug 13 2026, did) change so the
// "content" div located by HtmlLocateArticleBody() ends up wrapping more than
// just the article, the top nav, Login/Subscribe bar, breadcrumbs, post
// title + author byline + share icons, and any sponsor block preceding it,
// plus the "TraderTV Live Morning Research Note" sign-off, logo, copyright,
// and policy/beehiiv links trailing it. Chasing the exact CSS class after
// every template tweak is fragile, so instead trim on the two literal
// markers that are stable across every daily post regardless of surrounding
// markup: real content always opens with the "Morning Market Setup" heading
// and always ends right before the "TraderTV Live Morning Research Note"
// sign-off line. If a marker isn't found (e.g. a future rename), that half
// is left untouched rather than guessed at.
static std::string News_TrimSiteChrome(const std::string& text) {
    std::string result = text;

    static const char* kBodyStartMarker = "Morning Market Setup";
    size_t startPos = result.find(kBodyStartMarker);
    if (startPos != std::string::npos) {
        result.erase(0, startPos);
    }

    static const char* kFooterStartMarker = "TraderTV Live Morning Research Note";
    size_t footerPos = result.find(kFooterStartMarker);
    if (footerPos != std::string::npos) {
        result.erase(footerPos);
    }

    return result;
}

// ── clean_whitespace() ────────────────────────────────────────────────────────
static std::string News_CleanWhitespace(const std::string& text) {
    static const std::regex manyNewlines(R"(\n{3,})");
    std::string collapsed = std::regex_replace(text, manyNewlines, "\n\n");

    std::vector<std::string> lines;
    {
        std::istringstream ss(collapsed);
        std::string line;
        while (std::getline(ss, line)) {
            size_t e = line.find_last_not_of(" \t\r");
            lines.push_back(e == std::string::npos ? "" : line.substr(0, e + 1));
        }
    }

    std::string joined;
    for (size_t i = 0; i < lines.size(); ++i) { if (i) joined += "\n"; joined += lines[i]; }

    size_t b = joined.find_first_not_of(" \t\r\n");
    size_t e = joined.find_last_not_of(" \t\r\n");
    return (b == std::string::npos) ? "" : joined.substr(b, e - b + 1);
}

// ── Homepage listing lookup (replaces the old predictable-slug URL builder) ──
// beehiiv used to publish predictable slugs like
// "tradertv-watchlist-august-31-2026", so the old News_BuildUrl() could just
// format the URL directly from the date. As of Sept 2026 each post instead
// gets an opaque per-post slug (e.g. "new-post-7e4e") that can't be derived
// from the date at all, so we now fetch the homepage listing and match each
// post's <time datetime="YYYY-MM-DDTHH:MM:SS.sssZ"> against the date we're
// looking for to recover its real URL. The article body pipeline below
// (News_FetchContent) is unchanged, only how we find the URL differs.

// Fetches https://tradertv-live.beehiiv.com/ and returns the raw HTML, or ""
// on any network failure.
static bool News_SetInternetTimeouts(HINTERNET hInet) {
    DWORD timeout = 10000;
    for (DWORD option : { INTERNET_OPTION_CONNECT_TIMEOUT,
                          INTERNET_OPTION_SEND_TIMEOUT,
                          INTERNET_OPTION_RECEIVE_TIMEOUT }) {
        if (!InternetSetOptionA(hInet, option, &timeout, sizeof(timeout))) {
            DWORD error = GetLastError();
            LogDebug("News: failed to set WinInet timeout (error " +
                     std::to_string(error) + ")");
            return false;
        }
    }
    return true;
}

static std::string News_HttpGetBody(const std::string& url) {
    HINTERNET hInet = InternetOpenA("Mozilla/5.0 (compatible; OpenClawBot/1.0)", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hInet) return "";
    if (!News_SetInternetTimeouts(hInet)) {
        InternetCloseHandle(hInet);
        return "";
    }

    HINTERNET hConn = InternetOpenUrlA(hInet, url.c_str(), NULL, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (!hConn) { InternetCloseHandle(hInet); return ""; }

    std::string html;
    DWORD status = 0;
    DWORD statusLen = sizeof(status);
    if (HttpQueryInfoA(hConn, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &statusLen, NULL) &&
        status == 200) {
        constexpr size_t MAX_HTML_BYTES = 2 * 1024 * 1024;
        char chunk[8192];
        DWORD bytesRead = 0;
        bool readOk = false;
        while (true) {
            if (!InternetReadFile(hConn, chunk, sizeof(chunk), &bytesRead)) {
                readOk = false;
                break;
            }
            if (bytesRead == 0) {
                readOk = true;
                break;
            }
            if (html.size() + bytesRead > MAX_HTML_BYTES) {
                readOk = false;
                break;
            }
            html.append(chunk, bytesRead);
        }
        if (!readOk) html.clear();
    }

    InternetCloseHandle(hConn);
    InternetCloseHandle(hInet);
    return html;
}

static std::string News_FetchHomepageHtml() {
    return News_HttpGetBody("https://tradertv-live.beehiiv.com/");
}

// Walks <a> and <time> tags in `html` in document order, tracking the
// innermost still-open <a href="..."> so that a <time datetime="..."> found
// inside it can be attributed to that link. On the beehiiv homepage each
// archive card wraps its whole entry (thumbnail/date/title) in a single
// anchor, e.g. <a href="/p/new-post-7e4e"><time datetime="2026-09-01T12:49:38.683Z">
// 1 hour ago</time>New post</a>, so the enclosing anchor's href IS that
// post's real URL. Returns a "YYYY-MM-DD" → absolute URL map for every post
// found on the page (first time tag found for a given date wins).
static std::map<std::string, std::string> News_ParseListingDates(const std::string& html) {
    std::map<std::string, std::string> dateToUrl;
    std::vector<std::string> anchorStack;

    static const std::regex tagRe(R"(<(/?)(a|time)\b([^>]*)>)", std::regex::icase);
    auto begin = std::sregex_iterator(html.begin(), html.end(), tagRe);
    auto end   = std::sregex_iterator();

    for (auto it = begin; it != end; ++it) {
        bool isClose = (*it)[1].length() > 0;
        std::string tagName = (*it)[2].str();
        std::transform(tagName.begin(), tagName.end(), tagName.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::string attrs = (*it)[3].str();

        if (tagName == "a") {
            if (isClose) {
                if (!anchorStack.empty()) anchorStack.pop_back();
            } else {
                anchorStack.push_back(HtmlExtractAttr("<a" + attrs + ">", "href"));
            }
            continue;
        }

        // <time datetime="...">
        if (isClose || anchorStack.empty()) continue;
        std::string datetime = HtmlExtractAttr("<time" + attrs + ">", "datetime");
        if (datetime.size() < 10) continue; // need at least "YYYY-MM-DD"

        std::string href = anchorStack.back();
        if (href.empty()) continue;
        if (href.rfind("http", 0) != 0) {
            if (href[0] != '/') href = "/" + href;
            href = "https://tradertv-live.beehiiv.com" + href;
        } else if (href.rfind("https://tradertv-live.beehiiv.com/", 0) != 0) {
            continue;
        }

        dateToUrl.emplace(datetime.substr(0, 10), href);
    }
    return dateToUrl;
}

// Returns the real article URL for a given date, or "" if no post for that
// date is currently on the homepage listing (not published yet, or old
// enough to have scrolled off the first archive page).
// Caches the fetched listing for 60s so a single /week request (which calls
// this once per day, up to 5 times) doesn't refetch the homepage repeatedly.
static std::string News_BuildUrl(int year, int month, int day) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
    std::string dateKey(buf);

    static std::map<std::string, std::string> s_listingCache;
    static ULONGLONG s_listingFetchedAt = 0;
    static std::mutex s_listingCacheMutex;
    bool needsFetch = false;
    {
        std::lock_guard<std::mutex> lock(s_listingCacheMutex);
        ULONGLONG now = GetTickCount64();
        if (s_listingFetchedAt == 0 || now - s_listingFetchedAt > 60000ULL) {
            needsFetch = true;
        } else {
            auto it = s_listingCache.find(dateKey);
            return (it != s_listingCache.end()) ? it->second : "";
        }
    }

    if (needsFetch) {
        std::string html = News_FetchHomepageHtml();
        std::map<std::string, std::string> parsed;
        if (!html.empty()) parsed = News_ParseListingDates(html);
        std::lock_guard<std::mutex> lock(s_listingCacheMutex);
        if (!html.empty()) {
            s_listingCache = std::move(parsed);
            s_listingFetchedAt = GetTickCount64();
        }
        auto it = s_listingCache.find(dateKey);
        return (it != s_listingCache.end()) ? it->second : "";
    }
    return "";
}

static std::string News_FetchContent(const std::string& url) {
    std::string html = News_HttpGetBody(url);
    if (html.empty()) return "";

    // Check for 404 / not-found page (beehiiv returns a full page even for missing posts)
    if (html.find("doesn&#x27;t exist") != std::string::npos ||
        html.find("The page you requested doesn") != std::string::npos)
        return ""; // signal: not found

    std::string articleHtml = HtmlLocateArticleBody(html);
    articleHtml = HtmlFormatMarketCells(articleHtml);
    std::string text = HtmlExtractTextWithSectionBreaks(articleHtml);

    text = News_TrimSiteChrome(text); // strip nav/title/byline + footer chrome
    text = News_RemoveClickToWatch(text);
    text = News_RemoveInlineSources(text);
    text = News_RemoveAttributionFooters(text);
    text = News_CleanWhitespace(text);

    return text;
}

// Return a list of up to `num` trading dates counting backward from today
// (inclusive), oldest first. Mirrors Python get_trading_days().
static std::vector<SYSTEMTIME> News_GetTradingDays(int num) {
    SYSTEMTIME today;
    GetLocalTime(&today);

    std::vector<SYSTEMTIME> days;
    FILETIME ft;
    SystemTimeToFileTime(&today, &ft);
    ULONGLONG ns = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;

    while ((int)days.size() < num) {
        FILETIME cur;
        cur.dwHighDateTime = (DWORD)(ns >> 32);
        cur.dwLowDateTime  = (DWORD)(ns & 0xFFFFFFFF);
        SYSTEMTIME st;
        FileTimeToSystemTime(&cur, &st);
        // wDayOfWeek: 0=Sun, 6=Sat
        if (st.wDayOfWeek != 0 && st.wDayOfWeek != 6)
            days.push_back(st);
        // Step back one day (100ns units)
        ns -= (ULONGLONG)24 * 3600 * 10000000;
    }

    // Reverse to get chronological order (oldest first)
    std::reverse(days.begin(), days.end());
    return days;
}

// Build the formatted day header string (mirrors Python print_day_header)
static std::string News_DayHeader(SYSTEMTIME st) {
    // Capitalise month name
    std::string month = s_monthNames[st.wMonth];
    if (!month.empty()) month[0] = (char)toupper(month[0]);

    std::string header;
    header += "\n";
    header += std::string(60, '=') + "\n";
    header += "  " + month + " " + std::to_string(st.wDay) + ", " + std::to_string(st.wYear) + "\n";
    header += std::string(60, '=') + "\n\n";
    return header;
}

// Shared implementation for /today and /week.
// `numDays` = 1 for /today, 5 for /week.
static std::string HandleGetNews(int numDays) {
    std::vector<SYSTEMTIME> days = News_GetTradingDays(numDays);

    std::string body;
    for (const auto& st : days) {
        std::string dateKey = std::format("{:04d}-{:02d}-{:02d}", st.wYear, st.wMonth, st.wDay);

        // Try registry cache first
        std::string content = News_LoadCache(dateKey);
        if (content.empty()) {
            // Resolve the real article URL from the homepage listing (see
            // News_BuildUrl), it's no longer a predictable date-based slug.
            std::string url = News_BuildUrl(st.wYear, st.wMonth, st.wDay);
            if (!url.empty()) {
                LogDebug("Fetching news: " + url);
                content = News_FetchContent(url);
            }
            if (content.empty()) {
                // Page not found for this date, skip it
                if (numDays != 1) body += "\n" + std::string(60, '=') + "\n  ";
                body += "News not yet published for " + News_FormatHeader(st) + ", please try again after 14:00";
                if (numDays != 1) body += ".\n";
                else body += ", or call GET /week.\n";
                if (numDays != 1) body += std::string(60, '=') + "\n\n";
                continue;
            }
            bool looksClean = content.find("Powered by beehiiv") == std::string::npos &&
                              content.find("TraderTV Live Morning Research Note") == std::string::npos;
            if (looksClean) News_SaveCache(dateKey, content);
        }

        body += News_DayHeader(st);
        body += content;
    }

    News_CleanupCache(7);
    return body;
}

// ── POST /trade handler (using nlohmann/json) ──────────────────────────────────

// Forward the trade to the external paper-trading coins.
// Uses WinInet (already linked for news fetching) so no new dependencies.
static void ForwardTradeToCoins(const std::string& symbol, const std::string& side, double quantity, double price, double stopPrice, double profitPrice) {
    json payloadObj;
    payloadObj["symbol"] = symbol;
    payloadObj["side"] = side;
    payloadObj["quantity"] = quantity;
    payloadObj["price"] = price;
    payloadObj["stopPrice"] = stopPrice;
    if (profitPrice > 0.0) {
        payloadObj["profitPrice"] = profitPrice;
    }
    std::string payload = payloadObj.dump();

    // Build the raw HTTP POST request
    // Host: 192.168.1.105:2025  Path: /paper?action=place_trade
    const std::string host    = "192.168.1.105";
    const int         port    = 2025;
    const std::string urlPath = "/paper?action=place_trade";

    std::string request;
    request += "POST " + urlPath + " HTTP/1.1\r\n";
    request += "Host: " + host + ":" + std::to_string(port) + "\r\n";
    request += "Content-Type: application/json\r\n";
    request += "Content-Length: " + std::to_string(payload.length()) + "\r\n";
    request += "Connection: close\r\n";
    request += "\r\n";
    request += payload;

    // Open a raw TCP socket to the coins
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        LogDebug("ForwardTrade: failed to create socket");
        return;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons((u_short)port);
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        LogDebug("ForwardTrade: invalid target host IP");
        closesocket(sock);
        return;
    }

    u_long mode = 1;
    if (ioctlsocket(sock, FIONBIO, &mode) == SOCKET_ERROR) {
        LogDebug("ForwardTrade: failed to set non-blocking socket mode");
        closesocket(sock);
        return;
    }

    // Bound connect time explicitly; SO_SNDTIMEO does not cover connect().
    const int connRes = ::connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (connRes == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) {
        LogDebug("ForwardTrade: connect failed immediately to " + host);
        closesocket(sock);
        return;
    }
    fd_set writeSet, errSet;
    FD_ZERO(&writeSet);
    FD_SET(sock, &writeSet);
    FD_ZERO(&errSet);
    FD_SET(sock, &errSet);
    timeval connectTimeout{ 2, 0 };
    int sel = select(0, nullptr, &writeSet, &errSet, &connectTimeout);
    int connectError = 0;
    int connectErrorSize = sizeof(connectError);
    if (sel <= 0 || !FD_ISSET(sock, &writeSet) || FD_ISSET(sock, &errSet) ||
        getsockopt(sock, SOL_SOCKET, SO_ERROR,
                   reinterpret_cast<char*>(&connectError), &connectErrorSize) == SOCKET_ERROR ||
        connectError != 0) {
        LogDebug("ForwardTrade: connect failed or timed out to " + host);
        closesocket(sock);
        return;
    }

    mode = 0;
    if (ioctlsocket(sock, FIONBIO, &mode) == SOCKET_ERROR) {
        LogDebug("ForwardTrade: failed to restore blocking socket mode");
        closesocket(sock);
        return;
    }

    DWORD timeout = 2000;
    if (setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout)) == SOCKET_ERROR ||
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout)) == SOCKET_ERROR) {
        LogDebug("ForwardTrade: failed to set socket timeouts");
        closesocket(sock);
        return;
    }
    if (!HttpSendAll(sock, request.data(), request.size())) {
        LogDebug("ForwardTrade: failed to send request");
        closesocket(sock);
        return;
    }

    std::string statusLine;
    char rbuf[512];
    while (statusLine.size() < 512 && statusLine.find("\r\n") == std::string::npos) {
        const int n = recv(sock, rbuf, sizeof(rbuf), 0);
        if (n <= 0) break;
        statusLine.append(rbuf, n);
    }
    const size_t lineEnd = statusLine.find("\r\n");
    int statusCode = 0;
    if (lineEnd != std::string::npos &&
        (statusLine.compare(0, 9, "HTTP/1.1 ") == 0 ||
         statusLine.compare(0, 9, "HTTP/1.0 ") == 0)) {
        const size_t firstSpace = statusLine.find(' ');
        if (firstSpace != std::string::npos && firstSpace < lineEnd) {
            const char* begin = statusLine.data() + firstSpace + 1;
            const char* end = statusLine.data() + lineEnd;
            auto [parsed, error] = std::from_chars(begin, end, statusCode);
            if (error != std::errc{} || (parsed - begin) != 3 ||
                (parsed != end && *parsed != ' ') ||
                statusCode < 100 || statusCode > 599) {
                statusCode = 0;
            }
        }
    }

    closesocket(sock);
    if (statusCode < 200 || statusCode >= 300) {
        LogDebug("ForwardTrade: coins endpoint returned an unsuccessful or invalid response");
        return;
    }
    LogDebug("ForwardTrade: forwarded " + side + " " + symbol + " to coins");
}

// POST /trade
// Body: {"symbol":"AAPL","side":"BUY","quantity":10,"price":175.50}
static std::string HandlePostTrade(const std::string& body) {
    json j;
    try {
        j = json::parse(body);
    } catch (const json::parse_error&) {
        return MakeHttpResponse(400, "Bad Request", "{\"error\":\"invalid json payload\"}");
    }
    if (!j.is_object()) {
        return MakeHttpResponse(400, "Bad Request", "{\"error\":\"invalid json payload\"}");
    }

    std::string symbol = j.contains("symbol") && j["symbol"].is_string() ? j["symbol"].get<std::string>() : "";
    std::string side = j.contains("side") && j["side"].is_string() ? j["side"].get<std::string>() : "";
    
    double quantity = 0.0;
    if (j.contains("quantity") && j["quantity"].is_number()) quantity = j["quantity"].get<double>();
    
    double price = 0.0;
    if (j.contains("price") && j["price"].is_number()) price = j["price"].get<double>();
    
    double stopPrice = 0.0;
    if (j.contains("stopPrice") && j["stopPrice"].is_number()) stopPrice = j["stopPrice"].get<double>();

    double profitPrice = 0.0;
    if (j.contains("profitPrice") && j["profitPrice"].is_number()) profitPrice = j["profitPrice"].get<double>();

    if (symbol.empty() || side.empty() || !std::isfinite(quantity) ||
        !std::isfinite(price) || !std::isfinite(stopPrice) ||
        !std::isfinite(profitPrice) || quantity <= 0.0 || price <= 0.0 ||
        stopPrice < 0.0 || profitPrice < 0.0) {
        return MakeHttpResponse(400, "Bad Request",
            "{\"error\":\"missing required fields: symbol, side, quantity, price\"}");
    }

    if (symbol.size() > 16) {
        return MakeHttpResponse(400, "Bad Request",
            "{\"error\":\"symbol must contain only letters, digits, . or - and be at most 16 characters\"}");
    }
    for (char& c : symbol) {
        const unsigned char value = static_cast<unsigned char>(c);
        if (!std::isalnum(value) && value != '.' && value != '-') {
            return MakeHttpResponse(400, "Bad Request",
                "{\"error\":\"symbol must contain only letters, digits, . or - and be at most 16 characters\"}");
        }
        c = static_cast<char>(std::toupper(value));
    }

    // Normalise
    std::transform(side.begin(), side.end(), side.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (side != "BUY" && side != "SELL") {
        return MakeHttpResponse(400, "Bad Request",
            "{\"error\":\"side must be BUY or SELL\"}");
    }

    if (quantity > 10.0) {
        return MakeHttpResponse(400, "Bad Request",
            "{\"error\":\"quantity can't be greater than 10\"}");
    }
    if (stopPrice <= 0.0 && side == "BUY") {
        return MakeHttpResponse(400, "Bad Request",
            "{\"error\":\"stopPrice must be positive for BUY orders\"}");
    }

    // BUY: stop-loss must sit below entry price
    if (stopPrice > 0.0) {
        if (side == "BUY" && stopPrice >= price) {
            return MakeHttpResponse(400, "Bad Request",
                "{\"error\":\"stopPrice must be lower than price for BUY orders\"}");
        }
        // SELL: stop-loss must sit above entry price
        if (side == "SELL" && stopPrice <= price) {
            return MakeHttpResponse(400, "Bad Request",
                "{\"error\":\"stopPrice must be higher than price for SELL orders\"}");
        }
    }
    // BUY: take-profit must sit above entry price
    if (profitPrice > 0.0) {
        if (side == "BUY" && profitPrice <= price) {
            return MakeHttpResponse(400, "Bad Request",
                "{\"error\":\"profitPrice must be higher than price for BUY orders\"}");
        }
        // SELL: take-profit must sit below entry price
        if (side == "SELL" && profitPrice >= price) {
            return MakeHttpResponse(400, "Bad Request",
                "{\"error\":\"profitPrice must be lower than price for SELL orders\"}");
        }
    }

    // ── Look up conId from live portfolio ─────────────────────────────────────
    const int conId = HttpResolveConIdForSymbol(symbol);
    if (conId <= 0) {
        return MakeNotFound(json{{"error", "could not resolve symbol; order was not queued"}}.dump());
    }

    // ── Forward to external coins first ───────────────────────────────────
    ForwardTradeToCoins(symbol, side, quantity, price, stopPrice, profitPrice);

    // ── Submit the order to IBKR (transmit = false) ───────────────────────────
    SubmitUnsentOrderAsync(conId, symbol, side, false, quantity, price,
                           stopPrice, price, profitPrice);

    json respObj;
    respObj["status"] = "queued_for_review";
    respObj["symbol"] = symbol;
    respObj["side"] = side;
    respObj["quantity"] = quantity;
    respObj["price"] = price;
    respObj["stopPrice"] = stopPrice;
    respObj["profitPrice"] = profitPrice;
    respObj["conId"] = conId;
    return MakeOk(respObj.dump());
}

// ── POST /alerts ──────────────────────────────────────────────────────────────

// Defined in gui/alerts.h (included after this header).
static void Alerts_NotifyChanged(int conId);

enum class AlertAction { Keep, Clear, Set };
struct AlertFieldValue {
    AlertAction action = AlertAction::Keep;
    std::string text;
};
struct AlertEntryValue {
    AlertFieldValue price;
    AlertFieldValue comment;
};

// Field absent -> Keep. null or "" -> Clear. Positive number / numeric string -> Set.
static bool ParseAlertField(const json& j, const char* key, const std::string& label, AlertFieldValue& out, std::string& error) {
    auto it = j.find(key);
    if (it == j.end()) return true;

    if (it->is_null()) { out.action = AlertAction::Clear; return true; }

    double value = 0.0;
    if (it->is_number()) {
        value = it->get<double>();
    } else if (it->is_string()) {
        std::string s = it->get<std::string>();
        const size_t b = s.find_first_not_of(" \t\r\n");
        const size_t e = s.find_last_not_of(" \t\r\n");
        s = (b == std::string::npos) ? std::string() : s.substr(b, e - b + 1);
        if (s.empty()) { out.action = AlertAction::Clear; return true; }
        auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
        if (ec != std::errc{} || ptr != s.data() + s.size()) {
            error = "'" + label + "' is not a valid number";
            return false;
        }
    } else {
        error = "'" + label + "' must be a number, a numeric string, null or \"\"";
        return false;
    }

    if (!std::isfinite(value) || value <= 0.0) {
        error = "'" + label + "' must be greater than 0 (or empty/null to delete it)";
        return false;
    }
    out.action = AlertAction::Set;
    out.text = std::format("{}", value);
    return true;
}

static bool ParseAlertCommentField(const json& j, const char* key, const std::string& label, AlertFieldValue& out, std::string& error) {
    auto it = j.find(key);
    if (it == j.end()) return true;
    if (it->is_null()) {
        out.action = AlertAction::Clear;
        return true;
    }
    if (!it->is_string()) {
        error = "'" + label + "' must be a string, null or \"\"";
        return false;
    }

    std::string comment = it->get<std::string>();
    for (char& c : comment) {
        if (c == '\r' || c == '\n') c = ' ';
    }
    const size_t b = comment.find_first_not_of(" \t");
    const size_t e = comment.find_last_not_of(" \t");
    comment = b == std::string::npos ? std::string() : comment.substr(b, e - b + 1);
    if (comment.empty()) {
        out.action = AlertAction::Clear;
        return true;
    }
    if (comment.size() > ALERT_COMMENT_MAX_BYTES) {
        error = "'" + label + "' exceeds " +
                std::to_string(ALERT_COMMENT_MAX_BYTES) + " bytes";
        return false;
    }
    out.action = AlertAction::Set;
    out.text = std::move(comment);
    return true;
}

// Side absent -> Keep both. null -> Clear both. Object -> parse "price" and/or "comment".
static bool ParseAlertObject(const json& j, const char* name, AlertEntryValue& out, std::string& error) {
    auto it = j.find(name);
    if (it == j.end()) return true;
    if (it->is_null()) {
        out.price.action = AlertAction::Clear;
        out.comment.action = AlertAction::Clear;
        return true;
    }
    if (!it->is_object()) {
        error = std::string("'") + name + "' must be an object with 'price' and/or 'comment', or null";
        return false;
    }
    const std::string prefix = std::string(name) + ".";
    if (!ParseAlertField(*it, "price", prefix + "price", out.price, error) ||
        !ParseAlertCommentField(*it, "comment", prefix + "comment", out.comment, error))
        return false;
    if (out.price.action == AlertAction::Keep && out.comment.action == AlertAction::Keep) {
        error = std::string("'") + name + "' must provide 'price' and/or 'comment' (or null to delete)";
        return false;
    }
    return true;
}

static std::string HttpExtractBody(const std::string& raw) {
    size_t bodyStart = raw.find("\r\n\r\n");
    if (bodyStart != std::string::npos) return raw.substr(bodyStart + 4);
    size_t alt = raw.find("\n\n");
    return alt != std::string::npos ? raw.substr(alt + 2) : std::string();
}

// POST /alerts
// Body: {"symbol":"AAPL","up":{"price":210.5,"comment":"breakout"},"down":{"price":190.0,"comment":"stop"}}
// (optional "conId"; pass null for "up"/"down" or ""/null for "price"/"comment" to clear)
static std::string HandlePostAlerts(const std::string& body) {
    auto bad = [](const std::string& msg) {
        return MakeHttpResponse(400, "Bad Request", json{{"error", msg}}.dump());
    };

    json j;
    try { j = json::parse(body); } catch (...) { return bad("invalid json payload"); }
    if (!j.is_object()) return bad("invalid json payload");

    std::string symbol = j.contains("symbol") && j["symbol"].is_string() ? j["symbol"].get<std::string>() : "";
    if (symbol.empty() || symbol.size() > 16)
        return bad("symbol must contain only letters, digits, . or - and be at most 16 characters");
    for (char& c : symbol) {
        const unsigned char v = static_cast<unsigned char>(c);
        if (!std::isalnum(v) && v != '.' && v != '-')
            return bad("symbol must contain only letters, digits, . or - and be at most 16 characters");
        c = static_cast<char>(std::toupper(v));
    }

    AlertEntryValue up, down;
    std::string error;
    if (!ParseAlertObject(j, "up", up, error) ||
        !ParseAlertObject(j, "down", down, error))
        return bad(error);
    if (up.price.action == AlertAction::Keep && up.comment.action == AlertAction::Keep &&
        down.price.action == AlertAction::Keep && down.comment.action == AlertAction::Keep)
        return bad("provide at least one of 'up' or 'down' as {\"price\":...,\"comment\":...} (or null to delete)");

    // ── Resolve conId ─────────────────────────────────────────────────────────
    int requestedConId = 0;
    if (j.contains("conId")) {
        if (!j["conId"].is_number_integer() || j["conId"].get<long long>() <= 0 ||
            j["conId"].get<long long>() > std::numeric_limits<int>::max())
            return bad("conId must be a positive integer");
        requestedConId = j["conId"].get<int>();
    }
    const int conId = HttpResolveConIdForSymbol(symbol);
    if (conId <= 0) {
        return MakeNotFound(json{{"error", "could not resolve symbol"}}.dump());
    }
    if (requestedConId > 0 && requestedConId != conId) {
        return bad("conId does not match symbol");
    }

    // ── Merge with stored values and save (same storage as the Alert Editor) ──
    std::string upStr, downStr, upCommentStr, downCommentStr;
    {
        std::lock_guard<std::mutex> lock(alertsRegistryMutex);
        Settings_Alerts_LoadLocked(symbol, conId, upStr, downStr, upCommentStr, downCommentStr);
        if (up.price.action == AlertAction::Set)          upStr = up.price.text;
        else if (up.price.action == AlertAction::Clear)   upStr.clear();
        if (down.price.action == AlertAction::Set)        downStr = down.price.text;
        else if (down.price.action == AlertAction::Clear) downStr.clear();
        if (up.comment.action == AlertAction::Set)        upCommentStr = up.comment.text;
        else if (up.comment.action == AlertAction::Clear) upCommentStr.clear();
        if (down.comment.action == AlertAction::Set)        downCommentStr = down.comment.text;
        else if (down.comment.action == AlertAction::Clear) downCommentStr.clear();
        if (up.comment.action == AlertAction::Set && upStr.empty())
            return bad("'up.comment' requires an 'up.price'");
        if (down.comment.action == AlertAction::Set && downStr.empty())
            return bad("'down.comment' requires a 'down.price'");
        if (upStr.empty()) upCommentStr.clear();
        if (downStr.empty()) downCommentStr.clear();
        if (!upStr.empty() && !downStr.empty()) {
            double upValue = 0.0, downValue = 0.0;
            const auto [upEnd, upError] = std::from_chars(
                upStr.data(), upStr.data() + upStr.size(), upValue);
            const auto [downEnd, downError] = std::from_chars(
                downStr.data(), downStr.data() + downStr.size(), downValue);
            if (upError != std::errc{} || upEnd != upStr.data() + upStr.size() ||
                downError != std::errc{} || downEnd != downStr.data() + downStr.size() ||
                !std::isfinite(upValue) || !std::isfinite(downValue))
                return bad("stored alert values must be valid numbers");
            if (upValue <= downValue)
                return bad("'up.price' must be greater than 'down.price'");
        }
        Settings_Alerts_SaveLocked(symbol, conId, upStr, downStr, upCommentStr, downCommentStr);
    }

    UiDispatcher::instance().post([conId] { Alerts_NotifyChanged(conId); });

    auto makeAlertJson = [](const std::string& priceStr, const std::string& commentStr) -> json {
        if (priceStr.empty()) return json(nullptr);
        double parsedPrice = 0.0;
        std::from_chars(priceStr.data(), priceStr.data() + priceStr.size(), parsedPrice);
        return json{
            {"price", parsedPrice},
            {"comment", commentStr.empty() ? json(nullptr) : json(commentStr)}
        };
    };

    json resp;
    resp["status"] = "ok";
    resp["symbol"] = symbol;
    resp["conId"]  = conId;
    resp["up"]     = makeAlertJson(upStr, upCommentStr);
    resp["down"]   = makeAlertJson(downStr, downCommentStr);
    return MakeOk(resp.dump());
}

// ── Request routing ───────────────────────────────────────────────────────────

static std::string RouteRequest(const std::string& rawRequest) {
    // Extract first line: "GET /path HTTP/1.1"
    size_t lineEnd = rawRequest.find("\r\n");
    if (lineEnd == std::string::npos) lineEnd = rawRequest.find("\n");
    if (lineEnd == std::string::npos) return MakeNotFound();

    std::string requestLine = rawRequest.substr(0, lineEnd);

    size_t sp1 = requestLine.find(' ');
    if (sp1 == std::string::npos) return MakeNotFound();
    std::string method = requestLine.substr(0, sp1);

    size_t sp2 = requestLine.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) return MakeNotFound();
    std::string fullPath = requestLine.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t qmark = fullPath.find('?');
    std::string path = (qmark != std::string::npos) ? fullPath.substr(0, qmark) : fullPath;

    LogDebug(std::string("HTTP request: ") + method + " " + path);

    // ── POST /trade, created Unsent orders, not real orders, so is harmless ───────────────────────────────────────────────────────────
    if (path == "/trade" || path == "/trade/") {
        if (method != "POST") return MakeMethodNotAllowed();
        std::string origin;
        if (HttpGetHeader(rawRequest, "Origin", origin)) {
            return MakeHttpResponse(403, "Forbidden",
                "{\"error\":\"browser-origin requests are not allowed\"}");
        }
        // Extract body: everything after the blank line separating headers from body
        std::string body;
        size_t bodyStart = rawRequest.find("\r\n\r\n");
        if (bodyStart != std::string::npos) body = rawRequest.substr(bodyStart + 4);
        else {
            size_t alt = rawRequest.find("\n\n");
            if (alt != std::string::npos) body = rawRequest.substr(alt + 2);
        }
        return HandlePostTrade(body);
    }

    // ── POST /alerts ──────────────────────────────────────────────────────────
    if (path == "/alerts" || path == "/alerts/") {
        if (method != "POST") return MakeMethodNotAllowed();
        std::string origin;
        if (HttpGetHeader(rawRequest, "Origin", origin)) {
            return MakeHttpResponse(403, "Forbidden",
                "{\"error\":\"browser-origin requests are not allowed\"}");
        }
        return HandlePostAlerts(HttpExtractBody(rawRequest));
    }

    if (method != "GET") return MakeMethodNotAllowed();
    
        // Route: GET /balance
    if (path == "/balance" || path == "/balance/") {
            return HandleGetBalance();
    }

    // Route: GET /positions
    if (path == "/positions" || path == "/positions/") {
        return MakeOk(HandleGetPositions());
    }

    // Route: GET /position/{SYMBOL}
    const std::string positionPrefix = "/position/";
    if (path.size() > positionPrefix.size() && path.substr(0, positionPrefix.size()) == positionPrefix) {
        std::string symbol = path.substr(positionPrefix.size());
        while (!symbol.empty() && symbol.back() == '/') symbol.pop_back();

        if (!symbol.empty()) {
            std::string body = HandleGetPositionBySymbol(symbol);
            if (!body.empty()) return MakeOk(body);
            return MakeNotFound("{\"error\":\"symbol not found\"}");
        }
    }
    
    // Route: GET /chart/year//{SYMBOL}
    const std::string chartYearPrefix = "/chart/year/";
    if (path.size() > chartYearPrefix.size() && path.substr(0, chartYearPrefix.size()) == chartYearPrefix) {
        std::string symbol = path.substr(chartYearPrefix.size());
        while (!symbol.empty() && symbol.back() == '/') symbol.pop_back();
        if (!symbol.empty()) return HandleGetHistory(symbol, "1 Y");
    }

    const std::string chartMonthPrefix = "/chart/month/";
    if (path.size() > chartMonthPrefix.size() && path.substr(0, chartMonthPrefix.size()) == chartMonthPrefix) {
        std::string symbol = path.substr(chartMonthPrefix.size());
        while (!symbol.empty() && symbol.back() == '/') symbol.pop_back();
        if (!symbol.empty()) return HandleGetHistory(symbol, "1 M");
    }

    const std::string chartWeekPrefix = "/chart/week/";
    if (path.size() > chartWeekPrefix.size() && path.substr(0, chartWeekPrefix.size()) == chartWeekPrefix) {
        std::string symbol = path.substr(chartWeekPrefix.size());
        while (!symbol.empty() && symbol.back() == '/') symbol.pop_back();
        if (!symbol.empty()) return HandleGetHistory(symbol, "1 W");
    }

    const std::string chartDayPrefix = "/chart/day/";
    if (path.size() > chartDayPrefix.size() && path.substr(0, chartDayPrefix.size()) == chartDayPrefix) {
        std::string symbol = path.substr(chartDayPrefix.size());
        while (!symbol.empty() && symbol.back() == '/') symbol.pop_back();
        if (!symbol.empty()) return HandleGetHistory(symbol, "1 D");
    }

    // Route: GET /news/today
    if (path == "/news/today" || path == "/news/today/") {
        return MakePlainText(HandleGetNews(1));
    }

    // Route: GET /news/week
    if (path == "/news/week" || path == "/news/week/") {
        return MakePlainText(HandleGetNews(5));
    }

    return MakeNotFound("{\"error\":\"unknown endpoint\"}");
}

// ── Per-connection handler ────────────────────────────────────────────────────

static void HandleHttpClient(SOCKET client) {
    const ULONGLONG deadlineMs = GetTickCount64() + 5000ULL;
    auto updateRecvTimeout = [client, deadlineMs]() -> bool {
        const ULONGLONG now = GetTickCount64();
        if (now >= deadlineMs) return false;
        DWORD remain = static_cast<DWORD>(deadlineMs - now);
        return setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                          reinterpret_cast<const char*>(&remain), sizeof(remain)) != SOCKET_ERROR;
    };

    std::string buf;
    buf.reserve(2048);
    std::string response;
    char tmp[1024];
    size_t searchFrom = 0;
    while (true) {
        if (!updateRecvTimeout()) break;
        int n = recv(client, tmp, sizeof(tmp) - 1, 0);
        if (n <= 0) break;
        buf.append(tmp, n);
        const size_t headEnd = buf.find("\r\n\r\n", searchFrom);
        if (headEnd != std::string::npos) {
            if (headEnd > HTTP_MAX_HEADER_SIZE) {
                response = MakeHttpResponse(431, "Request Header Fields Too Large",
                    "{\"error\":\"request headers too large\"}");
            }
            break;
        }
        searchFrom = buf.size() >= 3 ? buf.size() - 3 : 0;
        if (buf.size() > HTTP_MAX_HEADER_SIZE) {
            response = MakeHttpResponse(431, "Request Header Fields Too Large",
                "{\"error\":\"request headers too large\"}");
            break;
        }
    }

    if (!buf.empty()) {
        if (response.empty()) {
            const size_t requestLineEnd = buf.find("\r\n");
            if (requestLineEnd == std::string::npos) {
                response = MakeHttpResponse(400, "Bad Request",
                    "{\"error\":\"invalid request line\"}");
            } else {
                const size_t methodEnd = buf.find(' ');
                if (methodEnd == std::string::npos || methodEnd > requestLineEnd) {
                    response = MakeHttpResponse(400, "Bad Request",
                        "{\"error\":\"invalid request line\"}");
                } else {
                    const std::string method = buf.substr(0, methodEnd);
                    size_t contentLength = 0;
                    switch (HttpParseRequestFraming(buf, method, contentLength)) {
                    case HttpFramingResult::PayloadTooLarge:
                        response = MakeHttpResponse(413, "Payload Too Large",
                            "{\"error\":\"request body too large\"}");
                        break;
                    case HttpFramingResult::BadRequest:
                        response = MakeHttpResponse(400, "Bad Request",
                            "{\"error\":\"invalid request framing\"}");
                        break;
                    case HttpFramingResult::Ok: {
                        const size_t bodyStart = buf.find("\r\n\r\n") + 4;
                        const size_t expectedSize = bodyStart + contentLength;
                        while (buf.size() < expectedSize) {
                            if (!updateRecvTimeout()) break;
                            int n = recv(client, tmp, sizeof(tmp) - 1, 0);
                            if (n <= 0) break;
                            buf.append(tmp, n);
                        }
                        if (buf.size() < expectedSize) {
                            response = MakeHttpResponse(400, "Bad Request",
                                "{\"error\":\"incomplete request body\"}");
                        } else if (buf.size() > expectedSize) {
                            response = MakeHttpResponse(400, "Bad Request",
                                "{\"error\":\"unexpected data after request body\"}");
                        } else {
                            response = RouteRequest(buf);
                        }
                        break;
                    }
                    }
                }
            }
        }
        HttpSendAll(client, response.data(), response.size());
    }

    closesocket(client);
}

// ── Server loop ───────────────────────────────────────────────────────────────

static void HttpServerLoop() {
    IN_ADDR allowedAddr{};
    const bool hasAllowedAddr = inet_pton(AF_INET, HTTP_ALLOWED_CLIENT_IPV4, &allowedAddr) == 1;
    while (httpRunning.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(httpListenSocket, &readSet);

        timeval tv{ 0, 500000 }; // 500 ms poll interval
        int sel = select(0, &readSet, nullptr, nullptr, &tv);
        if (sel <= 0) continue;

        sockaddr_in peer{};
        int peerSize = sizeof(peer);
        SOCKET client = accept(httpListenSocket,
            reinterpret_cast<sockaddr*>(&peer), &peerSize);
        if (client == INVALID_SOCKET) continue;

        if (!hasAllowedAddr || peer.sin_family != AF_INET ||
            peer.sin_addr.s_addr != allowedAddr.s_addr) {
            LogDebug("HTTP API: rejected connection from non-allowlisted client");
            closesocket(client);
            continue;
        }

        DWORD timeout = 5000;
        if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR ||
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO,
                       reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == SOCKET_ERROR) {
            LogDebug("HTTP API: failed to set client socket timeouts");
            closesocket(client);
            continue;
        }

        bool queued = false;
        {
            std::lock_guard<std::mutex> lock(httpClientQueueMutex);
            if (httpRunning.load() && httpClientQueue.size() < HTTP_CLIENT_QUEUE_LIMIT) {
                httpClientQueue.push(client);
                queued = true;
            }
        }
        if (queued) {
            httpClientQueueCv.notify_one();
        } else {
            static const std::string busyResponse = MakeHttpResponse(
                503, "Service Unavailable", "{\"error\":\"server busy\"}");
            HttpSendAll(client, busyResponse.data(), busyResponse.size());
            closesocket(client);
        }
    }
}

static void HttpClientWorkerLoop() {
    while (true) {
        SOCKET client = INVALID_SOCKET;
        {
            std::unique_lock<std::mutex> lock(httpClientQueueMutex);
            httpClientQueueCv.wait(lock, [] {
                return !httpRunning.load() || !httpClientQueue.empty();
            });
            if (!httpRunning.load()) return;
            client = httpClientQueue.front();
            httpClientQueue.pop();
        }
        try {
            HandleHttpClient(client);
        } catch (...) {
            closesocket(client);
        }
    }
}

// ── Public API ────────────────────────────────────────────────────────────────

static bool HttpServer_Start() {
    if (httpRunning.load() || httpListenSocket != INVALID_SOCKET) return true;
    httpListenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (httpListenSocket == INVALID_SOCKET) return false;

    BOOL yes = TRUE;
    setsockopt(httpListenSocket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
               reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(HTTP_SERVER_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(httpListenSocket,
             reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        closesocket(httpListenSocket);
        httpListenSocket = INVALID_SOCKET;
        return false;
    }

    if (listen(httpListenSocket, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(httpListenSocket);
        httpListenSocket = INVALID_SOCKET;
        return false;
    }

    httpRunning.store(true);
    try {
        for (size_t i = 0; i < HTTP_CLIENT_WORKER_COUNT; ++i)
            httpClientWorkers.emplace_back(HttpClientWorkerLoop);
        httpThread = std::thread(HttpServerLoop);
    } catch (const std::exception& e) {
        LogDebug("HTTP API: failed to start server threads: " + std::string(e.what()));
        httpRunning.store(false);
        closesocket(httpListenSocket);
        httpListenSocket = INVALID_SOCKET;
        httpClientQueueCv.notify_all();
        for (std::thread& worker : httpClientWorkers) {
            if (worker.joinable()) worker.join();
        }
        httpClientWorkers.clear();
        return false;
    }

    LogDebug(std::string("HTTP API listening on 0.0.0.0:") +
             std::to_string(HTTP_SERVER_PORT) + ", allowed client " +
             HTTP_ALLOWED_CLIENT_IPV4);
    return true;
}

static void HttpServer_Stop() {
    httpRunning.store(false);

    if (httpThread.joinable()) {
        httpThread.join();
    }

    if (httpListenSocket != INVALID_SOCKET) {
        closesocket(httpListenSocket);
        httpListenSocket = INVALID_SOCKET;
    }

    {
        std::lock_guard<std::mutex> lock(httpClientQueueMutex);
        while (!httpClientQueue.empty()) {
            closesocket(httpClientQueue.front());
            httpClientQueue.pop();
        }
    }
    httpClientQueueCv.notify_all();
    for (std::thread& worker : httpClientWorkers) {
        if (worker.joinable()) worker.join();
    }
    httpClientWorkers.clear();
}

class HttpServerRAII {
public:
    HttpServerRAII() {
        if (!HttpServer_Start())
            LogDebug("HTTP API: failed to start listener on port " + std::to_string(HTTP_SERVER_PORT));
    }
    ~HttpServerRAII() {
        HttpServer_Stop();
    }
};