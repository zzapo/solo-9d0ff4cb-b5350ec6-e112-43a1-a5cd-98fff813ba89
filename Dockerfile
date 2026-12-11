# Build the C++ solver library and the HTTP table-compilation service.
FROM gcc:12-bookworm AS build
WORKDIR /src
COPY Makefile ./
COPY solver ./solver
COPY service ./service
# Build only the service (which also builds libpulse_solver.a).
RUN make service/pulse_service

# Runtime image: same Debian/gcc base so the dynamically linked C++ runtime
# is present; the solver itself is linked statically against libpulse_solver.a.
FROM gcc:12-bookworm AS runtime
WORKDIR /app
COPY --from=build /src/service/pulse_service /app/pulse_service
RUN chmod +x /app/pulse_service
EXPOSE 8080
ENV PORT=8080
HEALTHCHECK --interval=5s --timeout=3s --start-period=2s --retries=20 \
    CMD curl -fsS http://127.0.0.1:8080/healthz || exit 1
# The service is a single-process dependency-free HTTP/1.1 server.
CMD ["/app/pulse_service"]
