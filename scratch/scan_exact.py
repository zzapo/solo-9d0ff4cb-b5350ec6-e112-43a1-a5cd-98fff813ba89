import fractions as Fr

N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]


def exact3(c=Fr.Fraction(2, 3), refl_j=None, q=4, open_g=Fr.Fraction(1)):
    # Generic 3-port star with equal Z0 but allow junction factor c:
    # V = c*(d + e)  where e = returning branch incident
    # stub outgoing u = V - e = c*d + (c-1)*e
    # e[k] = open_g * u[k-q]
    # solve u[k] = c*d[k] + (c-1)*open_g*u[k-q]
    A = [[Fr.Fraction(0) for _ in range(N + 1)] for _ in range(N)]
    p = (c - 1) * open_g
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
    e = [open_g * u[(k - q) % N] for k in range(N)]
    V = [c * (D[k] + e[k]) for k in range(N)]
    y_load_out = V  # load port incident 0 -> b_load = V
    return u, e, V, y_load_out


target = [250, 750, 250, 750]
for q in range(1, 9):
    for c in [Fr.Fraction(2, 3), Fr.Fraction(1, 2), Fr.Fraction(2, 3),
              Fr.Fraction(4, 5), Fr.Fraction(3, 4), Fr.Fraction(1)]:
        r = exact3(c=c, q=q)
        if r is None:
            continue
        u, e, V, y = r
        for name, seq in [("y", y), ("V", V), ("e", e), ("u", u)]:
            ev = [seq[k] for k in range(0, 8, 2)]
            od = [seq[k] for k in range(1, 8, 2)]
            for label, sub in [("even", ev), ("odd", od)]:
                vals = [float(x) for x in sub]
                # check rotations and sign/scale variants
                for rot in range(4):
                    rr = vals[rot:] + vals[:rot]
                    if all(abs(rr[i] - target[i]) < 1e-6 for i in range(4)):
                        print(f"MATCH {name} {label} q={q} c={c} rot={rot}")
                    if all(abs(-rr[i] - target[i]) < 1e-6 for i in range(4)):
                        print(f"MATCH(-) {name} {label} q={q} c={c} rot={rot}")
print("done scanning exact-family rotations")
# Also print the canonical exact model q=4 full y for reference
r = exact3(q=4)
u, e, V, y = r
print("q=4 c=2/3 y =", [str(x) for x in y])
print("q=4 c=2/3 u =", [str(x) for x in u])
for q in range(1, 9):
    r = exact3(q=q)
    if r:
        print("q=", q, "y_even=", [str(r[3][k]) for k in (0, 2, 4, 6)],
              " y_odd=", [str(r[3][k]) for k in (1, 3, 5, 7)])
