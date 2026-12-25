#pragma once

// ═════════════════════════════════════════════════════════════════════════════
// Fundamentals analysis -> OpenClaw gateway (POST /hooks/fundamentals)
// Diamonds context menu "View Fundamentals" sends the symbol to the mapped
// OpenClaw hook. HTTP runs on a detached worker thread (never blocks
// the UI). The bearer token lives in Windows Credential Manager under
// OPENCLAW_CRED_TARGET, and the host is configured in the Settings window.
// Relies on WinInet, wincred, nlohmann/json (all already in use).
// ═════════════════════════════════════════════════════════════════════════════
static const char*         OPENCLAW_HOOK_PATH   = "/hooks/fundamentals";
static const char*         OPENCLAW_ALERTS_HOOK_PATH = "/hooks/alerts";
static const INTERNET_PORT OPENCLAW_HOOK_PORT   = 443;

// Accepts "host", "https://host", or a full URL; returns the bare hostname.
static std::string Fundamentals_NormalizeHost(std::string host) {
    size_t b = host.find_first_not_of(" \t\r\n");
    size_t e = host.find_last_not_of(" \t\r\n");
    host = (b == std::string::npos) ? std::string() : host.substr(b, e - b + 1);
    std::string hostLower = host;
    std::transform(hostLower.begin(), hostLower.end(), hostLower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (hostLower.rfind("https://", 0) == 0) host.erase(0, 8);
    else if (hostLower.rfind("http://", 0) == 0) host.erase(0, 7);
    size_t cut = host.find_first_of("/?#");
    if (cut != std::string::npos) host.erase(cut);
    if (!host.empty() && host.front() != '[') {
        size_t colon = host.find(':');
        if (colon != std::string::npos) host.erase(colon);
    }
    return host;
}

static bool Fundamentals_HttpPost(const std::string& host, INTERNET_PORT port,
                                  const std::string& path,
                                  const std::string& token, const std::string& body,
                                  std::string& response, DWORD& status) {
    HINTERNET hInet = InternetOpenA("TradingFloor/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hInet) return false;
    DWORD connectTimeout = 5000, timeout = 30000;
    InternetSetOptionA(hInet, INTERNET_OPTION_CONNECT_TIMEOUT, &connectTimeout, sizeof(connectTimeout));
    InternetSetOptionA(hInet, INTERNET_OPTION_SEND_TIMEOUT,    &timeout, sizeof(timeout));
    InternetSetOptionA(hInet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));

    HINTERNET hConn = InternetConnectA(hInet, host.c_str(), port, NULL, NULL,
                                       INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConn) { InternetCloseHandle(hInet); return false; }

    DWORD reqFlags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_UI;
    if (port == INTERNET_DEFAULT_HTTPS_PORT) reqFlags |= INTERNET_FLAG_SECURE;
    HINTERNET hReq = HttpOpenRequestA(hConn, "POST", path.c_str(), NULL, NULL, NULL, reqFlags, 0);
    bool ok = false;
    if (hReq) {
        if (token.find_first_of("\r\n") == std::string::npos) {
            std::string headers = "Content-Type: application/json\r\nAuthorization: Bearer " + token + "\r\n";
            if (HttpSendRequestA(hReq, headers.c_str(), (DWORD)headers.size(),
                                 (LPVOID)body.data(), (DWORD)body.size())) {
                DWORD len = sizeof(status);
                status = 0;
                if (!HttpQueryInfoA(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, NULL))
                    status = 0;
                constexpr size_t MAX_RESP_BYTES = 64 * 1024;
                char chunk[2048]; DWORD n = 0;
                while (response.size() < MAX_RESP_BYTES && InternetReadFile(hReq, chunk, sizeof(chunk), &n) && n > 0) {
                    const size_t remain = MAX_RESP_BYTES - response.size();
                    response.append(chunk, std::min<size_t>(n, remain));
                }
                ok = true;
            }
        }
        InternetCloseHandle(hReq);
    }
    InternetCloseHandle(hConn);
    InternetCloseHandle(hInet);
    return ok;
}

// Shared implementation: posts {"symbol": ...} to the given OpenClaw hook path.
// Call from the UI thread.
static void OpenClaw_PostSymbol(HWND hWnd, const std::string& rawSymbol,
                               const std::string& hookPath,
                               const char* uiTitle, const std::string& logLabel) {
    // Same symbol rules as the HTTP server / history endpoints.
    std::string symbol = rawSymbol;
    if (symbol.empty() || symbol.size() > 16) return;
    for (char& c : symbol) {
        const unsigned char v = (unsigned char)c;
        if (!std::isalnum(v) && v != '.' && v != '-') return;
        c = (char)std::toupper(v);
    }

    const std::string host = Fundamentals_NormalizeHost(openclawHost);
    std::string token;
    if (host.empty() ||
        !Credentials_LoadSecret(OPENCLAW_CRED_TARGET, token) || token.empty()) {
        MessageBoxA(hWnd,
            "OpenClaw is not configured.\n\nOpen Settings and fill in the Host and Token under \"Openclaw Hook\".",
            uiTitle, MB_ICONINFORMATION);
        return;
    }

    json payload;
    payload["symbol"] = symbol;
    std::string body = payload.dump(-1, ' ', false, json::error_handler_t::replace);

    try {
        std::thread([symbol, host, token, body, hookPath, logLabel]() {
            try {
                std::string resp; DWORD status = 0;
                if (!Fundamentals_HttpPost(host, OPENCLAW_HOOK_PORT, hookPath, token, body, resp, status)) {
                    if (!appShuttingDown) LogDebug(std::format("OpenClaw: could not reach {}:{}", host, (int)OPENCLAW_HOOK_PORT));
                } else if (status == 200 || status == 202) {
                    if (!appShuttingDown) LogDebug("OpenClaw: " + logLabel + " for " + symbol + " submitted.");
                } else {
                    if (!appShuttingDown) LogDebug(std::format("OpenClaw: HTTP {} for {} ({}): {}", status, symbol, hookPath, resp.substr(0, 300)));
                }
            } catch (const std::exception& e) {
                if (!appShuttingDown) LogDebug(std::string("OpenClaw request failed: ") + e.what());
            } catch (...) {
                if (!appShuttingDown) LogDebug("OpenClaw request failed (unknown error).");
            }
        }).detach();
    } catch (const std::exception& e) {
        LogDebug(std::string("OpenClaw: could not start request thread: ") + e.what());
    }
}

// Diamonds context menu "View Fundamentals" -> POST /hooks/fundamentals
static void Fundamentals_Analyze(HWND hWnd, const std::string& rawSymbol) {
    OpenClaw_PostSymbol(hWnd, rawSymbol, OPENCLAW_HOOK_PATH,
                        "View Fundamentals", "fundamentals analysis");
}

// Diamonds context menu "Set Alerts from Fundamentals" -> POST /hooks/alerts
static void Fundamentals_EditAlerts(HWND hWnd, const std::string& rawSymbol) {
    OpenClaw_PostSymbol(hWnd, rawSymbol, OPENCLAW_ALERTS_HOOK_PATH,
                        "Set Alerts from Fundamentals", "alerts analysis");
}
