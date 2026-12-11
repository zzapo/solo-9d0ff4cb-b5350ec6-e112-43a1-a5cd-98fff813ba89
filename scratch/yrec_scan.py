N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = (250, 750, 250, 750)


def trace_yrec(H, q, a0=2/3, a1=2/3, r=-1/3, yinit=0.0):
    # y[t] = a0 d[t] + a1 d[t-q] + r y[t-q], zero/constant history
    y = [yinit] * H
    for t in range(H):
        dq = D[(t - q) % N] if t - q >= 0 else 0.0
        yq = y[t - q] if t - q >= 0 else yinit
        y[t] = a0 * D[t % N] + a1 * dq + r * yq
    return y


hits = 0
for q in range(1, 9):
    for H in range(8, 200):
        y = trace_yrec(H, q)
        for a in range(0, H - 6):
            sub = tuple(round(y[a + 2 * i], 6) for i in range(4))
            for rot in range(4):
                tgt = tuple(TV[(i + rot) % 4] for i in range(4))
                if sub == tgt:
                    print(f"MATCH yrec q={q} H={H} start={a} rot={rot}")
                    hits += 1
                    if hits > 10:
                        break
print("canonical y-rec trace hits", hits)

# Also: table-domain repeated sweeps with in-place ring, fixed sweep counts, report last sweep even keys
def sweeps(q, iters, coeffs=(2/3, 2/3, -1/3)):
    a0, a1, r = coeffs
    y = [0.0] * N
    for _ in range(iters):
        yn = [0.0] * N
        for k in range(N):
            kq = (k - q) % N
            yn[k] = a0 * D[k] + a1 * D[kq] + r * y[kq]
        y = yn
    return y

for q in range(1, 9):
    for it in range(1, 200):
        y = sweeps(q, it)
        ev = tuple(round(y[k], 6) for k in (0, 2, 4, 6))
        for rot in range(4):
            tgt = tuple(TV[(i + rot) % 4] for i in range(4))
            if ev == tgt:
                print(f"MATCH sweep q={q} iters={it} rot={rot} y={y}")
