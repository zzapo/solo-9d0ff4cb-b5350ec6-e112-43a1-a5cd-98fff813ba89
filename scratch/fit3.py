N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TGT = {0: 250.0, 2: 750.0, 4: 250.0, 6: 750.0}
KEYS = [0, 2, 4, 6]


def ge(A, b):
    n = len(b)
    M = [A[i][:] + [b[i]] for i in range(n)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(M[r][col]))
        if abs(M[piv][col]) < 1e-13:
            return None
        M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        M[col] = [v / pv for v in M[col]]
        for r in range(n):
            if r != col and M[r][col] != 0:
                f = M[r][col]
                M[r] = [M[r][j] - f * M[col][j] for j in range(n + 1)]
    return [M[i][n] for i in range(n)]


def resp(r, q, input_vec):
    # solve y - r*y_shift(q) = input_vec
    A = [[0.0] * N for _ in range(N)]
    for k in range(N):
        A[k][k] = 1.0
        A[k][(k - q) % N] -= r
    return ge(A, input_vec[:])


def fit_two(cols):
    # cols: list of 4 predictor vectors (values at KEYS) for a0,a1 ; target TGT[KEYS]
    # least squares 4x2
    X = [[cols[j][i] for j in range(2)] for i in range(4)]
    yv = [TGT[k] for k in KEYS]
    # normal equations
    XtX = [[sum(X[i][r] * X[i][c] for i in range(4)) for c in range(2)] for r in range(2)]
    Xty = [sum(X[i][r] * yv[i] for i in range(4)) for r in range(2)]
    sol = ge(XtX, Xty)
    if sol is None:
        return None, None
    pred = [sum(sol[j] * X[i][j] for j in range(2)) for i in range(4)]
    err = max(abs(pred[i] - yv[i]) for i in range(4))
    return sol, err


results = []
rgrid = sorted(set(n / d for n in range(-12, 13) for d in range(1, 9)))
for q in range(1, N + 1):
    zqD = [D[(k - q) % N] for k in range(N)]
    for r in rgrid:
        y0 = resp(r, q, D)
        y1 = resp(r, q, zqD)
        if y0 is None or y1 is None:
            continue
        cols = [[y0[k] for k in KEYS], [y1[k] for k in KEYS]]
        sol, err = fit_two(cols)
        if sol is None:
            continue
        a0, a1 = sol
        results.append((err, q, r, a0, a1))

results.sort(key=lambda t: t[0])
print("top fits for y=a0 d + a1 d_q + r y_q (keys even 0,2,4,6):")
for err, q, r, a0, a1 in results[:25]:
    print(f"err={err:10.4f} q={q} r={r:8.4f} a0={a0:9.4f} a1={a1:9.4f}")

# Also try target phase rotations: which 4 consecutive even-indexed positions
# (i.e. choose parity start and rotation) -- extend KEYS to any 4 of 8 with step2 rotations
print()
print("trying all rotations of even-subsequence target and all key phases")
best = []
for phase in [0, 1]:  # even or odd indices
    keys = list(range(phase, N, 2))
    tvec = [250.0, 750.0, 250.0, 750.0] if phase == 0 else [250.0, 750.0, 250.0, 750.0]
    for rot in range(4):
        tg = {keys[i]: tvec[(i + rot) % 4] for i in range(4)}
        for q in range(1, N + 1):
            zqD = [D[(k - q) % N] for k in range(N)]
            for r in rgrid:
                y0 = resp(r, q, D)
                y1 = resp(r, q, zqD)
                if y0 is None or y1 is None:
                    continue
                X = [[y0[k], y1[k]] for k in keys]
                yv = [tg[k] for k in keys]
                XtX = [[sum(X[i][rr] * X[i][cc] for i in range(4)) for cc in range(2)] for rr in range(2)]
                Xty = [sum(X[i][rr] * yv[i] for i in range(4)) for rr in range(2)]
                sol = ge(XtX, Xty)
                if sol is None:
                    continue
                pred = [sum(sol[j] * X[i][j] for j in range(2)) for i in range(4)]
                err = max(abs(pred[i] - yv[i]) for i in range(4))
                best.append((err, phase, rot, q, r, sol[0], sol[1]))
best.sort(key=lambda t: t[0])
for b in best[:20]:
    print(f"err={b[0]:10.4f} phase={b[1]} rot={b[2]} q={b[3]} r={b[4]:8.4f} a0={b[5]:9.4f} a1={b[6]:9.4f}")
