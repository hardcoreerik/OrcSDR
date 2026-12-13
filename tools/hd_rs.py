"""Shortened RS(96,88) check and repair in HD Radio audio transmission order."""


def tables():
    # alpha=2 in GF(256). Index zero of the log table is never used.
    exp = bytearray(255)
    log = bytearray(256)
    v = 1
    for i in range(255):
        exp[i] = v
        log[v] = i
        v = (v << 1) ^ (0x11D if v & 128 else 0)
    return bytes(exp), bytes(log)


EXP, LOG = tables()


def mul(a, b):
    return EXP[(LOG[a] + LOG[b]) % 255] if a and b else 0


def syndromes(word):
    result = []
    for root in EXP[1:9]:
        value = 0
        for byte in reversed(word):
            value = mul(value, root) ^ byte
        result.append(value)
    return result


def solve(rows):
    """Small augmented GF system, at most four equations."""
    for j in range(len(rows)):
        pivot = next((k for k in range(j, len(rows)) if rows[k][j]), None)
        if pivot is None:
            return None
        rows[j], rows[pivot] = rows[pivot], rows[j]
        scale = EXP[-LOG[rows[j][j]]]
        rows[j] = [mul(v, scale) for v in rows[j]]
        for k, row in enumerate(rows):
            if j != k and row[j]:
                factor = row[j]
                rows[k] = [
                    v ^ mul(factor, c) for v, c in zip(row, rows[j], strict=True)
                ]
    return [row[-1] for row in rows]


def repair(word):
    """Return (private corrected bytes, number of changed bytes), or None."""
    if len(word) != 96:
        return None
    s = syndromes(word)
    if not any(s):
        return bytes(word), 0
    # Each error contributes magnitude * (alpha ** position) ** k to S_k.
    # Fit the shortest monic recurrence, then locate its roots in transmitted positions.
    for degree in range(1, 5):
        coefficients = solve([s[j : j + degree + 1] for j in range(degree)])
        if coefficients is None:
            continue
        positions = []
        for i, x in enumerate(EXP[:96]):
            y = 1
            for a in reversed(coefficients):
                y = mul(y, x) ^ a
            if not y:
                positions.append(i)
        if len(positions) != degree:
            continue
        values = solve(
            [
                [EXP[(i * (j + 1)) % 255] for i in positions] + [s[j]]
                for j in range(degree)
            ]
        )
        if not values or not all(values):
            continue
        candidate = bytearray(word)
        for i, v in zip(positions, values, strict=True):
            candidate[i] ^= v
        if not any(syndromes(candidate)):
            return bytes(candidate), degree
    return None
