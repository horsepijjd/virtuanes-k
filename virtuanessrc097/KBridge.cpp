// libcurl (certificate store fallback and a CACERT.PEM download for Matterbridge's HTTPS relay) is not part of the Win32s build.
#if defined(VNK_WOLFSSL) && !defined(VNK_W32S)
#define VNK_CURL
#endif
#ifdef VNK_CURL
#include <winsock2.h>
#endif
#include "KBridge.h"

#include <windowsx.h>
#include <wininet.h>
#include <process.h>
#include <stdio.h>
#include <string.h>
#include <deque>
#include <vector>
#include "App.h"
#include "KEntropy.h"
#include "VirtuaNESres.h"

#ifdef VNK_CURL
#include <curl/curl.h>
#include <wolfssl/options.h>
#include "KCa.h"
#include "Config.h"
#endif

namespace {
const char section[] = "Matterbridge";
const DWORD timeout = 2500;
const size_t maxResponse = 512 * 1024;
const size_t maxQueue = 32;
const DWORD pollInterval = 750;

struct Settings {
    Settings() : enabled(false), relayGuests(false) {}
    bool enabled, relayGuests;
    std::string endpoint, token, gateway, nickname;
};

struct Endpoint {
    std::string host;
    INTERNET_PORT port;
    bool secure;
};

struct Message {
    std::string gateway, username, text, event, userid;
};

class Lock {
public:
    explicit Lock(CRITICAL_SECTION& cs) : section(cs) { EnterCriticalSection(&section); }
    ~Lock() { LeaveCriticalSection(&section); }
private:
    CRITICAL_SECTION& section;
};

class InternetApi {
public:
#if _MSC_VER <= 1200
    typedef DWORD Context;
#else
    typedef DWORD_PTR Context;
#endif
    typedef BOOL (WINAPI *CrackUrl)(LPCSTR, DWORD, DWORD, LPURL_COMPONENTSA);
    typedef HINTERNET (WINAPI *Open)(LPCSTR, DWORD, LPCSTR, LPCSTR, DWORD);
    typedef HINTERNET (WINAPI *Connect)(HINTERNET, LPCSTR, INTERNET_PORT, LPCSTR, LPCSTR, DWORD, DWORD, Context);
    typedef HINTERNET (WINAPI *OpenRequest)(HINTERNET, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR*, DWORD, Context);
    typedef BOOL (WINAPI *SendRequest)(HINTERNET, LPCSTR, DWORD, LPVOID, DWORD);
    typedef BOOL (WINAPI *QueryInfo)(HINTERNET, DWORD, LPVOID, LPDWORD, LPDWORD);
    typedef BOOL (WINAPI *SetOption)(HINTERNET, DWORD, LPVOID, DWORD);
    typedef BOOL (WINAPI *Read)(HINTERNET, LPVOID, DWORD, LPDWORD);
    typedef BOOL (WINAPI *Close)(HINTERNET);

    InternetApi() : module(WinNetSystemLibrary("wininet.dll")),
        crackUrl(reinterpret_cast<CrackUrl>(Resolve("InternetCrackUrlA"))),
        open(reinterpret_cast<Open>(Resolve("InternetOpenA"))),
        connect(reinterpret_cast<Connect>(Resolve("InternetConnectA"))),
        openRequest(reinterpret_cast<OpenRequest>(Resolve("HttpOpenRequestA"))),
        sendRequest(reinterpret_cast<SendRequest>(Resolve("HttpSendRequestA"))),
        queryInfo(reinterpret_cast<QueryInfo>(Resolve("HttpQueryInfoA"))),
        setOption(reinterpret_cast<SetOption>(Resolve("InternetSetOptionA"))),
        read(reinterpret_cast<Read>(Resolve("InternetReadFile"))),
        close(reinterpret_cast<Close>(Resolve("InternetCloseHandle"))) {}
    ~InternetApi() { if (module) FreeLibrary(module); }
    bool Ready() const { return crackUrl && open && connect && openRequest && sendRequest && queryInfo && setOption && read && close; }

private:
    FARPROC Resolve(const char* name) const {
        return module ? GetProcAddress(module, name) : NULL;
    }
    InternetApi(const InternetApi&);
    InternetApi& operator=(const InternetApi&);
    HMODULE module;

public:
    CrackUrl crackUrl;
    Open open;
    Connect connect;
    OpenRequest openRequest;
    SendRequest sendRequest;
    QueryInfo queryInfo;
    SetOption setOption;
    Read read;
    Close close;
};

class InternetHandle {
public:
    InternetHandle(const InternetApi& api, HINTERNET value) : handle(value), close(api.close) {}
    ~InternetHandle() { if (handle) close(handle); }
    HINTERNET handle;
private:
    InternetHandle(const InternetHandle&);
    InternetHandle& operator=(const InternetHandle&);
    InternetApi::Close close;
};

CRITICAL_SECTION bridgeLock;
Settings settings;
KBridgeMode mode = KBridgeSuspended;
bool guestRelayAnnounced = false;
DWORD revision = 0;
HANDLE worker = NULL, wake = NULL, stop = NULL;
std::deque<Message> outgoing;
std::deque<std::string> incoming;
const char* status = "Disabled";

std::string Convert(const std::string& value, UINT from, UINT to) {
    if (value.empty()) return value;
    const int length = static_cast<int>(value.size());
    int count = MultiByteToWideChar(from, 0, value.data(), length, NULL, 0);
    if (!count) return "";
    std::vector<WCHAR> wide(count);
    if (!MultiByteToWideChar(from, 0, value.data(), length, &wide[0], count)) return "";
    int size = WideCharToMultiByte(to, 0, &wide[0], count, NULL, 0, NULL, NULL);
    if (!size) return "";
    std::vector<char> converted(size);
    if (!WideCharToMultiByte(to, 0, &wide[0], count, &converted[0], size, NULL, NULL)) return "";
    return std::string(&converted[0], size);
}

std::string Quote(const std::string& value) {
    const char hex[] = "0123456789abcdef";
    std::string result("\"");
    for (size_t i = 0; i < value.size(); ++i) {
        unsigned char c = value[i];
        if (c == '"' || c == '\\') result += '\\';
        if (c < 32) {
            result += "\\u00";
            result += hex[c >> 4];
            result += hex[c & 15];
        } else result += static_cast<char>(c);
    }
    return result + '"';
}

// Matterbridge sends an array of message objects. Nested metadata is skipped.
class Json {
public:
    explicit Json(const std::string& input) : pos(input.c_str()) {}

    bool Take(char c) {
        while (*pos && strchr(" \r\n\t", *pos)) ++pos;
        if (*pos != c) return false;
        ++pos;
        return true;
    }

    bool String(std::string& out) {
        if (!Take('"')) return false;
        out.erase();
        while (*pos) {
            unsigned char c = *pos++;
            if (c == '"') return true;
            if (c < 32) return false;
            if (c != '\\') {
                out += static_cast<char>(c);
                continue;
            }
            if (!*pos) return false;
            switch (*pos++) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                WCHAR wide[2];
                if (!Hex(wide[0])) return false;
                int count = 1;
                if (wide[0] >= 0xd800 && wide[0] <= 0xdbff) {
                    if (strncmp(pos, "\\u", 2)) return false;
                    pos += 2;
                    if (!Hex(wide[1]) || wide[1] < 0xdc00 || wide[1] > 0xdfff) return false;
                    count = 2;
                } else if (wide[0] >= 0xdc00 && wide[0] <= 0xdfff) return false;
                char utf8[8];
                int bytes = WideCharToMultiByte(CP_UTF8, 0, wide, count, utf8, sizeof(utf8), NULL, NULL);
                if (!bytes) return false;
                out.append(utf8, bytes);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    bool Read(std::vector<Message>& messages) {
        if (!Take('[')) return false;
        if (!Take(']')) {
            do {
                Message message;
                if (!Object(&message, 16)) return false;
                messages.push_back(message);
                if (Take(']')) break;
                if (!Take(',')) return false;
            } while (true);
        }
        return Take('\0');
    }
private:
    const char* pos;

    bool Hex(WCHAR& value) {
        value = 0;
        for (int i = 0; i < 4; ++i) {
            if (!*pos) return false;
            char c = *pos++;
            int digit;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
            else return false;
            value = static_cast<WCHAR>((value << 4) | digit);
        }
        return true;
    }

    bool Object(Message* message, int depth) {
        if (!Take('{')) return false;
        if (Take('}')) return true;
        do {
            std::string key;
            if (!String(key) || !Take(':')) return false;
            std::string* value = NULL;
            if (message) {
                if (key == "gateway") value = &message->gateway;
                else if (key == "username") value = &message->username;
                else if (key == "text") value = &message->text;
                else if (key == "event") value = &message->event;
                else if (key == "userid") value = &message->userid;
            }
            if (!(value ? String(*value) : Skip(depth - 1))) return false;
            if (Take('}')) return true;
        } while (Take(','));
        return false;
    }

    bool Skip(int depth) {
        if (!depth) return false;
        while (*pos && strchr(" \r\n\t", *pos)) ++pos;
        if (*pos == '{') return Object(NULL, depth);
        if (Take('[')) {
            if (Take(']')) return true;
            do {
                if (!Skip(depth - 1)) return false;
                if (Take(']')) return true;
            } while (Take(','));
            return false;
        }
        if (*pos == '"') {
            std::string unused;
            return String(unused);
        }
        const char* first = pos;
        while (*pos && !strchr(",]} \r\n\t", *pos)) ++pos;
        return pos != first;
    }
};

bool ParseEndpoint(const std::string& url, Endpoint& endpoint, const InternetApi& api) {
    if (url.find_first_of(" \r\n\t?#@\\") != std::string::npos) return false;
    if (!api.Ready()) {
#ifdef VNK_CURL
        CURLU* parsed = curl_url();
        if (!parsed) return false;
        char* scheme = NULL;
        char* path = NULL;
        const bool valid = curl_url_set(parsed, CURLUPART_URL, url.c_str(), CURLU_PATH_AS_IS) == CURLUE_OK &&
            curl_url_get(parsed, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK &&
            (!strcmp(scheme, "http") || !strcmp(scheme, "https")) &&
            curl_url_get(parsed, CURLUPART_PATH, &path, 0) == CURLUE_OK && !strcmp(path, "/");
        endpoint.secure = valid && !strcmp(scheme, "https");
        curl_free(path);
        curl_free(scheme);
        curl_url_cleanup(parsed);
        return valid;
#else
        return false;
#endif
    }
    URL_COMPONENTSA parts = { sizeof(parts) };
    parts.dwHostNameLength = parts.dwUrlPathLength = 1;
    if (!api.crackUrl(url.c_str(), 0, 0, &parts)) return false;
    if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) return false;
    if (!parts.dwHostNameLength || !parts.nPort ||
        (parts.dwUrlPathLength && (parts.dwUrlPathLength != 1 || *parts.lpszUrlPath != '/'))) return false;
    endpoint.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    endpoint.port = parts.nPort;
    endpoint.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    return true;
}

#ifdef VNK_CURL
CURLcode BridgeRoots(CURL*, void* context, void*) {
    return KLoadRoots(static_cast<WOLFSSL_CTX*>(context), 1, Config.netplay.nKRootUpdate) ?
        CURLE_OK : CURLE_SSL_CACERT_BADFILE;
}

size_t BridgeResponse(char* bytes, size_t size, size_t count, void* data) {
    std::string& response = *static_cast<std::string*>(data);
    if (!size || count > (maxResponse - response.size()) / size) return 0;
    response.append(bytes, size * count);
    return size * count;
}

bool CurlRequest(const Settings& current, const char* path, const std::string* body, std::string& response, bool secure) {
    if (!KNetTlsReady() || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return false;
    struct RequestHandle {
        RequestHandle() : curl(curl_easy_init()), headers(NULL) {}
        ~RequestHandle() {
            if (curl) curl_easy_cleanup(curl);
            curl_slist_free_all(headers);
            curl_global_cleanup();
        }
        bool AddHeader(const std::string& header) {
            curl_slist* added = curl_slist_append(headers, header.c_str());
            if (!added) return false;
            headers = added;
            return true;
        }
        CURL* curl;
        curl_slist* headers;
    } request;
    CURL* curl = request.curl;
    if (!curl || (!current.token.empty() && !request.AddHeader("Authorization: Bearer " + current.token)) ||
        (body && !request.AddHeader("Content-Type: application/json"))) return false;
    std::string url = current.endpoint;
    if (url[url.size() - 1] == '/') url.resize(url.size() - 1);
    url += path;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, secure ? "https" : "http");
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_PATH_AS_IS, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout));
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "VirtuaNES-K Matterbridge");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, request.headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, BridgeResponse);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    if (secure) {
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_3 | CURL_SSLVERSION_MAX_TLSv1_3);
        curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
        curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
        curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, BridgeRoots);
    }
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
    }
    long code = 0;
    return curl_easy_perform(curl) == CURLE_OK &&
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK && code >= 200 && code < 300 &&
        (body || response.find('\0') == std::string::npos);
}
#endif

bool Request(const InternetApi& api, const Settings& current, const char* path,
             const std::string* body, std::string& response) {
    Endpoint endpoint;
    if (!ParseEndpoint(current.endpoint, endpoint, api)) return false;
#ifdef VNK_CURL
    if (!api.Ready() || (endpoint.secure && (Config.netplay.bKManagedRoots || !WinNetLoadRoots(NULL))))
        return CurlRequest(current, path, body, response, endpoint.secure);
#endif
    InternetHandle session(api, api.open("VirtuaNES-K Matterbridge", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0));
    if (!session.handle) return false;
    DWORD limit = timeout;
    api.setOption(session.handle, INTERNET_OPTION_CONNECT_TIMEOUT, &limit, sizeof(limit));
    api.setOption(session.handle, INTERNET_OPTION_SEND_TIMEOUT, &limit, sizeof(limit));
    api.setOption(session.handle, INTERNET_OPTION_RECEIVE_TIMEOUT, &limit, sizeof(limit));
    InternetHandle connection(api, api.connect(session.handle, endpoint.host.c_str(), endpoint.port,
                                             NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0));
    if (!connection.handle) return false;
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_AUTO_REDIRECT |
                  INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_AUTH | INTERNET_FLAG_NO_UI;
    if (endpoint.secure) flags |= INTERNET_FLAG_SECURE;
    InternetHandle request(api, api.openRequest(connection.handle, body ? "POST" : "GET", path, NULL, NULL, NULL, flags, 0));
    if (!request.handle) return false;
    std::string headers;
    if (!current.token.empty()) headers = "Authorization: Bearer " + current.token + "\r\n";
    if (body) headers += "Content-Type: application/json\r\n";
    if (!api.sendRequest(request.handle, headers.c_str(), static_cast<DWORD>(headers.size()),
                          body ? const_cast<char*>(body->data()) : NULL,
                          body ? static_cast<DWORD>(body->size()) : 0)) return false;
    DWORD code = 0, size = sizeof(code);
    if (!api.queryInfo(request.handle, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &size, NULL) ||
        code < 200 || code >= 300) return false;
    if (body) return true;
    char data[4096];
    DWORD received;
    DWORD started = GetTickCount();
    do {
        if (!api.read(request.handle, data, sizeof(data), &received) ||
            response.size() + received > maxResponse || GetTickCount() - started > timeout) return false;
        response.append(data, received);
    } while (received);
    return response.find('\0') == std::string::npos;
}

std::string ChatLine(const Message& message) {
    std::string username = Convert(message.username, CP_UTF8, CP_ACP);
    std::string text = Convert(message.text, CP_UTF8, CP_ACP);
    if (username.size() > 32) username.resize(32);
    if (text.size() > 160) text.resize(160);
    for (size_t i = 0; i < username.size(); ++i) {
        if (static_cast<unsigned char>(username[i]) < 32 || username[i] == 127) username[i] = ' ';
    }
    for (size_t j = 0; j < text.size(); ++j) {
        if (static_cast<unsigned char>(text[j]) < 32 || text[j] == 127) text[j] = ' ';
    }
    if (text.find_first_not_of(' ') == std::string::npos) return "";
    return "[MB] " + username + ": " + text;
}

unsigned __stdcall Run(void*) {
    InternetApi api;
    HANDLE events[] = { stop, wake };
    char marker[64];
    sprintf(marker, "virtuanes-%lu-%lu", GetCurrentProcessId(), GetTickCount());
    DWORD lastPoll = GetTickCount() - pollInterval;
    DWORD lastRevision = 0;
    DWORD wait = INFINITE;
    bool sendFailed = false;
    while (WaitForMultipleObjects(2, events, FALSE, wait) != WAIT_OBJECT_0) {
        Settings current;
        Message message;
        DWORD generation;
        bool poll, send;
        {
            Lock lock(bridgeLock);
            if (!settings.enabled || mode == KBridgeSuspended) {
                wait = INFINITE;
                continue;
            }
            generation = revision;
            poll = generation != lastRevision || GetTickCount() - lastPoll >= pollInterval;
            send = !poll && !outgoing.empty();
            if (send) {
                message = outgoing.front();
                outgoing.pop_front();
            }
            if (poll || send) current = settings;
        }
        if (poll) {
            if (lastRevision != generation) sendFailed = false;
            lastRevision = generation;
            std::string body;
            std::vector<Message> messages;
            bool ok = Request(api, current, "/api/messages", NULL, body) && Json(body).Read(messages);
            lastPoll = GetTickCount();
            Lock lock(bridgeLock);
            if (revision == generation) {
                status = !ok ? "Cannot read from Matterbridge" :
                    sendFailed ? "Connected. Last send failed." : "Connected";
                for (size_t i = 0; ok && i < messages.size() && incoming.size() < maxQueue; ++i) {
                    const Message& entry = messages[i];
                    if (entry.gateway != current.gateway || !entry.event.empty() || entry.userid == marker) continue;
                    std::string line = ChatLine(entry);
                    if (!line.empty()) incoming.push_back(line);
                }
            }
            wait = 0;
        } else if (send) {
            std::string body = "{\"gateway\":" + Quote(current.gateway) +
                ",\"username\":" + Quote(message.username) + ",\"text\":" + Quote(message.text) +
                ",\"userid\":" + Quote(marker) + "}";
            std::string response;
            sendFailed = !Request(api, current, "/api/message", &body, response);
            if (sendFailed) {
                Lock lock(bridgeLock);
                if (revision == generation) status = "Cannot send to Matterbridge";
            }
            wait = 0;
        } else wait = 100;
    }
    return 0;
}

void ResetQueues() {
    ++revision;
    incoming.clear();
    outgoing.clear();
    status = !worker ? "Bridge worker unavailable" : !settings.enabled ? "Disabled" :
        mode == KBridgeSuspended ? "Available offline or as native netplay host" : "Connecting...";
    if (wake) SetEvent(wake);
}

std::string ProfileFile() {
    return std::string(CApp::GetModulePath()) + VNK_INI_FILE;
}

std::string Profile(const char* file, const char* key, const char* fallback = "") {
    char value[512];
    GetPrivateProfileStringA(section, key, fallback, value, sizeof(value), file);
    return value;
}

std::string ReadEdit(HWND dlg, int id) {
    char value[512];
    GetDlgItemTextA(dlg, id, value, sizeof(value));
    return value;
}

void UpdateStatus(HWND dlg) {
    Lock lock(bridgeLock);
    SetDlgItemTextA(dlg, IDC_K_BRIDGE_STATUS, status);
}

KDialogResult CALLBACK DialogProc(HWND dlg, UINT msg, WPARAM wParam, LPARAM) {
    if (msg == WM_INITDIALOG) {
        Settings current;
        {
            Lock lock(bridgeLock);
            current = settings;
        }
        SendDlgItemMessage(dlg, IDC_K_BRIDGE_URL, EM_LIMITTEXT, 255, 0);
        SendDlgItemMessage(dlg, IDC_K_BRIDGE_TOKEN, EM_LIMITTEXT, 255, 0);
        SendDlgItemMessage(dlg, IDC_K_BRIDGE_GATEWAY, EM_LIMITTEXT, 64, 0);
        SendDlgItemMessage(dlg, IDC_K_BRIDGE_NICK, EM_LIMITTEXT, 32, 0);
        CheckDlgButton(dlg, IDC_K_BRIDGE_ENABLE, current.enabled ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(dlg, IDC_K_BRIDGE_GUESTS, current.relayGuests ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextA(dlg, IDC_K_BRIDGE_URL, current.endpoint.c_str());
        SetDlgItemTextA(dlg, IDC_K_BRIDGE_GATEWAY, current.gateway.c_str());
        SetDlgItemTextA(dlg, IDC_K_BRIDGE_TOKEN, current.token.c_str());
        SetDlgItemTextA(dlg, IDC_K_BRIDGE_NICK, current.nickname.c_str());
        UpdateStatus(dlg);
        SetTimer(dlg, 1, 400, NULL);
        return TRUE;
    }
    if (msg == WM_TIMER) {
        UpdateStatus(dlg);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wParam) != IDOK) return FALSE;
    Settings current;
    current.enabled = IsDlgButtonChecked(dlg, IDC_K_BRIDGE_ENABLE) == BST_CHECKED;
    current.relayGuests = IsDlgButtonChecked(dlg, IDC_K_BRIDGE_GUESTS) == BST_CHECKED;
    current.endpoint = ReadEdit(dlg, IDC_K_BRIDGE_URL);
    current.token = ReadEdit(dlg, IDC_K_BRIDGE_TOKEN);
    current.gateway = ReadEdit(dlg, IDC_K_BRIDGE_GATEWAY);
    current.nickname = ReadEdit(dlg, IDC_K_BRIDGE_NICK);
    Endpoint endpoint;
    InternetApi api;
    if (current.enabled && (!ParseEndpoint(current.endpoint, endpoint, api) || current.gateway.empty() ||
        current.token.find_first_of(" \r\n\t") != std::string::npos)) {
        MessageBoxA(dlg, "Enter an HTTP or HTTPS API URL and a gateway name. The optional token cannot contain whitespace.",
                    "Matterbridge", MB_OK | MB_ICONWARNING);
        return TRUE;
    }
    {
        Lock lock(bridgeLock);
        settings = current;
        ResetQueues();
    }
    const std::string profile = ProfileFile();
    const char* file = profile.c_str();
    const BOOL saved = WritePrivateProfileStringA(section, "URL", current.endpoint.c_str(), file) &&
        WritePrivateProfileStringA(section, "Token", current.token.c_str(), file) &&
        WritePrivateProfileStringA(section, "Gateway", current.gateway.c_str(), file) &&
        WritePrivateProfileStringA(section, "Nickname", current.nickname.c_str(), file) &&
        WritePrivateProfileStringA(section, "RelayGuests", current.relayGuests ? "1" : "0", file) &&
        WritePrivateProfileStringA(section, "Enabled", current.enabled ? "1" : "0", file);
    if (!saved) MessageBoxA(dlg, "Settings applied for this session. Could not save them to the emulator profile.",
                            "Matterbridge", MB_OK | MB_ICONWARNING);
    EndDialog(dlg, IDOK);
    return TRUE;
}
}

void KBridgeStart() {
    InitializeCriticalSection(&bridgeLock);
    const std::string profile = ProfileFile();
    const char* file = profile.c_str();
    settings.endpoint = Profile(file, "URL", "http://127.0.0.1:4242");
    settings.token = Profile(file, "Token");
    settings.gateway = Profile(file, "Gateway");
    settings.nickname = Profile(file, "Nickname", "Player");
    settings.enabled = GetPrivateProfileIntA(section, "Enabled", 0, file) != 0;
    settings.relayGuests = GetPrivateProfileIntA(section, "RelayGuests", 0, file) != 0;
    wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    stop = CreateEvent(NULL, TRUE, FALSE, NULL);
#ifdef VNK_W32S
    // Matterbridge needs WinINet, which Win32s and Windows NT 3.1 do not have: the relay stays off.
    if (false) {
#else
    if (wake && stop) {
#endif
        unsigned id;
#ifndef VNK_W32S
        worker = reinterpret_cast<HANDLE>(_beginthreadex(NULL, 0, Run, NULL, 0, &id));
#endif
    }
    KBridgeSetMode(KBridgeOffline);
}

void KBridgeStop() {
    if (worker) {
        SetEvent(stop);
        WaitForSingleObject(worker, INFINITE);
        CloseHandle(worker);
        worker = NULL;
    }
    if (wake) CloseHandle(wake);
    if (stop) CloseHandle(stop);
    DeleteCriticalSection(&bridgeLock);
}

bool KBridgeDialog(HWND owner) {
    return DialogBoxParam(CApp::GetInstance(), MAKEINTRESOURCE(IDD_K_BRIDGE), owner, DialogProc, 0) == IDOK;
}

void KBridgeSetMode(KBridgeMode next) {
    Lock lock(bridgeLock);
    if (next != mode) {
        mode = next;
        guestRelayAnnounced = false;
        ResetQueues();
    }
}

bool KBridgeEnabled(KBridgeMode expected) {
    Lock lock(bridgeLock);
    return worker && mode == expected && settings.enabled;
}

bool KBridgeSend(KBridgeMode expected, const char* nickname, const std::string& text, bool fromGuest) {
    Lock lock(bridgeLock);
    if (!worker || mode != expected || !settings.enabled || outgoing.size() >= maxQueue) return false;
    if (fromGuest && (mode != KBridgeHost || !settings.relayGuests)) return false;
    Message message;
    message.username = Convert(nickname ? nickname : settings.nickname, CP_ACP, CP_UTF8);
    if (message.username.empty()) message.username = "Player";
    message.text = Convert(text, CP_ACP, CP_UTF8);
    if (message.text.empty()) return false;
    outgoing.push_back(message);
    SetEvent(wake);
    return true;
}

bool KBridgeReceive(KBridgeMode expected, std::string& line) {
    Lock lock(bridgeLock);
    if (mode != expected) return false;
    const bool relayGuests = worker && mode == KBridgeHost && settings.enabled && settings.relayGuests;
    if (mode == KBridgeHost && guestRelayAnnounced != relayGuests) {
        guestRelayAnnounced = relayGuests;
        line = relayGuests ? "[MB] Guest chat is now relayed to Matterbridge." :
                            "[MB] Guest chat relay is off.";
        return true;
    }
    if (incoming.empty()) return false;
    line.swap(incoming.front());
    incoming.pop_front();
    return true;
}

std::string KBridgeOfflineName() {
    Lock lock(bridgeLock);
    return settings.nickname.empty() ? "Player" : settings.nickname;
}
