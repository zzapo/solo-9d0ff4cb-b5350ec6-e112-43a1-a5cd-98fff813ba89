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
// Table-guard verification (new; original endpoints/library unchanged):
//   POST /api/v1/guard/verify           compile params + 1..8 verify delays,
//                                         optional pause before last gear and
//                                         a gear that raises a real SIGABRT
//   GET  /api/v1/guard/status[?job_id=] state, both PIDs, detached parent PID,
//                                         per-gear loads/errors, exit/signal
//   POST /api/v1/guard/resume           release a pre-final-gear pause
//
// The service keeps all state in a single pulse::TableService guarded by a
// mutex; guarded verification runs in a detached process spawned through the
// pulse_guard ELF launcher, so in-flight verification never blocks the
// original endpoints and the in-use table stays visible until a fully
// verified candidate is installed.

#include "guard_manager.h"
#include "http_util.h"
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
pulseguard::GuardManager g_guard(&g_service, &g_mu);

// ---------- request handlers ----------

using httputil::doubleArrayJson;
using httputil::getBoolAny;
using httputil::getInt;
using httputil::getIntAny;
using httputil::getIntArray;
using httputil::getIntArrayAny;
using httputil::intArrayJson;
using httputil::jsonEscape;

std::string statusJson(pulse::Status st) { return pulse::statusName(st); }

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
        if (res.applied) g_guard.bumpGeneration();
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
        if (ok) g_guard.bumpGeneration();
    }
    if (!ok) return "{\"status\":\"invalid\",\"message\":\"bad install parameters\"}";
    std::ostringstream o;
    o << "{\"status\":\"ok\",\"applied\":true,\"period\":" << table.size() << "}";
    return o.str();
}

// ---------- table-guard verification handlers ----------

std::string handleGuardVerify(const std::string& body) {
    long long delay = 1, period = 0, range = 1000;
    getIntAny(body, {"delay", "tau", "branch_delay", "one_way_delay",
                     "delay_beats"},
              delay);
    getIntAny(body, {"period", "n", "period_beats", "period_len"}, period);
    getIntAny(body, {"range_mv", "range", "symmetric_range",
                     "symmetric_range_mv", "rangeMv", "limit_mv",
                     "peak_limit"},
              range);
    std::vector<int> target;
    if (!getIntArrayAny(body, {"target", "targets", "target_mv", "waveform",
                               "load_target", "desired"},
                        target)) {
        return "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
               "\"message\":\"missing target array\"}";
    }

    std::vector<int> gears;
    if (!getIntArrayAny(body,
                        {"verify_delays", "delays", "verify_delay",
                         "check_delays", "gears"},
                        gears)) {
        return "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
               "\"message\":\"verify_delays must contain 1..8 branch delays\"}";
    }
    if (gears.empty() || gears.size() > 8) {
        return "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
               "\"message\":\"verify_delays must contain 1..8 entries\"}";
    }
    for (int d : gears) {
        if (d < pulse::MIN_DELAY || d > pulse::MAX_DELAY) {
            return "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
                   "\"message\":\"each verify delay must be in [1,32] beats\"}";
        }
    }

    bool pause_before_last = false;
    getBoolAny(body, {"pause_before_last", "pauseBeforeLast", "pause",
                      "gate_before_last", "hold_before_last"},
               pause_before_last);

    long long abort_at_gear = 0;
    getIntAny(body, {"abort_at_gear", "abortGear", "abort_gear",
                     "sigabrt_at_gear", "crash_at_gear"},
              abort_at_gear);
    if (abort_at_gear < 0 || abort_at_gear > (long long)gears.size()) {
        return "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
               "\"message\":\"abort_at_gear must be in [0, number of gears]\"}";
    }

    pulse::CompileRequest req;
    req.delay = (int)delay;
    req.target = target;
    req.period = period > 0 ? (int)period : (int)target.size();
    req.range_mv = (int)range;

    int http_status = 200;
    // Stateless compile inside the manager; the in-use table is untouched.
    return g_guard.startVerification(req, gears, pause_before_last,
                                    (int)abort_at_gear, http_status);
}

std::string handleGuardStatus(const std::string& query) {
    std::string id;
    size_t p = query.find("job_id=");
    if (p != std::string::npos) {
        id = query.substr(p + 7);
        size_t amp = id.find('&');
        if (amp != std::string::npos) id = id.substr(0, amp);
    }
    int http_status = 200;
    return g_guard.status(id, http_status);
}

std::string handleGuardResume(const std::string& body) {
    std::string id;
    size_t p;
    if (httputil::findValue(body, "job_id", p) && body[p] == '"') {
        size_t end = body.find('"', p + 1);
        if (end != std::string::npos) id = body.substr(p + 1, end - p - 1);
    }
    int http_status = 200;
    return g_guard.resume(id, http_status);
}

std::string handleRoot() {
    return "{\"service\":\"pulse-table-compiler\","
           "\"endpoints\":[\"GET /healthz\",\"GET /api/v1/active\","
           "\"POST /api/v1/compile\",\"POST /api/v1/query\","
           "\"POST /api/v1/install\","
           "\"POST /api/v1/guard/verify\","
           "\"GET /api/v1/guard/status\","
           "\"POST /api/v1/guard/resume\"],"
           "\"spec\":\"three 50ohm T-junction, open stub, q=2*tau periodic "
           "steady state, integer mV drive, tolerance 0.01 mV; guarded "
           "verification via detached ELF launcher/worker\"}";
}

// ---------- HTTP plumbing ----------

std::string readHttpRequest(int fd) {
    std::string raw;
    char buf[4096];
    size_t headerEnd = std::string::npos;
    // Read headers until \r\n\r\n.
    while (headerEnd == std::string::npos) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0 && errno == EINTR) continue;  // SIGCHLD reaping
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
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        body.append(buf, (size_t)n);
    }
    // Parse request line.
    size_t eol = headers.find("\r\n");
    std::string requestLine = headers.substr(0, eol);
    std::istringstream rl(requestLine);
    std::string method, path;
    rl >> method >> path;
    std::string query;
    size_t qmark = path.find('?');
    if (qmark != std::string::npos) {
        query = path.substr(qmark + 1);
        path = path.substr(0, qmark);
    }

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
        else if (method == "POST" && path == "/api/v1/guard/verify")
            responseBody = handleGuardVerify(body);
        else if (method == "GET" && path == "/api/v1/guard/status")
            responseBody = handleGuardStatus(query);
        else if (method == "POST" && path == "/api/v1/guard/resume")
            responseBody = handleGuardResume(body);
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
            if (errno == EINTR) {
                g_guard.poll();  // reap detached children promptly
                continue;
            }
            std::perror("accept");
            continue;
        }
        // Reap finished launcher/verifier children before each request so
        // status queries never observe a zombie.
        g_guard.poll();
        // Handle one request per connection; the server is low-volume and the
        // bench/tests open fresh connections. Threading is unnecessary and
        // keeps RSS tiny (well under the 32 MiB solver budget).
        readHttpRequest(cfd);
        ::close(cfd);
    }
    ::close(lfd);
    return 0;
}
