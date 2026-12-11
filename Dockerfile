# Build the C++ solver library, the HTTP table-compilation service and the
# table-guard ELF launcher/worker.
FROM gcc:12-bookworm AS build
WORKDIR /src
COPY Makefile ./
COPY solver ./solver
COPY service ./service
# Build the service and guard launcher (which also builds libpulse_solver.a).
RUN make service/pulse_service service/pulse_guard

# Runtime image: same Debian/gcc base so the dynamically linked C++ runtime
# is present; the solver itself is linked statically against libpulse_solver.a.
FROM gcc:12-bookworm AS runtime
WORKDIR /app
COPY --from=build /src/service/pulse_service /app/pulse_service
COPY --from=build /src/service/pulse_guard /app/pulse_guard
RUN chmod +x /app/pulse_service /app/pulse_guard
EXPOSE 8080
ENV PORT=8080
# The guard launcher lives next to the service; the service resolves it via
# /proc/self/exe directory (or PULSE_GUARD_BIN).
ENV PULSE_GUARD_BIN=/app/pulse_guard
HEALTHCHECK --interval=5s --timeout=3s --start-period=2s --retries=20 \
    CMD curl -fsS http://127.0.0.1:8080/healthz || exit 1
# The service is a dependency-free HTTP/1.1 server; guarded verification runs
# in a detached worker spawned through the pulse_guard ELF launcher.
CMD ["/app/pulse_service"]
