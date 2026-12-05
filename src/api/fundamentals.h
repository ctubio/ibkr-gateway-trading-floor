#pragma once

// ═════════════════════════════════════════════════════════════════════════════
// Fundamentals analysis -> OpenClaw gateway (POST /hooks/agent)
// Diamonds context menu "Analyze Fundamentals" sends a prompt for the symbol
// to a fresh OpenClaw run. HTTP runs on a detached worker thread (never blocks
// the UI). The bearer token lives in Windows Credential Manager under
// OPENCLAW_CRED_TARGET, and the host is configured in the Settings window.
// Relies on WinInet, wincred, nlohmann/json (all already in use).
// ═════════════════════════════════════════════════════════════════════════════
static const char*         OPENCLAW_HOOK_PATH   = "/hooks/agent";
static const char*         OPENCLAW_AGENT_ID    = "main";

// Accepts "host", "https://host", or a full URL; returns the bare hostname.
static std::string Fundamentals_NormalizeHost(std::string host) {
    size_t b = host.find_first_not_of(" \t\r\n");
    size_t e = host.find_last_not_of(" \t\r\n");
    host = (b == std::string::npos) ? std::string() : host.substr(b, e - b + 1);
    for (const char* scheme : { "https://", "http://" })
        if (host.rfind(scheme, 0) == 0) { host.erase(0, strlen(scheme)); break; }
    size_t slash = host.find('/');
    if (slash != std::string::npos) host.erase(slash);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host.erase(colon);
    return host;
}

static bool Fundamentals_HttpPost(const std::string& host, INTERNET_PORT port,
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
    HINTERNET hReq = HttpOpenRequestA(hConn, "POST", OPENCLAW_HOOK_PATH, NULL, NULL, NULL, reqFlags, 0);
    bool ok = false;
    if (hReq) {
        std::string headers = "Content-Type: application/json\r\nAuthorization: Bearer " + token + "\r\n";
        if (HttpSendRequestA(hReq, headers.c_str(), (DWORD)headers.size(),
                             (LPVOID)body.data(), (DWORD)body.size())) {
            DWORD len = sizeof(status);
            status = 0;
            HttpQueryInfoA(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, NULL);
            char chunk[2048]; DWORD n = 0;
            while (InternetReadFile(hReq, chunk, sizeof(chunk), &n) && n > 0) response.append(chunk, n);
            ok = true;
        }
        InternetCloseHandle(hReq);
    }
    InternetCloseHandle(hConn);
    InternetCloseHandle(hInet);
    return ok;
}

// Entry point: call from the UI thread (Diamonds context menu).
static void Fundamentals_Analyze(HWND hWnd, const std::string& rawSymbol) {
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
    if (host.empty() || openclawPort < 1 || openclawPort > 65535 ||
        !Credentials_LoadSecret(OPENCLAW_CRED_TARGET, token) || token.empty()) {
        MessageBoxA(hWnd,
            "OpenClaw is not configured.\n\nOpen Settings and fill in the Host, Port and Token under \"Openclaw Hook\".",
            "Analyze Fundamentals", MB_ICONINFORMATION);
        return;
    }
    const INTERNET_PORT port = (INTERNET_PORT)openclawPort;

    json payload;
    payload["message"]   = "Please analyze the fundamentals of $" + symbol +
                           " using the mcp of ibkr and the market-api skill.";
    payload["name"]      = "Fundamentals";
    payload["agentId"]   = OPENCLAW_AGENT_ID;
    // Unique key => brand-new session per click. Requires hooks.allowRequestSessionKey
    // + allowedSessionKeyPrefixes ["hook:"]; delete this line if not enabled.
    payload["sessionKey"] = std::format("hook:fundamentals:{}:{}", symbol, GetTickCount64());
    payload["wakeMode"]  = "now";
    payload["deliver"]   = false;
    std::string body = payload.dump(-1, ' ', false, json::error_handler_t::replace);

    try {
        std::thread([symbol, host, port, token, body]() {
            try {
                std::string resp; DWORD status = 0;
                if (!Fundamentals_HttpPost(host, port, token, body, resp, status))
                    LogDebug(std::format("OpenClaw: could not reach {}:{}", host, (int)port));
                else if (status == 200 || status == 202)
                    LogDebug("OpenClaw: fundamentals analysis for " + symbol + " submitted.");
                else
                    LogDebug(std::format("OpenClaw: HTTP {} for {}: {}", status, symbol, resp.substr(0, 300)));
            } catch (const std::exception& e) {
                LogDebug(std::string("OpenClaw request failed: ") + e.what());
            } catch (...) {
                LogDebug("OpenClaw request failed (unknown error).");
            }
        }).detach();
    } catch (const std::exception& e) {
        LogDebug(std::string("OpenClaw: could not start request thread: ") + e.what());
    }
}
