from fractions import Fraction as F

N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TGT_EVEN = [250, 750, 250, 750]


def sim(epochs, q, c=F(2, 3), init="zero", order="scatter",
        open_g=F(1), report_epoch=None, report_phase=0):
    """Time-domain wave T-junction.
    State: stub outgoing history u_hist ring (or delay buffers).
    We implement recurrence per beat k over repeated epochs with global beat index t.
    d at global t = D[t % N].
    Return y sequence for the reported epoch (default last).
    """
    # We keep u[t] array globally; e[t] = open_g*u[t-q] (u negative index -> init)
    T = N * epochs
    u = [F(0) for _ in range(T + q + 2)]  # u at index t (t>=0); access t-q via helper
    def u_at(idx):
        if idx < 0:
            return F(0) if init == "zero" else None
        return u[idx]
    y = [F(0) for _ in range(T)]
    for t in range(T):
        d = D[t % N]
        e = open_g * u_at(t - q)
        # junction scatter (exact 3-port with factor c)
        V = c * (d + e)
        ut = V - e  # stub outgoing
        u[t] = ut
        y[t] = V  # load outgoing (load port incident 0)
    rep = report_epoch if report_epoch is not None else epochs - 1
    seg = y[rep * N:(rep + 1) * N]
    return seg


def check(name, seg):
    ev = [float(seg[k]) for k in range(0, N, 2)]
    od = [float(seg[k]) for k in range(1, N, 2)]
    for label, sub in [("even", ev), ("odd", od)]:
        for rot in range(4):
            rr = sub[rot:] + sub[:rot]
            if all(abs(rr[i] - TGT_EVEN[i]) < 1e-6 for i in range(4)):
                print(f"MATCH {name} {label} rot={rot}: {[str(seg[k]) for k in range(N)]}")
            if all(abs(-rr[i] - TGT_EVEN[i]) < 1e-6 for i in range(4)):
                print(f"MATCH-NEG {name} {label} rot={rot}")


for epochs in [1, 2, 3, 4, 8, 16]:
    for q in range(1, 9):
        seg = sim(epochs, q)
        check(f"ep{epochs} q{q} c2/3", seg)
print("scan done")
# print one-pass q=2 and q=4 full sequences
for q in [2, 4]:
    for ep in [1, 2]:
        seg = sim(ep, q, report_epoch=0)
        print(f"ep0 q={q}: y={[str(x) for x in seg]}")
