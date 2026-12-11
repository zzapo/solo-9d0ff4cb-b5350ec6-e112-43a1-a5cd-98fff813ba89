// pulse_c.h — stable C ABI for the pulse solver library.
//
// The bench program and the HTTP service can both link against libpulse_solver
// directly through the C++ API (pulse_solver.h). This C ABI additionally lets
// any C / Python ctypes / foreign bench call the library without C++ linkage.

#ifndef PULSE_C_H
#define PULSE_C_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PULSE_OK 0
#define PULSE_OVER_RANGE 1
#define PULSE_UNREACHABLE 2
#define PULSE_INVALID 3

typedef struct PulseService PulseService;

PulseService* pulse_service_create(void);
void pulse_service_destroy(PulseService* svc);

// Compile a request. target/table arrays have length period.
// On PULSE_OK the service's active table is replaced and *out_table is filled
// with a malloc'd array of length period (caller frees with pulse_free).
// Returns one of PULSE_* status codes. *peak_mv receives the minimum peak.
int pulse_compile(PulseService* svc, int delay, int period,
                  const int* target, int range_mv,
                  int* peak_mv, int** out_table, double* max_error_mv);

// Query the active table under a new delay. Writes period doubles into
// out_load (caller-allocated, length >= active period). Returns 0 on success.
// *mismatched is set to 1 when max load-vs-target error > 0.01 mV.
int pulse_query(PulseService* svc, int new_delay, double* out_load,
                int* mismatched, double* max_error_mv);

// Install an explicit active table/target pair (e.g. for bench scenarios).
int pulse_install_active(PulseService* svc, int delay, int period,
                         const int* table, const int* target);

int pulse_has_active(const PulseService* svc);
int pulse_active_period(const PulseService* svc);

// Pure forward simulation; out_load must have room for period entries.
int pulse_simulate_load(int delay, int period, const int* drive, double* out_load);

void pulse_free(void* ptr);

// Return a static string describing the last error (thread-local-ish storage
// inside the library; valid until the next call on the same thread).
const char* pulse_last_error(void);

#ifdef __cplusplus
}
#endif

#endif  // PULSE_C_H
