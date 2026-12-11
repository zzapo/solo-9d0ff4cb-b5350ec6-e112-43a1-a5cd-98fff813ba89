from fractions import Fraction as Fr

N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def qround(x, mode):
    # x: Fraction
    if mode == "round":  # half up
        n, d = x.numerator, x.denominator
        q, r = divmod(abs(n), d)
        if 2 * r >= d:
            q += 1
        return q if n >= 0 else -q
    if mode == "floor":
        return int(x.__floor__())
    if mode == "ceil":
        return int(x.__ceil__())
    if mode == "trunc":
        return int(x)


def run_quant(q=4, rounds=2000, qmode="round", quant_signals=("V", "u"),
              c=Fr(2, 3), g=Fr(1)):
    u = [0] * N
    y = [0] * N
    for it in range(rounds):
        un = [0] * N
        yn = [0] * N
        for k in range(N):
            e = g * u[(k - q) % N]
            V = c * (D[k] + e)
            if "e" in quant_signals:
                e = Fr(qround(e, qmode))
            if "V" in quant_signals:
                V = Fr(qround(V, qmode))
            ut = V - e
            if "u" in quant_signals:
                ut = Fr(qround(ut, qmode))
            un[k] = ut
            yn[k] = V
        u = un
        y = yn
    return y, u


for q in [2, 3, 4, 5]:
    for qm in ["round", "floor", "ceil", "trunc"]:
        for qsig in [("V", "u"), ("V",), ("u",), ("V", "u", "e"), ("u", "e")]:
            y, u = run_quant(q=q, qmode=qm, quant_signals=qsig, rounds=1000)
            ev = [int(y[k]) for k in range(0, 8, 2)]
            mark = "  <<< MATCH" if ev == TV else ""
            if mark or (max(abs(ev[i] - TV[i]) for i in range(4)) <= 60):
                print(f"q={q} {qm:5s} qsig={','.join(qsig):14s} y_even={ev} y={[int(v) for v in y]} u={[int(v) for v in u]}{mark}")
print("target", TV)
