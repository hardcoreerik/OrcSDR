#!/usr/bin/env python3
"""Regenerates tests/pocsag_golden_vectors.inc.

Independent POCSAG encoder written from ITU-R M.584-2 Annex 1 (codeword layout
section 1.3, BCH(31,21) plus even parity section 1.4, numeric character set
Table 3, alphanumeric format section 2.2). It shares no code or tables with
apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp, so a mistake made on both sides of
a round trip cannot pass unnoticed.

Usage: python tools/pocsag_golden_vectors.py > tests/pocsag_golden_vectors.inc
"""
SYNC = 0x7CD215D8   # ITU-R M.584-2 Table 1
IDLE = 0x7A89C197   # ITU-R M.584-2 Table 2
GEN = 0x769         # x^10+x^9+x^8+x^6+x^5+x^3+1 (section 1.4)

# Table 3, indexed by the 4-bit code (bit 4..bit 1). 1110/1111: closing/opening bracket.
NUMERIC_CODE = {'0': 0, '1': 1, '2': 2, '3': 3, '4': 4, '5': 5, '6': 6, '7': 7, '8': 8, '9': 9,
                'U': 11, ' ': 12, '-': 13, ']': 14, '[': 15}


def parity_bits(info21):
    v = info21 << 10
    for b in range(30, 9, -1):
        if v & (1 << b):
            v ^= GEN << (b - 10)
    return v & 0x3FF


def codeword(info21):
    c31 = (info21 << 10) | parity_bits(info21)
    return (c31 << 1) | (bin(c31).count("1") & 1)


def address(capcode, function):
    return codeword(((capcode >> 3) << 2) | function)


def message(data20):
    return codeword((1 << 20) | data20)


def blocks(bits):
    return [int(''.join(map(str, bits[i:i + 20])), 2) for i in range(0, len(bits), 20)]


def numeric_payload(text):
    bits = []
    for ch in text:
        code = NUMERIC_CODE[ch]
        bits += [(code >> i) & 1 for i in range(4)]          # bit 1 first
    while len(bits) % 20:                                      # unused part filled with spaces
        bits += [(NUMERIC_CODE[' '] >> i) & 1 for i in range(4)]
    return blocks(bits)


def alpha_payload(text):
    bits = []
    for ch in text:
        bits += [(ord(ch) >> i) & 1 for i in range(7)]         # bit 1 first
    if len(bits) % 20 and 20 - len(bits) % 20 >= 7:           # never a codeword added only to finish the fill
        bits += [(0x04 >> i) & 1 for i in range(7)]            # End of Transmission, then Null
    while len(bits) % 20:
        bits.append(0)
    return blocks(bits)


def stream(pages, sync_xor=None, word_xor=None):
    """pages: (capcode, function, payload words). Returns every word of the
    transmission after the preamble: sync + 16 codewords per batch, closed by
    an idle batch. sync_xor: {batch: mask}. word_xor: {slot: mask}."""
    slots, cursor = [], 0
    for capcode, function, words in pages:
        slot = cursor
        while (slot // 2) % 8 != (capcode & 7) or slot % 2:
            slot += 1
        slots += [IDLE] * (slot - len(slots))
        slots.append(address(capcode, function))
        slots += [message(w) for w in words]
        cursor = len(slots)
    while len(slots) % 16:
        slots.append(IDLE)
    slots += [IDLE] * 16
    for slot, mask in (word_xor or {}).items():
        slots[slot] ^= mask
    out = []
    for b in range(len(slots) // 16):
        out.append(SYNC ^ (sync_xor or {}).get(b, 0))
        out += slots[b * 16:(b + 1) * 16]
    return out


CAP = 1234563  # frame 3
LONG = "".join(chr(65 + i % 26) for i in range(70))
VECTORS = []


def add(name, words, note):
    VECTORS.append((name, words, note))


add("numeric_every_symbol", stream([(CAP, 0, numeric_payload("0123456789 U-[]"))]),
    "ITU Table 3: digits, urgency, space, hyphen and both brackets")
add("numeric_space_filled", stream([(CAP, 0, numeric_payload("5551234"))]),
    "7 digits: the last codeword is filled with spaces")
add("function1_alpha", stream([(CAP, 1, alpha_payload("PAGE ME NOW"))]), "alpha payload, function 1")
add("function2_numeric", stream([(CAP, 2, numeric_payload("123456"))]), "numeric payload, function 2")
add("function0_alpha_payload", stream([(CAP, 0, alpha_payload("PAGE ME NOW"))]),
    "alpha payload on function 0: read as alpha only when configured")
three = [(1000 * 8 + 1, 3, alpha_payload(LONG)), (2000 * 8 + 1, 3, alpha_payload("SECOND PAGE")),
         (3000 * 8 + 2, 3, alpha_payload("THIRD PAGE"))]
add("three_pages_clean", stream(three), "70-character page crossing a batch boundary, then two more pages")
add("three_pages_sync_3bit_error", stream(three, sync_xor={1: 0b10000000100000001}),
    "second batch sync word has 3 bit errors")
dense = "".join(chr(65 + i % 26) for i in range(150))
add("dense_two_syncs_lost", stream([(1000 * 8 + 1, 3, alpha_payload(dense)),
                                    (2000 * 8 + 1, 3, alpha_payload("AFTER"))],
                                   sync_xor={1: 0b10000000100000001, 2: 0b10000000100000001}),
    "two damaged sync words in a row inside one long message")
def adjacent(address_xor):
    a1 = address(1 * 8 + 1, 3)
    a2 = address(2 * 8 + 3, 3) ^ address_xor      # it lands in slot 7: frame 3
    s = [IDLE, IDLE, a1] + [message(w) for w in alpha_payload("FIRST PAGE")] + [a2] + \
        [message(w) for w in alpha_payload("SECOND PAGE")]
    while len(s) % 16:
        s.append(IDLE)
    s += [IDLE] * 16
    out = []
    for b in range(len(s) // 16):
        out.append(SYNC)
        out += s[b * 16:(b + 1) * 16]
    return out
add("adjacent_pages_clean", adjacent(0), "page 2's address directly follows page 1's last word")
add("adjacent_address_lost", adjacent(0b10000010000100 << 1),
    "page 2's address has 3 bit errors: its payload must not join page 1")
two_one_bit = stream(three, word_xor={})
# page 2's address is the first non-idle word after page 1 in the third batch; find it
addr2 = address(2000 * 8 + 1, 3)
slots_flat = [w for i, w in enumerate(two_one_bit) if i % 17]
add("address_one_bit_error", [(w ^ (1 << 9)) if w == addr2 else w for w in two_one_bit],
    "page 2's address has one correctable bit error")
one_lost = stream([(1000 * 8 + 1, 3, alpha_payload(LONG))])
msg_slots = [i for i, w in enumerate(one_lost) if i % 17 and (w >> 31)]
bad = msg_slots[2]
add("alpha_word_lost", [(w ^ (0b10000010000100 << 1)) if i == bad else w for i, w in enumerate(one_lost)],
    "third message codeword has 3 bit errors: the gap is marked and the text after it stays aligned")
num_lost = stream([(1000 * 8 + 1, 0, numeric_payload("12345678901111122222"))])
msg_slots = [i for i, w in enumerate(num_lost) if i % 17 and (w >> 31)]
add("numeric_word_lost", [(w ^ (0b10000010000100 << 1)) if i == msg_slots[0] else w for i, w in enumerate(num_lost)],
    "first numeric codeword has 3 bit errors")

# The carrier dies after the page: the slicer then sees a constant bit stream, which reads as all-zero codewords
# (a valid address codeword for capcode 0). Real recordings end this way.
tail = stream([(CAP, 3, alpha_payload("LAST PAGE"))])
tail = tail[:17] + [0x00000000] * 34
add("dead_carrier_tail", tail, "a page, then 34 all-zero words (carrier gone): no phantom page")

# Every codeword carries bit errors (the multimon-ng BCH reference recordings are built this way): 1 and 2 bit errors are
# within what the code corrects, so the page must still come out.
def every_word_flipped(masks):
    words = stream([(CAP, 3, alpha_payload("REF PAGE"))])
    return [w ^ masks[i % len(masks)] if i % 17 else w for i, w in enumerate(words)]
add("every_word_1bit_error", every_word_flipped([1 << 7, 1 << 19, 1 << 3, 1 << 26]), "one bit error in every codeword")
add("every_word_2bit_error", every_word_flipped([(1 << 5) | (1 << 22), (1 << 1) | (1 << 14), (1 << 9) | (1 << 29)]),
    "two bit errors in every codeword")

# The first codeword after the second batch sync of this page holds a run of 16 zero bits.
# A receiver whose slicer centre drifts toward a long run loses the word at 512 bit/s (seen on the Pluto bench).
add("alpha_zero_run_after_sync", stream([(CAP, 3, alpha_payload("0003 ALPHA PAGE 0123456789"))]),
    "26-character page with a run of 16 zero bits in the word straight after the second batch sync")

def main():
    print("// Generated by tools/pocsag_golden_vectors.py from ITU-R M.584-2 Annex 1. Do not edit.")
    for name, words, note in VECTORS:
        print(f"// {note}")
        print(f"static const uint32_t kVec_{name}[] = {{")
        for i in range(0, len(words), 8):
            print("    " + ", ".join(f"0x{w:08X}u" for w in words[i:i + 8]) + ",")
        print("};")
    print("struct GoldenVector { const char* name; const uint32_t* words; size_t count; };")
    print("static const GoldenVector kGoldenVectors[] = {")
    for name, words, _ in VECTORS:
        print(f'    {{"{name}", kVec_{name}, sizeof(kVec_{name}) / sizeof(kVec_{name}[0])}},')
    print("};")


if __name__ == "__main__":
    main()
