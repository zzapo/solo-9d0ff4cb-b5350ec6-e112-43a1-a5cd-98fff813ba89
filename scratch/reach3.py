import fractions as Fr
N = 8


def solve_sys(A, b):
    n = len(b)
    M = [A[i][:] + [b[i]] for i in range(n)]
    for col in range(n):
        piv = next((r for r in range(col, n) if M[r][col] != 0), None)
        if piv is None:
            return None
        M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        M[col] = [v / pv for v in M[col]]
        for r in range(n):
            if r != col and M[r][col] != 0:
                f = M[r][col]
                M[r] = [M[r][j] - f * M[col][j] for j in range(n + 1)]
    return [M[i][n] for i in range(n)]


def build_L(tau):
    q = 2 * tau
    c = Fr.Fraction(2, 3)
    L = [[Fr.Fraction(0) for _ in range(N)] for _ in range(N)]
    for j in range(N):
        d = [Fr.Fraction(0)] * N
        d[j] = Fr.Fraction(1)
        A = [[Fr.Fraction(0) for _ in range(N)] for _ in range(N)]
        for k in range(N):
            A[k][k] = Fr.Fraction(1)
            A[k][(k - q) % N] += Fr.Fraction(1, 3)
        u = solve_sys(A, [c * d[k] for k in range(N)])
        assert u is not None, (tau, j)
        for k in range(N):
            L[k][j] = c * (d[k] + u[(k - q) % N])
    return L


def det(M):
    n = len(M)
    M = [r[:] for r in M]
    d = Fr.Fraction(1)
    for col in range(n):
        piv = next((r for r in range(col, n) if M[r][col] != 0), None)
        if piv is None:
            return Fr.Fraction(0)
        if piv != col:
            M[col], M[piv] = M[piv], M[col]
            d = -d
        pv = M[col][col]
        d *= pv
        M[col] = [v / pv for v in M[col]]
        for r in range(n):
            if r != col and M[r][col] != 0:
                f = M[r][col]
                M[r] = [M[r][j] - f * M[col][j] for j in range(n)]
    return d


for tau in [1, 2]:
    L = build_L(tau)
    print("tau", tau, "det L =", det(L))
    T2 = [Fr.Fraction(1000 if k == 0 else 0) for k in range(N)]
    dstar = solve_sys(L, T2)
    print("  d*:", [None if x is None else round(float(x), 3) for x in dstar])
    if dstar:
        dround = [int(round(float(x))) for x in dstar]
        y = [sum(L[k][j] * dround[j] for j in range(N)) for k in range(N)]
        print("  rounded d:", dround)
        print("  err:", [round(float(y[k] - T2[k]), 4) for k in range(N)])
    D1 = [1000, 0, 1000, 0, 0, 0, 0, 0]
    yD1 = [sum(L[k][j] * Fr.Fraction(D1[j]) for j in range(N)) for k in range(N)]
    print("  L D1:", [str(x) for x in yD1])
