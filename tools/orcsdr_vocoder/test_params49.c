// Host test for orc_vocoder_params49().
//   gcc -std=gnu11 -Wall -Icomponents/mbelib -Icomponents/orcsdr_vocoder components/mbelib/{mbelib,ambe3600x2450,ambe3600x2400,ecc}.c
//       components/orcsdr_vocoder/orcsdr_vocoder.c tools/orcsdr_vocoder/test_params49.c -lm -o t && ./t
#include "orcsdr_vocoder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(p) do { if (!(p)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #p); exit(2); } } while (0)

static long energy(const int16_t *pcm) {
    long sum = 0;
    for (int i = 0; i < 160; ++i) sum += labs((long)pcm[i]);
    return sum;
}

int main(void) {
    static orc_vocoder v;
    uint8_t bits[49] = {0};
    int16_t pcm[160];
    orc_vocoder_reset(&v);
    memset(pcm, 0x55, sizeof pcm);
    REQUIRE(!orc_vocoder_params49(&v, NULL, 0, pcm));
    REQUIRE(energy(pcm) == 0);
    bits[7] = 2;
    memset(pcm, 0x55, sizeof pcm);
    REQUIRE(!orc_vocoder_params49(&v, bits, 0, pcm));
    REQUIRE(energy(pcm) == 0);
    REQUIRE(!orc_vocoder_params49(&v, bits, 0, NULL));
    bits[7] = 0;
    /* A fixed voiced parameter set produces sound, bounded in level. */
    long total = 0;
    for (int n = 0; n < 20; ++n) {
        REQUIRE(orc_vocoder_params49(&v, bits, 0, pcm));
        for (int i = 0; i < 160; ++i) REQUIRE(pcm[i] >= -30000 && pcm[i] <= 30000);
        total += energy(pcm);
    }
    REQUIRE(total > 0);
    /* Four or more unreliable frames in a row fade to silence rather than ring on. */
    for (int n = 0; n < 6; ++n) REQUIRE(orc_vocoder_params49(&v, bits, 27, pcm));
    REQUIRE(energy(pcm) == 0);
    puts("vocoder params49 tests passed");
    return 0;
}
