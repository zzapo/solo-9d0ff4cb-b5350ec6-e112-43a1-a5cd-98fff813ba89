N = 8
D = [1000, 0, 1000, 0, 0, 0, 0, 0]
TV = [250, 750, 250, 750]


def simulate_int(H, q, divmode="trunc", compute="V", round_echo=False, init="zero"):
    # integer causal wave T-junction
    u = [0] * (H + q + 4)
    y = [0] * H
    for t in range(H):
        d = D[t % N]
        e = u[t - q] if t - q >= 0 else 0
        if compute == "V":
            num = 2 * (d + e)
            if divmode == "trunc":
                V = int(num / 3)  # C++ trunc toward zero (all nonnegative here)
            elif divmode == "floor":
                V = num // 3
            elif divmode == "round":
                V = (num + 1) // 3
            y[t] = V
            ut = V - e
        elif compute == "u_direct":
            # u = (2*d - e)/3 then V = d + e + u? no: V = u + e
            numu = 2 * d - e
            if divmode == "trunc":
                ut = int(numu / 3)
            elif divmode == "floor":
                ut = numu // 3
            elif divmode == "round":
                ut = (numu + (1 if numu >= 0 else -1)) // 3  # rough
            u[t] = ut
            V = ut + e
            y[t] = V
            continue
        u[t] = ut
    return y, u


for q in [1, 2, 3, 4, 5, 6, 7, 8]:
    for dm in ["trunc", "floor", "round"]:
        for comp in ["V", "u_direct"]:
            y, u = simulate_int(400, q, dm, comp)
            last = y[-8:]
            ev = last[0::2]
            # cycle detection on last 16
            print(f"q={q} {dm:5s} {comp:9s} last8={last} even={ev}")
    print()
print("TARGET even", TV)
