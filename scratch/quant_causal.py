from fractions import Fraction as Fr

N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def qint(x, mode):
    if mode == "none":
        return x
    if mode == "round":
        return float(int(round(x)))  # banker's? fine for .5 rare
    if mode == "floor":
        return float(int(__import__('math').floor(x)))
    if mode == "trunc":
        return float(int(x))


def sim(H, q, alpha, beta, zcoef_d, zcoef_e, g, qmode, qsignals, dphase=0, yoffset=0):
    # y_t = alpha*d_t + beta*e_t ; z_t = zcoef_d*d_t + zcoef_e*e_t ; e_t = g*z_{t-q}
    z = [0.0] * (H + q + 2)
    y = [0.0] * H
    for t in range(H):
        d = D[(t + dphase) % N]
        e = g * (z[t - q] if t - q >= 0 else 0.0)
        if "e" in qsignals:
            e = qint(e, qmode)
        V = alpha * d + beta * e
        if "V" in qsignals:
            V = qint(V, qmode)
        y[t] = V
        zt = zcoef_d * d + zcoef_e * e
        if "z" in qsignals:
            zt = qint(zt, qmode)
        z[t] = zt
    return y


def window_match(y, H, rot=0, parity=0):
    W = H - N
    if W < 0:
        return None
    keys = [W + k for k in range(parity, N, 2)]  # global beats in last window
    sub = [y[k] for k in keys]
    tgt = [TV[(i + rot) % 4] for i in range(4)]
    if all(abs(sub[i] - tgt[i]) < 1e-6 for i in range(4)):
        return sub
    return None


# Focused scan: exact physical coefficients + quantization variants
found = []
for H in [8, 16, 24, 32, 40, 48, 64, 96, 128, 256]:
    for q in range(1, 9):
        for qm in ["round", "floor", "trunc"]:
            for qs in [("V", "z"), ("V",), ("z",), ("V", "z", "e"), ("z", "e"), ("V", "e", "z")]:
                y = sim(H, q, 2/3, 2/3, 2/3, -1/3, 1.0, qm, qs)
                for parity in (0, 1):
                    for rot in range(4):
                        m = window_match(y, H, rot, parity)
                        if m:
                            found.append(("exact", H, q, qm, qs, parity, rot, m))
print("exact-quant hits:", len(found))
for f in found[:20]:
    print(f)

# Broad scan: simple echo models with quantized state, small grid
coefs = [0.0, 0.25, 0.5, 0.75, 1.0, -0.25, -0.5, -0.75, -1.0, 2/3, -1/3, 1/3]
found2 = []
for H in [16, 32, 64]:
    for q in range(1, 9):
        for a in coefs:
            for b in coefs:
                for zd in coefs:
                    for ze in coefs:
                        y = sim(H, q, a, b, zd, ze, 1.0, "round", ("V", "z"))
                        m = window_match(y, H, 0, 0)
                        if m:
                            found2.append((H, q, a, b, zd, ze, m))
print("broad-quant hits:", len(found2))
for f in found2[:20]:
    print(f)
