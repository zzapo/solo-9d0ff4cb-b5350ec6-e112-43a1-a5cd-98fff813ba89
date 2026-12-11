N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = (250, 750, 250, 750)


def trace_exact(H, q, c=2/3, g=1.0, phase=0):
    # causal wave junction, rational/float
    u = [0.0] * (H + q + 2)
    y = [0.0] * H
    for t in range(H):
        d = D[(t + phase) % N]
        e = g * (u[t - q] if t - q >= 0 else 0.0)
        V = c * (d + e)
        y[t] = V
        u[t] = V - e
    return y


def search_trace(y, label):
    H = len(y)
    hits = []
    # any start index a, step 2, four values matching TV or rotations
    for a in range(0, H - 6):
        sub = tuple(round(y[a + 2 * i], 6) for i in range(4))
        for rot in range(4):
            tgt = tuple(TV[(i + rot) % 4] for i in range(4))
            if sub == tgt:
                hits.append((a, rot))
    return hits


total = 0
for H in list(range(8, 81)) + [96, 128, 256, 512]:
    for q in range(1, 17):
        for c in [2/3, 1/2, 3/4, 1/3, 1.0, 0.6]:
            y = trace_exact(H, q, c)
            h = search_trace(y, "")
            if h:
                total += 1
                print(f"H={H} q={q} c={c:.3f} hits(start,rot)={h[:5]}")
print("total hits", total)
