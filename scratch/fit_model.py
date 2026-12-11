import fractions as F
Fr = F.Fraction
N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TGT = {0: 250, 2: 750, 4: 250, 6: 750}


def solve_x(C, Dcoef, g, q):
    # x[k] = C*d[k] + Dcoef*e[k]; e[k] = g*x[(k-q)%N]
    M = [[Fr(0) for _ in range(N + 1)] for _ in range(N)]
    for k in range(N):
        M[k][k] = Fr(1)
        M[k][(k - q) % N] -= Dcoef * g
        M[k][N] = C * D[k]
    for col in range(N):
        piv = None
        for r in range(col, N):
            if M[r][col] != 0:
                piv = r
                break
        if piv is None:
            return None
        M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        M[col] = [v / pv for v in M[col]]
        for r in range(N):
            if r != col and M[r][col] != 0:
                f = M[r][col]
                M[r] = [M[r][j] - f * M[col][j] for j in range(N + 1)]
    return [M[i][N] for i in range(N)]


vals = sorted(set(Fr(a, b) for a in range(-4, 5) for b in range(1, 5)))
found = []
for q in range(1, N + 1):
    for C in vals:
        for Dcoef in vals:
            for g in vals:
                x = solve_x(C, Dcoef, g, q)
                if x is None:
                    continue
                e = [g * x[(k - q) % N] for k in range(N)]
                d0, d2 = D[0], D[2]
                det = d0 * e[2] - d2 * e[0]
                if det == 0:
                    continue
                A = (TGT[0] * e[2] - TGT[2] * e[0]) / det
                B = (d0 * TGT[2] - d2 * TGT[0]) / det
                if all(A * D[k] + B * e[k] == Fr(TGT[k]) for k in TGT):
                    nice = all(abs(float(v)) <= 4 and v.denominator <= 6
                               for v in (A, B, C, Dcoef, g))
                    found.append((nice, q, A, B, C, Dcoef, g,
                                  [str(e[k]) for k in (0, 2, 4, 6)]))
for f in sorted(found, key=lambda t: (not t[0], t[1]))[:60]:
    print(("NICE" if f[0] else "    "), "q=", f[1], "A=", f[2], "B=", f[3],
          "C=", f[4], "D=", f[5], "g=", f[6], "e_even=", f[7])
print("total", len(found))
