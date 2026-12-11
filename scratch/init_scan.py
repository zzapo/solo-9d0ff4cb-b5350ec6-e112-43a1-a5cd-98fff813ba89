N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def run(q, H, init_mode, c=2/3):
    # ring/history u indexed globally; preload u[-q .. -1] via offset
    off = q + 2
    u = [0.0] * (H + 2 * q + 4)
    y = [0.0] * H
    # initialize history positions corresponding to t-q < 0 -> array index t-q+off
    for t in range(H):
        idx_e = t - q
        if idx_e < 0:
            if init_mode == "zero":
                e = 0.0
            elif init_mode == "D":
                e = float(D[(idx_e) % N])  # periodic table preload
            elif init_mode == "Dshift":
                e = float(D[(idx_e + 1) % N])
            elif init_mode == "const250":
                e = 250.0
            elif init_mode == "alt":
                e = 250.0 if (-idx_e) % 2 == 0 else 750.0
        else:
            e = u[idx_e + off]
        d = D[t % N]
        V = c * (d + e)
        y[t] = V
        u[t + off] = V - e
    return y


hits = 0
for q in range(1, 9):
    for H in [8, 16, 24, 32, 64]:
        for im in ["zero", "D", "Dshift", "const250", "alt"]:
            y = run(q, H, im)
            for W in range(0, H - N + 1):
                for parity in (0, 1):
                    sub = [y[W + k] for k in range(parity, N, 2)]
                    for rot in range(4):
                        rr = [sub[(i + rot) % 4] for i in range(4)]
                        if all(abs(rr[i] - TV[i]) < 1e-6 for i in range(4)):
                            print(f"MATCH q={q} H={H} init={im} W={W} parity={parity} rot={rot}")
                            hits += 1
print("hits", hits)
# show the most plausible: q=4,H=8,init=D
for im in ["zero", "D", "Dshift"]:
    y = run(4, 8, im)
    print("q4 H8", im, [round(v, 2) for v in y])
