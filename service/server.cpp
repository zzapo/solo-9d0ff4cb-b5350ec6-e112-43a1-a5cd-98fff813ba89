// pulse_service.cpp — HTTP table-compilation service for the pulse solver.
//
// Dependency-free HTTP/1.1 server (BSD sockets) linking libpulse_solver.
//
// Endpoints (JSON):
//   GET  /healthz                       liveness + library identity
//   GET  /api/v1/active                 current in-use table/target/delay
//   POST /api/v1/compile                {delay, period?, target:[int...],
//                                         range_mv (or range)}
//         -> {status, peak_mv, required_peak_mv, table?, max_load_error_mv,
//             applied, message}
//         On status "ok" the returned table becomes the active table.
//   POST /api/v1/query                  {delay}  (delay to re-evaluate the
//                                         active table under)
//         -> {delay, load_mv:[...], mismatched, max_error_vs_target_mv}
//   POST /api/v1/install                {delay, table:[...], target:[...]}
//         direct install of an active table (bench / fixture setup)
//
// The service keeps all state in a single pulse::TableService guarded by a
// mutex; it is intentionally single-process and suitable for Docker Compose.

#include "pulse_solver.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::mutex g_mu;
pulse::TableService g_service;

// ---------- minimal JSON helpers ----------

struct Json {
    // Tiny recursive JSON value: object as ordered vector of pairs is overkill;
    // we only need to extract numeric/array fields from request bodies.
};

// Find `"key"` followed by ':' and return the substring starting at the value.
bool findValue(const std::string& body, const std::string& key,
               size_t& pos) {
    std::string pat = "\"" + key + "\"";
    size_t k = body.find(pat);
    while (k != std::string::npos) {
        size_t p = k + pat.size();
        while (p < body.size() && std::isspace((unsigned char)body[p])) ++p;
        if (p < body.size() && body[p] == ':') {
            ++p;
            while (p < body.size() && std::isspace((unsigned char)body[p])) ++p;
            pos = p;
            return true;
        }
        k = body.find(pat, k + 1);
    }
    return false;
}

long long parseNumberAt(const std::string& body, size_t p, bool& ok) {
    size_t i = p;
    if (i < body.size() && (body[i] == '-' || body[i] == '+')) ++i;
    size_t start = i;
    while (i < body.size() && std::isdigit((unsigned char)body[i])) ++i;
    if (i == start) { ok = false; return 0; }
    ok = true;
    return std::strtoll(body.substr(p, i - p).c_str(), nullptr, 10);
}

bool getInt(const std::string& body, const std::string& key, long long& out) {
    size_t p;
    if (!findValue(body, key, p)) return false;
    bool ok;
    long long v = parseNumberAt(body, p, ok);
    if (!ok) return false;
    out = v;
    return true;
}

// Read the first present integer field among several aliases.
bool getIntAny(const std::string& body, std::initializer_list<const char*> keys,
               long long& out) {
    for (const char* k : keys) {
        if (getInt(body, k, out)) return true;
    }
    return false;
}

// Extract an integer array for key; returns false if absent.
bool getIntArray(const std::string& body, const std::string& key,
                 std::vector<int>& out);

// Read the first present integer-array field among several aliases.
bool getIntArrayAny(const std::string& body,
                    std::initializer_list<const char*> keys,
                    std::vector<int>& out) {
    for (const char* k : keys) {
        std::vector<int> tmp;
        if (getIntArray(body, k, tmp) && !tmp.empty()) { out = std::move(tmp); return true; }
    }
    // A target may legitimately be all zeros but the array is still present;
    // getIntArray returns true with an empty vector only on parse failure, so
    // retry allowing empty via direct presence check.
    for (const char* k : keys) {
        size_t p;
        if (findValue(body, k, p) && p < body.size() && body[p] == '[') {
            std::vector<int> tmp;
            if (getIntArray(body, k, tmp)) { out = std::move(tmp); return true; }
        }
    }
    return false;
}

// Extract an integer array for key; returns false if absent.
bool getIntArray(const std::string& body, const std::string& key,
                 std::vector<int>& out) {
    size_t p;
    if (!findValue(body, key, p)) return false;
    if (p >= body.size() || body[p] != '[') return false;
    size_t i = p + 1;
    while (i < body.size() && body[i] != ']') {
        while (i < body.size() &&
               (std::isspace((unsigned char)body[i]) || body[i] == ',')) ++i;
        if (i < body.size() && body[i] == ']') break;
        bool ok;
        long long v = parseNumberAt(body, i, ok);
        if (!ok) return false;
        out.push_back((int)v);
        while (i < body.size() && body[i] != ',' && body[i] != ']') ++i;
        if (i < body.size() && body[i] == ',') ++i;
    }
    return true;
}

std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default: o += c;
        }
    }
    return o;
}

std::string intArrayJson(const std::vector<int>& v) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) o += ",";
        o += std::to_string(v[i]);
    }
    o += "]";
    return o;
}

std::string doubleArrayJson(const std::vector<double>& v) {
    std::ostringstream os;
    os << "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) os << ",";
        os << std::fixed;
        os.precision(6);
        os << v[i];
    }
    os << "]";
    return os.str();
}

std::string statusJson(pulse::Status st) { return pulse::statusName(st); }

// ---------- request handlers ----------

std::string handleHealth() {
    std::lock_guard<std::mutex> lk(g_mu);
    std::ostringstream o;
    o << "{\"status\":\"ok\",\"service\":\"pulse-table-compiler\","
         "\"library\":\"pulse_solver\",\"tol_mv\":" << pulse::LOAD_TOL_MV
      << ",\"has_active\":" << (g_service.hasActive() ? "true" : "false") << "}";
    return o.str();
}

std::string handleActive() {
    std::lock_guard<std::mutex> lk(g_mu);
    std::ostringstream o;
    if (!g_service.hasActive()) {
        o << "{\"has_active\":false}";
        return o.str();
    }
    o << "{\"has_active\":true,\"delay\":" << g_service.activeDelay()
      << ",\"period\":" << g_service.activeTable().size()
      << ",\"table\":" << intArrayJson(g_service.activeTable())
      << ",\"target\":" << intArrayJson(g_service.activeTarget()) << "}";
    return o.str();
}

std::string handleCompile(const std::string& body) {
    pulse::CompileRequest req;
    long long delay = 1, period = 0, range = 1000;
    getIntAny(body, {"delay", "tau", "branch_delay", "one_way_delay", "delay_beats"},
              delay);
    getIntAny(body, {"period", "n", "period_beats", "period_len"}, period);
    bool hasRange = getIntAny(body,
        {"range_mv", "range", "symmetric_range", "symmetric_range_mv",
         "rangeMv", "limit_mv", "peak_limit"}, range);
    (void)hasRange;
    std::vector<int> target;
    if (!getIntArrayAny(body, {"target", "targets", "target_mv", "waveform",
                              "load_target", "desired"}, target)) {
        return "{\"status\":\"invalid\",\"message\":\"missing target array\"}";
    }
    req.delay = (int)delay;
    req.target = target;
    req.period = period > 0 ? (int)period : (int)target.size();
    req.range_mv = (int)range;

    pulse::CompileResult res;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        res = g_service.compile(req);
    }
    std::ostringstream o;
    o << "{\"status\":\"" << statusJson(res.status) << "\","
      << "\"peak_mv\":" << res.peak_mv << ","
      << "\"required_peak_mv\":" << res.required_peak_mv << ","
      << "\"max_load_error_mv\":" << std::fixed << std::setprecision(9)
      << res.max_load_error_mv << ","
      << "\"applied\":" << (res.applied ? "true" : "false") << ","
      << "\"message\":\"" << jsonEscape(res.message) << "\"";
    if (res.status == pulse::Status::Ok) {
        o << ",\"period\":" << res.table.size()
          << ",\"table\":" << intArrayJson(res.table);
    }
    o << "}";
    return o.str();
}

std::string handleQuery(const std::string& body) {
    long long delay = 0;
    getIntAny(body, {"delay", "tau", "branch_delay", "one_way_delay",
                     "delay_beats"}, delay);
    if (delay == 0) return "{\"status\":\"invalid\",\"message\":\"missing delay\"}";
    pulse::QueryResult q;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        q = g_service.query((int)delay);
    }
    std::ostringstream o;
    o << "{\"status\":\"" << (q.has_active ? "ok" : "invalid") << "\","
      << "\"delay\":" << q.delay << ","
      << "\"mismatched\":" << (q.mismatched ? "true" : "false") << ","
      << "\"max_error_vs_target_mv\":" << std::fixed << std::setprecision(9)
      << q.max_error_vs_target_mv << ","
      << "\"message\":\"" << jsonEscape(q.message) << "\"";
    if (q.has_active) o << ",\"period\":" << q.load_mv.size()
                        << ",\"load_mv\":" << doubleArrayJson(q.load_mv);
    o << "}";
    return o.str();
}

std::string handleInstall(const std::string& body) {
    long long delay = 1;
    getIntAny(body, {"delay", "tau", "branch_delay"}, delay);
    std::vector<int> table, target;
    if (!getIntArrayAny(body, {"table", "drive", "drive_table", "driver"}, table) ||
        !getIntArrayAny(body, {"target", "targets", "target_mv"}, target)) {
        return "{\"status\":\"invalid\",\"message\":\"need table and target arrays\"}";
    }
    bool ok;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        ok = g_service.installActive((int)delay, table, target);
    }
    if (!ok) return "{\"status\":\"invalid\",\"message\":\"bad install parameters\"}";
    std::ostringstream o;
    o << "{\"status\":\"ok\",\"applied\":true,\"period\":" << table.size() << "}";
    return o.str();
}

std::string handleRoot() {
    return "{\"service\":\"pulse-table-compiler\","
           "\"endpoints\":[\"GET /healthz\",\"GET /api/v1/active\","
           "\"POST /api/v1/compile\",\"POST /api/v1/query\","
           "\"POST /api/v1/install\"],"
           "\"spec\":\"three 50ohm T-junction, open stub, q=2*tau periodic "
           "steady state, integer mV drive, tolerance 0.01 mV\"}";
}

// ---------- HTTP plumbing ----------

std::string readHttpRequest(int fd) {
    std::string raw;
    char buf[4096];
    size_t headerEnd = std::string::npos;
    // Read headers until \r\n\r\n.
    while (headerEnd == std::string::npos) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) return "";
        raw.append(buf, (size_t)n);
        headerEnd = raw.find("\r\n\r\n");
        if (raw.size() > 1 << 20) return "";  // 1 MiB header guard
    }
    std::string headers = raw.substr(0, headerEnd);
    std::string body = raw.substr(headerEnd + 4);
    long long contentLength = 0;
    {
        std::string lower = headers;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        size_t p = lower.find("content-length:");
        if (p != std::string::npos) {
            p += 15;
            while (p < lower.size() && std::isspace((unsigned char)lower[p])) ++p;
            contentLength = std::strtoll(lower.c_str() + p, nullptr, 10);
        }
    }
    while ((long long)body.size() < contentLength) {
        ssize_t n = ::recv(fd, buf, std::min<size_t>(sizeof(buf),
                                   (size_t)(contentLength - body.size())), 0);
        if (n <= 0) break;
        body.append(buf, (size_t)n);
    }
    // Parse request line.
    size_t eol = headers.find("\r\n");
    std::string requestLine = headers.substr(0, eol);
    std::istringstream rl(requestLine);
    std::string method, path;
    rl >> method >> path;
    size_t qmark = path.find('?');
    if (qmark != std::string::npos) path = path.substr(0, qmark);

    std::string responseBody;
    int statusCode = 200;
    std::string statusText = "OK";
    try {
        if (method == "GET" && path == "/healthz") responseBody = handleHealth();
        else if (method == "GET" && path == "/api/v1/active") responseBody = handleActive();
        else if (method == "GET" && (path == "/" || path == "/index.html"))
            responseBody = handleRoot();
        else if (method == "POST" && path == "/api/v1/compile")
            responseBody = handleCompile(body);
        else if (method == "POST" && path == "/api/v1/query")
            responseBody = handleQuery(body);
        else if (method == "POST" && path == "/api/v1/install")
            responseBody = handleInstall(body);
        else {
            statusCode = 404;
            statusText = "Not Found";
            responseBody = "{\"status\":\"error\",\"message\":\"unknown route\"}";
        }
    } catch (const std::exception& e) {
        statusCode = 500;
        statusText = "Internal Server Error";
        responseBody = std::string("{\"status\":\"error\",\"message\":\"") +
                       jsonEscape(e.what()) + "\"}";
    }

    std::ostringstream resp;
    resp << "HTTP/1.1 " << statusCode << " " << statusText << "\r\n"
         << "Content-Type: application/json; charset=utf-8\r\n"
         << "Content-Length: " << responseBody.size() << "\r\n"
         << "Connection: close\r\n"
         << "Access-Control-Allow-Origin: *\r\n"
         << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
         << "Access-Control-Allow-Headers: Content-Type\r\n\r\n"
         << responseBody;
    std::string out = resp.str();
    size_t sent = 0;
    while (sent < out.size()) {
        ssize_t n = ::send(fd, out.data() + sent, out.size() - sent, 0);
        if (n <= 0) break;
        sent += (size_t)n;
    }
    return requestLine;
}

}  // namespace

int main(int argc, char** argv) {
    int port = 8080;
    if (const char* env = std::getenv("PORT")) port = std::atoi(env);
    if (argc > 1) port = std::atoi(argv[1]);
    if (port <= 0 || port > 65535) port = 8080;

    int lfd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { std::perror("socket"); return 1; }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (::bind(lfd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::perror("bind");
        return 1;
    }
    if (::listen(lfd, 32) < 0) { std::perror("listen"); return 1; }
    std::fprintf(stderr, "pulse-table-compiler listening on 0.0.0.0:%d\n", port);

    for (;;) {
        sockaddr_in caddr{};
        socklen_t clen = sizeof(caddr);
        int cfd = ::accept(lfd, (sockaddr*)&caddr, &clen);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            std::perror("accept");
            continue;
        }
        // Handle one request per connection; the server is low-volume and the
        // bench/tests open fresh connections. Threading is unnecessary and
        // keeps RSS tiny (well under the 32 MiB solver budget).
        readHttpRequest(cfd);
        ::close(cfd);
    }
    ::close(lfd);
    return 0;
}
