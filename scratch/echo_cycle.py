import math
N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def rnd(x, mode):
    if mode == "round":
        return int(math.floor(x + 0.5)) if x >= 0 else -int(math.floor(-x + 0.5))
    if mode == "floor":
        return int(math.floor(x))
    if mode == "trunc":
        return int(x)


hits = []
for q in range(1, 9):
    for a_num, a_den in [(1,1),(1,2),(2,3),(3,4),(1,4),(3,2)]:
        for r_num, r_den in [(1,1),(-1,1),(1,2),(-1,2),(1,3),(-1,3),(2,3),(-2,3),(1,4),(-1,4)]:
            for qm in ["round", "floor", "trunc"]:
                for H in [64, 256, 1024]:
                    y = [0] * H
                    for t in range(H):
                        dq = D[(t - q) % N] if t - q >= 0 else 0
                        yq = y[t - q] if t - q >= 0 else 0
                        val = a_num / a_den * D[t % N] + r_num / r_den * yq
                        y[t] = rnd(val, qm)
                    last = y[-8:]
                    ev = last[0::2]
                    if ev == TV:
                        hits.append((q, a_num, a_den, r_num, r_den, qm, H, last))
                    # also check any period-aligned window in last 64 beats
                    for W in range(H - 64, H - N + 1, N):
                        w = y[W:W + N]
                        if w[0::2] == TV:
                            hits.append(("win", q, a_num, a_den, r_num, r_den, qm, W, w))
print("hits", len(hits))
for h in hits[:20]:
    print(h)
