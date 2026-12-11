N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TV = [250.0, 750.0, 250.0, 750.0]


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


coefs = sorted(set(round(n / d, 5) for n in range(-6, 7) for d in range(1, 5)))
hits = []
for H in [8, 16, 24, 32, 64]:
    for q in range(1, N + 1):
        for C in coefs:
            for p in coefs:
                x = [0.0] * H
                for t in range(H):
                    x[t] = C * D[t % N] + (p * x[t - q] if t - q >= 0 else 0.0)
                # try every 8-beat window start W and parity, fit y = a*d + h*x_{t-q}
                for W in range(0, H - N + 1):
                    for parity in (0, 1):
                        keys = [W + k for k in range(parity, N, 2)]
                        P0 = [D[t % N] for t in keys]
                        P1 = [x[t - q] if t - q >= 0 else 0.0 for t in keys]
                        XtX = [[sum(P0[i] ** 2 for i in range(4)), sum(P0[i] * P1[i] for i in range(4))],
                               [sum(P0[i] * P1[i] for i in range(4)), sum(P1[i] ** 2 for i in range(4))]]
                        Xty = [sum(P0[i] * TV[i] for i in range(4)), sum(P1[i] * TV[i] for i in range(4))]
                        sol = ge2(XtX, Xty)
                        if sol is None:
                            continue
                        a, h = sol
                        err = max(abs(a * P0[i] + h * P1[i] - TV[i]) for i in range(4))
                        if err < 1e-5:
                            hits.append((H, q, C, p, W, parity, round(a, 4), round(h, 4)))
print("all-window transient hits:", len(hits))
for z in hits[:30]:
    print(z)
