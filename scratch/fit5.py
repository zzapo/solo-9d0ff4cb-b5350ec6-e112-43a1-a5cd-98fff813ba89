N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TV = [250.0, 750.0, 250.0, 750.0]


def ge(A, b):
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


def solve_u(C, p, q):
    A = [[0.0] * N for _ in range(N)]
    b = [0.0] * N
    for k in range(N):
        A[k][k] = 1.0
        A[k][(k - q) % N] -= p
        b[k] = C * D[k]
    return ge(A, b)


def ls3(rows, tv):
    XtX = [[sum(rows[i][r] * rows[i][c] for i in range(4)) for c in range(3)] for r in range(3)]
    Xty = [sum(rows[i][r] * tv[i] for i in range(4)) for r in range(3)]
    sol = ge(XtX, Xty)
    if sol is None:
        return None, 1e9
    pred = [sum(sol[j] * rows[i][j] for j in range(3)) for i in range(4)]
    return sol, max(abs(pred[i] - tv[i]) for i in range(4))


# key schemes: parity start s in {0,1}; target rotation rot
schemes = []
for s in (0, 1):
    keys = list(range(s, N, 2))
    for rot in range(4):
        tv = [TV[(i + rot) % 4] for i in range(4)]
        schemes.append((f"parity{s} rot{rot}", keys, tv))

coefs = sorted(set(round(n / d, 6) for n in range(-10, 11) for d in range(1, 9)))
best = {name: (1e9, None) for name, _, _ in schemes}
for q in range(1, N + 1):
    for C in coefs:
        for p in coefs:
            u = solve_u(C, p, q)
            if u is None:
                continue
            Uq = [u[(k - q) % N] for k in range(N)]
            fullrows = [[D[k], u[k], Uq[k]] for k in range(N)]
            for name, keys, tv in schemes:
                rows = [fullrows[k] for k in keys]
                sol, err = ls3(rows, tv)
                if sol is not None and err < best[name][0]:
                    best[name] = (err, (q, C, p, sol[0], sol[1], sol[2]))

for name, (err, info) in sorted(best.items(), key=lambda kv: kv[1][0]):
    if info:
        q, C, p, A, B, H = info
        print(f"{name}: err={err:.5f} q={q} C={C:.4f} p={p:.4f} Ad={A:.4f} Bu={B:.4f} Huq={H:.4f}")
    else:
        print(name, "no fit")
