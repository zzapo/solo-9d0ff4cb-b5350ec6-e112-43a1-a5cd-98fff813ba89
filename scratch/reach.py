import fractions as Fr

N = 8


def build_L(tau):
    q = 2 * tau
    c = Fr.Fraction(2, 3)
    # L maps d -> y ; derive matrix by applying the periodic solve per unit basis
    # u = solve (I + (1/3) Z^q) u = (2/3) d ; y = (2/3)(d + Z^q u)
    L = [[Fr.Fraction(0) for _ in range(N)] for _ in range(N)]
    for j in range(N):
        d = [Fr.Fraction(0)] * N
        d[j] = Fr.Fraction(1)
        # solve u[k] + (1/3) u[k-q] = (2/3) d[k]
        A = [[Fr.Fraction(0) for _ in range(N + 1)] for _ in range(N)]
        for k in range(N):
            A[k][k] = Fr.Fraction(1)
            A[k][(k - q) % N] += Fr.Fraction(1, 3)
            A[k][N] = c * d[k]
        for col in range(N):
            piv = next(r for r in range(col, N) if A[r][col] != 0)
            A[col], A[piv] = A[piv], A[col]
            pv = A[col][col]
            A[col] = [v / pv for v in A[col]]
            for r in range(N):
                if r != col and A[r][col] != 0:
                    f = A[r][col]
                    A[r] = [A[r][j] - f * A[col][j] for j in range(N + 1)]
        u = [A[i][N] for i in range(N)]
        for k in range(N):
            L[k][j] = c * (d[k] + u[(k - q) % N])
    return L


def matvec(L, v):
    return [sum(L[k][j] * v[j] for j in range(N)) for k in range(N)]


def invert(L):
    A = [L[i][:] + [Fr.Fraction(1 if i == j else 0) for j in range(N)] for i in range(N)]
    for col in range(N):
        piv = next(r for r in range(col, N) if A[r][col] != 0)
        A[col], A[piv] = A[piv], A[col]
        pv = A[col][col]
        A[col] = [v / pv for v in A[col]]
        for r in range(N):
            if r != col and A[r][col] != 0:
                f = A[r][col]
                A[r] = [A[r][j] - f * A[col][j] for j in range(2 * N)]
    return [row[N:] for row in A]


for tau in [1, 2]:
    L = build_L(tau)
    Linv = invert(L)
    T2 = [Fr.Fraction(1000 if k == 0 else 0) for k in range(N)]
    dstar = matvec(Linv, T2)
    print(f"tau={tau} L invertible; d* for T2 =", [float(x) for x in dstar])
    dround = [int(round(float(x))) for x in dstar]
    y = matvec(L, [Fr.Fraction(x) for x in dround])
    err = [float(y[k] - T2[k]) for k in range(N)]
    print("  rounded d:", dround, " max err mV:", max(abs(e) for e in err), " err:", [round(e, 4) for e in err])
    # also exact D1 response at tau=1
    D1 = [1000, 0, 1000, 0, 0, 0, 0, 0]
    yD1 = matvec(L, [Fr.Fraction(x) for x in D1])
    print("  L_", tau, "D1 =", [str(x) for x in yD1])
