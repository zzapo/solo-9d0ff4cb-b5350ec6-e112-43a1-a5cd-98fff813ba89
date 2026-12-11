import itertools
N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]
KEYS = [0, 2, 4, 6]

coefs = [0.0, 0.25, 0.5, 0.75, 1.0, -0.25, -0.5, -0.75, -1.0, 2/3, -1/3, 1/3]
hits = []

for q in range(1, 9):
    for c0 in coefs:      # y direct d[k]
        for c1 in coefs:  # y delayed d[k-q]
            for c3 in coefs:  # y delayed state s[k-q]
                for g0 in coefs:   # s[k] direct d[k]
                    for g1 in coefs:  # s[k] delayed d[k-q]
                        for g3 in coefs:  # s[k] delayed s[k-q]
                            s = [0.0] * N
                            y = [0.0] * N
                            for k in range(N):
                                dq = D[k - q] if k - q >= 0 else 0
                                sq = s[k - q] if k - q >= 0 else 0
                                sk = g0 * D[k] + g1 * dq + g3 * sq
                                s[k] = sk
                                y[k] = c0 * D[k] + c1 * dq + c3 * sq
                            if all(abs(y[k] - TV[i]) < 1e-6 for i, k in enumerate(KEYS)):
                                hits.append((q, c0, c1, c3, g0, g1, g3, y))
print("rich one-pass hits:", len(hits))
for h in hits[:30]:
    print("q=", h[0], "y=", [round(v, 3) for v in h[7]],
          "c0,c1,c3=", h[1:4], "g0,g1,g3=", h[4:7])
