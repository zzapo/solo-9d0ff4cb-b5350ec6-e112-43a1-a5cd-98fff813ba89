// pulse_c.cpp — C ABI wrappers around the C++ solver.
#include "pulse_c.h"
#include "pulse_solver.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {
thread_local std::string g_last_error;

void setError(const std::string& s) { g_last_error = s; }

int mapStatus(pulse::Status st) {
    switch (st) {
        case pulse::Status::Ok: return PULSE_OK;
        case pulse::Status::OverRange: return PULSE_OVER_RANGE;
        case pulse::Status::Unreachable: return PULSE_UNREACHABLE;
        case pulse::Status::Invalid: return PULSE_INVALID;
    }
    return PULSE_INVALID;
}
}  // namespace

extern "C" {

PulseService* pulse_service_create(void) {
    try {
        return reinterpret_cast<PulseService*>(new pulse::TableService());
    } catch (...) {
        setError("failed to create service");
        return nullptr;
    }
}

void pulse_service_destroy(PulseService* svc) {
    delete reinterpret_cast<pulse::TableService*>(svc);
}

int pulse_compile(PulseService* svc, int delay, int period,
                  const int* target, int range_mv,
                  int* peak_mv, int** out_table, double* max_error_mv) {
    if (!svc || !target || period <= 0) {
        setError("null argument");
        return PULSE_INVALID;
    }
    auto* service = reinterpret_cast<pulse::TableService*>(svc);
    pulse::CompileRequest req;
    req.delay = delay;
    req.period = period;
    req.target.assign(target, target + period);
    req.range_mv = range_mv;
    pulse::CompileResult res;
    try {
        res = service->compile(req);
    } catch (const std::exception& e) {
        setError(e.what());
        return PULSE_INVALID;
    }
    if (peak_mv) *peak_mv = res.peak_mv;
    if (max_error_mv) *max_error_mv = res.max_load_error_mv;
    if (out_table) *out_table = nullptr;
    if (res.status == pulse::Status::Ok && out_table) {
        int* buf = static_cast<int*>(std::malloc(sizeof(int) * period));
        if (!buf) {
            setError("out of memory");
            return PULSE_INVALID;
        }
        std::memcpy(buf, res.table.data(), sizeof(int) * period);
        *out_table = buf;
    }
    if (res.status != pulse::Status::Ok) setError(res.message);
    return mapStatus(res.status);
}

int pulse_query(PulseService* svc, int new_delay, double* out_load,
                int* mismatched, double* max_error_mv) {
    if (!svc || !out_load) {
        setError("null argument");
        return PULSE_INVALID;
    }
    auto* service = reinterpret_cast<pulse::TableService*>(svc);
    try {
        pulse::QueryResult q = service->query(new_delay);
        if (!q.has_active) {
            setError(q.message);
            return PULSE_INVALID;
        }
        int n = (int)q.load_mv.size();
        for (int i = 0; i < n; ++i) out_load[i] = q.load_mv[i];
        if (mismatched) *mismatched = q.mismatched ? 1 : 0;
        if (max_error_mv) *max_error_mv = q.max_error_vs_target_mv;
        return PULSE_OK;
    } catch (const std::exception& e) {
        setError(e.what());
        return PULSE_INVALID;
    }
}

int pulse_install_active(PulseService* svc, int delay, int period,
                          const int* table, const int* target) {
    if (!svc || !table || !target || period <= 0) {
        setError("null argument");
        return PULSE_INVALID;
    }
    auto* service = reinterpret_cast<pulse::TableService*>(svc);
    std::vector<int> t(table, table + period);
    std::vector<int> g(target, target + period);
    if (!service->installActive(delay, t, g)) {
        setError("invalid active table parameters");
        return PULSE_INVALID;
    }
    return PULSE_OK;
}

int pulse_has_active(const PulseService* svc) {
    if (!svc) return 0;
    return reinterpret_cast<const pulse::TableService*>(svc)->hasActive() ? 1 : 0;
}

int pulse_active_period(const PulseService* svc) {
    if (!svc) return 0;
    const auto* s = reinterpret_cast<const pulse::TableService*>(svc);
    return s->hasActive() ? (int)s->activeTable().size() : 0;
}

int pulse_simulate_load(int delay, int period, const int* drive, double* out_load) {
    if (!drive || !out_load || period <= 0) {
        setError("null argument");
        return PULSE_INVALID;
    }
    try {
        std::vector<int> d(drive, drive + period);
        pulse::simulateLoadInto(delay, d, out_load);
        return PULSE_OK;
    } catch (const std::exception& e) {
        setError(e.what());
        return PULSE_INVALID;
    }
}

void pulse_free(void* ptr) { std::free(ptr); }

const char* pulse_last_error(void) { return g_last_error.c_str(); }

}  // extern "C"
