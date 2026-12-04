/*
 * UsbFsBridge.cpp — USB CDC File, Config & API Key Bridge for AbsolutOS.
 */
#include "UsbFsBridge.h"
#include "FileSystem.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef ARDUINO
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#endif

namespace usb {

namespace {

bool        s_active   = false;
uint32_t    s_cmdCount = 0;
std::string s_lastCmd  = "Ready";

void usbPrint(const std::string& s) {
#ifdef ARDUINO
    Serial.print(s.c_str());
#else
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fflush(stdout);
#endif
}

void usbPrintln(const std::string& s) {
#ifdef ARDUINO
    Serial.println(s.c_str());
#else
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
#endif
}

static const char kB64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64Encode(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kB64[(v >> 18) & 0x3F]);
        out.push_back(kB64[(v >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? kB64[(v >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? kB64[v & 0x3F] : '=');
    }
    return out;
}

int b64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool b64Decode(const std::string& in, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t buf = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=' || std::isspace(static_cast<unsigned char>(c))) continue;
        int v = b64Val(c);
        if (v < 0) return false;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFF));
        }
    }
    return true;
}

std::string normPath(const std::string& p) {
    if (p.empty()) return "/";
    return (p[0] == '/') ? p : ("/" + p);
}

void ensureParentDirs(const std::string& path) {
    size_t pos = 1;
    while ((pos = path.find('/', pos)) != std::string::npos) {
        std::string dir = path.substr(0, pos);
        if (!LittleFS.exists(dir.c_str())) {
            LittleFS.mkdir(dir.c_str());
        }
        ++pos;
    }
}

void listDir(const std::string& dirPath) {
    std::string dp = normPath(dirPath);
    File d = LittleFS.open(dp.c_str(), "r");
    if (!d || !d.isDirectory()) {
        usbPrintln("ERR not_a_directory");
        return;
    }
    File f = d.openNextFile();
    while (f) {
        std::string name = f.name();
        if (name.empty() || name[0] != '/') {
            name = (dp == "/" ? "/" : dp + "/") + name;
        }
        if (f.isDirectory()) {
            usbPrintln("D 0 " + name);
        } else {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "F %u ", static_cast<unsigned>(f.size()));
            usbPrintln(std::string(buf) + name);
        }
        f.close();
        f = d.openNextFile();
    }
    d.close();
    usbPrintln("OK END");
}

void cmdGet(const std::string& path) {
    std::string p = normPath(path);
    File f = LittleFS.open(p.c_str(), "r");
    if (!f || f.isDirectory()) {
        usbPrintln("ERR not_found");
        return;
    }
    size_t sz = f.size();
    std::vector<uint8_t> buf(sz);
    size_t got = 0;
    while (got < sz) {
        int r = f.read(buf.data() + got, sz - got);
        if (r <= 0) break;
        got += static_cast<size_t>(r);
    }
    f.close();
    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "DATA %u ", static_cast<unsigned>(got));
    usbPrint(hdr);
    usbPrintln(b64Encode(buf.data(), got));
    usbPrintln("OK END");
}

void cmdPut(const std::string& path, const std::string& b64, bool append) {
    std::string p = normPath(path);
    std::vector<uint8_t> bytes;
    if (!b64Decode(b64, bytes)) {
        usbPrintln("ERR bad_base64");
        return;
    }
    ensureParentDirs(p);
    File f = LittleFS.open(p.c_str(), append ? "a" : "w");
    if (!f) {
        usbPrintln("ERR open_failed");
        return;
    }
    size_t written = bytes.empty() ? 0 : f.write(bytes.data(), bytes.size());
    f.close();
    char resp[48];
    std::snprintf(resp, sizeof(resp), "OK WROTE %u", static_cast<unsigned>(written));
    usbPrintln(resp);
}

void cmdKeys() {
    static const char* kProviders[] = { "openai", "anthropic", "gemini", "wolfram" };
    for (const char* prov : kProviders) {
        std::string path = std::string("/ai/") + prov + "/config.json";
        bool hasFs = LittleFS.exists(path.c_str());
        bool hasNvs = false;
#ifdef ARDUINO
        {
            Preferences prefs;
            std::string ns = std::string("ai_") + prov;
            if (prefs.begin(ns.c_str(), true)) {
                String k = prefs.getString("api_key", String());
                hasNvs = !k.isEmpty();
                prefs.end();
            }
        }
#endif
        usbPrintln(std::string("KEY ") + prov +
                   " fs=" + (hasFs ? "1" : "0") +
                   " nvs=" + (hasNvs ? "1" : "0") +
                   " path=" + path);
    }
    usbPrintln("OK END");
}

void cmdSetKey(const std::string& prov, const std::string& key) {
    if (prov.empty() || key.empty()) {
        usbPrintln("ERR usage: USB SETKEY <provider> <key>");
        return;
    }
    std::string path = "/ai/" + prov + "/config.json";
    ensureParentDirs(path);
    File f = LittleFS.open(path.c_str(), "w");
    if (!f) {
        usbPrintln("ERR write_failed");
        return;
    }
    std::string json = "{\"api_key\":\"" + key + "\"}\n";
    f.write(reinterpret_cast<const uint8_t*>(json.data()), json.size());
    f.close();

#ifdef ARDUINO
    {
        Preferences prefs;
        std::string ns = "ai_" + prov;
        if (prefs.begin(ns.c_str(), false)) {
            prefs.putString("api_key", key.c_str());
            prefs.end();
        }
    }
#endif
    usbPrintln("OK SAVED " + path);
}

} // namespace

void UsbFsBridge::setActive(bool active) {
    s_active = active;
    if (active) {
        s_cmdCount = 0;
        s_lastCmd  = "Listening on USB";
        usbPrintln("OK USB_MODE_READY");
    }
}

bool UsbFsBridge::isActive() { return s_active; }

uint32_t UsbFsBridge::commandCount() { return s_cmdCount; }

const char* UsbFsBridge::lastCommand() { return s_lastCmd.c_str(); }

void UsbFsBridge::handleLine(const std::string& rawLine) {
    if (!s_active) return;

    // Trim whitespace
    size_t a = rawLine.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return;
    size_t b = rawLine.find_last_not_of(" \t\r\n");
    std::string line = rawLine.substr(a, b - a + 1);

    // Strip optional "USB " prefix
    if (line.rfind("USB ", 0) == 0) line = line.substr(4);

    // Split command
    size_t sp = line.find(' ');
    std::string cmd = (sp == std::string::npos) ? line : line.substr(0, sp);
    std::string rest = (sp == std::string::npos) ? "" : line.substr(sp + 1);
    for (char& c : cmd) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

    ++s_cmdCount;
    s_lastCmd = cmd + (rest.empty() ? "" : (" " + rest.substr(0, 20)));

    if (cmd == "PING") {
        usbPrintln("OK PONG numos-usb 1");
    } else if (cmd == "HELP") {
        usbPrintln("OK CMDS: PING INFO LS GET PUT APPEND RM KEYS SETKEY");
    } else if (cmd == "INFO") {
#ifdef ARDUINO
        char buf[96];
        std::snprintf(buf, sizeof(buf), "OK INFO total=%u used=%u",
                      static_cast<unsigned>(LittleFS.totalBytes()),
                      static_cast<unsigned>(LittleFS.usedBytes()));
        usbPrintln(buf);
#else
        usbPrintln("OK INFO total=0 used=0 (pc_sim)");
#endif
    } else if (cmd == "LS") {
        listDir(rest.empty() ? "/" : rest);
    } else if (cmd == "GET") {
        if (rest.empty()) { usbPrintln("ERR missing_path"); return; }
        cmdGet(rest);
    } else if (cmd == "PUT" || cmd == "APPEND") {
        size_t sp2 = rest.find(' ');
        if (sp2 == std::string::npos) { usbPrintln("ERR usage: PUT <path> <base64>"); return; }
        cmdPut(rest.substr(0, sp2), rest.substr(sp2 + 1), cmd == "APPEND");
    } else if (cmd == "RM") {
        std::string p = normPath(rest);
        usbPrintln(LittleFS.remove(p.c_str()) ? "OK" : "ERR remove_failed");
    } else if (cmd == "KEYS") {
        cmdKeys();
    } else if (cmd == "SETKEY") {
        size_t sp2 = rest.find(' ');
        if (sp2 == std::string::npos) { usbPrintln("ERR usage: SETKEY <provider> <key>"); return; }
        cmdSetKey(rest.substr(0, sp2), rest.substr(sp2 + 1));
    } else {
        usbPrintln("ERR unknown_cmd");
    }
}

} // namespace usb
