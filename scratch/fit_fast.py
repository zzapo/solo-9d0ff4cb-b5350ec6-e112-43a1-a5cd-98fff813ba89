import math

N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TGT = {0: 250.0, 2: 750.0, 4: 250.0, 6: 750.0}


def solve_linear(A, b):
    n = len(b)
    M = [A[i][:] + [b[i]] for i in range(n)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(M[r][col]))
        if abs(M[piv][col]) < 1e-14:
            return None
        M[col], M[piv] = M[piv], M[col]
        pv = M[col][col]
        M[col] = [v / pv for v in M[col]]
        for r in range(n):
            if r != col:
                f = M[r][col]
                if f != 0:
                    M[r] = [M[r][j] - f * M[col][j] for j in range(n + 1)]
    return [M[i][n] for i in range(n)]


def solve_x(C, p, q):
    # x[k] - p*x[k-q] = C*d[k]
    A = [[0.0] * N for _ in range(N)]
    b = [0.0] * N
    for k in range(N):
        A[k][k] = 1.0
        A[k][(k - q) % N] -= p
        b[k] = C * D[k]
    return solve_linear(A, b)


def frac_close(x, denmax=12):
    # return (num,den) simple fraction close to x
    best = None
    for den in range(1, denmax + 1):
        num = round(x * den)
        err = abs(x - num / den)
        if best is None or err < best[0]:
            best = (err, num, den)
    return best


coefs = set()
for a in range(-6, 7):
    for b in range(1, 9):
        coefs.add(a / b)
coefs = sorted(coefs)

hits = []
for q in range(1, N + 1):
    for C in coefs:
        for p in coefs:
            x = solve_x(C, p, q)
            if x is None:
                continue
            # e[k] = g*x[k-q]; but g separable: define E[k]=x[k-q], and e = g E
            E = [x[(k - q) % N] for k in range(N)]
            # y[k] = A d[k] + B e[k] = A d[k] + Bg E[k]; fit A and H=B*g
            # use k=0,2 (both d nonzero)
            det = D[0] * E[2] - D[2] * E[0]
            if abs(det) < 1e-9:
                continue
            A = (TGT[0] * E[2] - TGT[2] * E[0]) / det
            H = (D[0] * TGT[2] - D[2] * TGT[0]) / det
            err = max(abs(A * D[k] + H * E[k] - TGT[k]) for k in TGT)
            if err < 1e-6:
                fa = frac_close(A)
                fh = frac_close(H)
                hits.append((q, C, p, A, H, fa, fh, err,
                             [round(v, 3) for v in E[0::2]]))

print("hits:", len(hits))
for h in sorted(hits, key=lambda t: (max(t[5][0], t[6][0]), t[0]))[:50]:
    q, C, p, A, H, fa, fh, err, Eev = h
    print(f"q={q} C={C:.4f} p={p:.4f} A={A:.6f}(~{fa[1]}/{fa[2]} err{fa[0]:.1e}) "
          f"H=Bg={H:.6f}(~{fh[1]}/{fh[2]} err{fh[0]:.1e}) fitErr={err:.1e} E_even={Eev}")
