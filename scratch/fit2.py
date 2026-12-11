import itertools

N = 8
D = [1000.0, 0, 1000.0, 0, 0, 0, 0, 0]
TGT = {0: 250.0, 2: 750.0, 4: 250.0, 6: 750.0}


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


def y_recurrence(a, r, q, d=D):
    # y[k] = a*d[k] + r*y[k-q]
    A = [[0.0] * N for _ in range(N)]
    b = [0.0] * N
    for k in range(N):
        A[k][k] = 1.0
        A[k][(k - q) % N] -= r
        b[k] = a * d[k]
    return ge(A, b)


hits = []
# Model 1: y = a d + r y_shift(q)
for q in range(1, N + 1):
    # solve a,r from equations at k=0,2 where d nonzero but y unknown...
    # Instead enumerate r on a fine rational-ish grid and solve a from k=0 equation
    # using periodic solve for unit d response... do linear: y = a*yd + r*... nonlinear in r? linear in (a,r) actually:
    # Build columns: y[k] - r y[k-q] = a d[k]; treat full system unknown y (N) + a + r -> N+2 unknowns, N eq -> underdetermined;
    # use anchor only at even indices as equations on y too. Simpler: grid r.
    for num in range(-9, 10):
        for den in range(1, 10):
            r = num / den
            # for each candidate a grid too, solve y
            for an in range(-9, 10):
                for ad in range(1, 10):
                    a = an / ad
                    y = y_recurrence(a, r, q)
                    if y is None:
                        continue
                    err = max(abs(y[k] - TGT[k]) for k in TGT)
                    if err < 1e-6:
                        hits.append(("y=a d+r yq", q, a, r, [round(y[k], 4) for k in range(N)]))
print("model1 hits", len(hits))
for h in hits[:20]:
    print(h)

# Model 2: two-delay structure: internal stub wave u: u[k]=c d[k]+p u[k-q2];
# y[k]=A d[k]+B u[k-q1]  (outbound delay q1 for the observed echo path?)
coefs = sorted(set(n / d for n in range(-6, 7) for d in range(1, 7)))
hits2 = []
for q2 in range(1, N + 1):
    for q1 in range(0, N + 1):
        for c in coefs:
            for p in coefs:
                u = y_recurrence(c, p, q2, D)  # u = c d + p u_shift
                if u is None:
                    continue
                U = [u[(k - q1) % N] for k in range(N)]
                det = D[0] * U[2] - D[2] * U[0]
                if abs(det) < 1e-9:
                    continue
                A = (TGT[0] * U[2] - TGT[2] * U[0]) / det
                B = (D[0] * TGT[2] - D[2] * TGT[0]) / det
                err = max(abs(A * D[k] + B * U[k] - TGT[k]) for k in TGT)
                if err < 1e-6:
                    hits2.append((q1, q2, c, p, A, B, [round(u[k], 3) for k in range(N)]))
print("model2 hits", len(hits2))
for h in hits2[:30]:
    print(h)
