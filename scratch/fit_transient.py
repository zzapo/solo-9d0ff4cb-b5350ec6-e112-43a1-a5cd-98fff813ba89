N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TV = [250.0, 750.0, 250.0, 750.0]
KEYS = [0, 2, 4, 6]


def ge2(A, b):
    n = len(b)
    M = [A[i][:] + [b[i]] for i in range(n)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(M[r][col]))
        if abs(M[piv][col]) < 1e-12:
            return None
        M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        M[col] = [v / pv for v in M[col]]
        for r in range(n):
            if r != col:
                f = M[r][col]
                if f:
                    Mr, Mc = M[r], M[col]
                    M[r] = [Mr[j] - f * Mc[j] for j in range(n + 1)]
    return [M[i][n] for i in range(n)]


coefs = sorted(set(round(n / d, 6) for n in range(-8, 9) for d in range(1, 7)))
print("coefs", len(coefs))
hits = []
for H in [8, 12, 16, 24, 32, 48, 64]:
    W = H - N  # last window starts at W
    for q in range(1, N + 1):
        for C in coefs:
            for p in coefs:
                # causal x[t] = C*d_t + p*x[t-q], x[neg]=0
                x = [0.0] * H
                for t in range(H):
                    dt = D[t % N]
                    x[t] = C * dt + (p * x[t - q] if t - q >= 0 else 0.0)
                # predictors at window keys
                P0 = [D[(W + k) % N] for k in KEYS]
                P1 = [x[W + k - q] if W + k - q >= 0 else 0.0 for k in KEYS]
                # fit y = a*P0 + h*P1 to TV (4 eq, 2 unknown) via normal eq
                XtX = [[sum(P0[i] ** 2 for i in range(4)), sum(P0[i] * P1[i] for i in range(4))],
                       [sum(P0[i] * P1[i] for i in range(4)), sum(P1[i] ** 2 for i in range(4))]]
                Xty = [sum(P0[i] * TV[i] for i in range(4)), sum(P1[i] * TV[i] for i in range(4))]
                sol = ge2(XtX, Xty)
                if sol is None:
                    continue
                a, h = sol
                err = max(abs(a * P0[i] + h * P1[i] - TV[i]) for i in range(4))
                if err < 1e-5:
                    hits.append((err, H, q, C, p, a, h))
print("exact transient hits:", len(hits))
for z in sorted(hits, key=lambda t: (abs(t[4]) + abs(t[5]) + abs(t[6])))[:40]:
    print(f"err={z[0]:.1e} H={z[1]} q={z[2]} C={z[3]:.4f} p={z[4]:.4f} alpha={z[5]:.5f} Hcoef={z[6]:.5f}")
