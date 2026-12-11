import fractions as Fr

N = 8
D0 = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def periodic_y(D, q, c=Fr.Fraction(2, 3), p=None):
    # u[k] = c*d[k] + (c-1)*u[k-q]  (exact junction, open g=1)
    if p is None:
        p = c - 1
    A = [[Fr.Fraction(0) for _ in range(N + 1)] for _ in range(N)]
    for k in range(N):
        A[k][k] = Fr.Fraction(1)
        A[k][(k - q) % N] -= p
        A[k][N] = c * D[k]
    for col in range(N):
        piv = next((r for r in range(col, N) if A[r][col] != 0), None)
        if piv is None:
            return None
        A[col], A[piv] = A[piv], A[col]
        pv = A[col][col]
        A[col] = [v / pv for v in A[col]]
        for r in range(N):
            if r != col and A[r][col] != 0:
                f = A[r][col]
                A[r] = [A[r][j] - f * A[col][j] for j in range(N + 1)]
    u = [A[i][N] for i in range(N)]
    e = [u[(k - q) % N] for k in range(N)]
    y = [c * (D[k] + e[k]) for k in range(N)]
    return y


hit = 0
for phi in range(N):
    D = [D0[(k - phi) % N] for k in range(N)]  # table rephased by phi
    for q in range(1, N + 1):
        for c in [Fr.Fraction(2, 3), Fr.Fraction(1, 2), Fr.Fraction(3, 4), Fr.Fraction(1)]:
            y = periodic_y(D, q, c)
            if y is None:
                continue
            for parity in (0, 1):
                sub = [y[k] for k in range(parity, N, 2)]
                for rot in range(4):
                    rr = [sub[(i + rot) % 4] for i in range(4)]
                    if all(rr[i] == Fr.Fraction(TV[i]) for i in range(4)):
                        print(f"MATCH phi={phi} q={q} c={c} parity={parity} rot={rot} y={[str(v) for v in y]}")
                        hit += 1
print("hits", hit)
# Show the q=4 exact model for each phi even-key values
for phi in range(N):
    D = [D0[(k - phi) % N] for k in range(N)]
    y = periodic_y(D, 4)
    print("phi", phi, "D", D, "y_even", [str(y[k]) for k in (0, 2, 4, 6)])
