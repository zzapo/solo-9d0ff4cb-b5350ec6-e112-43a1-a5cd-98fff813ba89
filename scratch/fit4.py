import itertools, time

N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
KEYS = [0, 2, 4, 6]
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
        row = M[col]
        M[col] = [v / pv for v in row]
        for r in range(n):
            if r != col:
                f = M[r][col]
                if f:
                    Mr = M[r]
                    Mc = M[col]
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
    # rows: 4 x 3 predictors ; solve least squares via normal eq
    XtX = [[sum(rows[i][r] * rows[i][c] for i in range(4)) for c in range(3)] for r in range(3)]
    Xty = [sum(rows[i][r] * tv[i] for i in range(4)) for r in range(3)]
    sol = ge(XtX, Xty)
    if sol is None:
        return None, 1e9
    pred = [sum(sol[j] * rows[i][j] for j in range(3)) for i in range(4)]
    err = max(abs(pred[i] - tv[i]) for i in range(4))
    return sol, err


coefs = sorted(set(round(n / d, 6) for n in range(-10, 11) for d in range(1, 9)))
print("coef count", len(coefs))
best = []
t0 = time.time()
for q in range(1, N + 1):
    for C in coefs:
        for p in coefs:
            u = solve_u(C, p, q)
            if u is None:
                continue
            Uq = [u[(k - q) % N] for k in range(N)]
            rows = [[D[k], u[k], Uq[k]] for k in KEYS]
            sol, err = ls3(rows, TV)
            if sol is not None and err < 50:
                best.append((err, q, C, p, sol[0], sol[1], sol[2]))
print("elapsed", time.time() - t0, "candidates<50:", len(best))
best.sort(key=lambda t: t[0])
for b in best[:30]:
    print(f"err={b[0]:.6f} q={b[1]} C={b[2]:.4f} p={b[3]:.4f} A_d={b[4]:.5f} B_u={b[5]:.5f} H_uq={b[6]:.5f}")
