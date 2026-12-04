// Lines of 49 characters 0/1 (orcsdr_ysf_iq_cli --voice-out) to 8 kHz mono s16 on stdout. Do not commit audio.
//   usage: params49_cli params49.txt > speech.s16
#include "orcsdr_vocoder.h"
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: params49_cli params49.txt > speech.s16\n"); return 2; }
    FILE *in = fopen(argv[1], "r");
    if (!in) { fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    static orc_vocoder v;
    orc_vocoder_reset(&v);
    char line[128];
    unsigned frames = 0;
    while (fgets(line, sizeof line, in)) {
        uint8_t bits[49];
        unsigned n = 0;
        for (; n < 49 && (line[n] == '0' || line[n] == '1'); ++n) bits[n] = (uint8_t)(line[n] - '0');
        int16_t pcm[160];
        if (n != 49 || !orc_vocoder_params49(&v, bits, 0, pcm)) { fprintf(stderr, "bad line %u\n", frames + 1); fclose(in); return 3; }
        if (fwrite(pcm, sizeof pcm[0], 160, stdout) != 160) { fclose(in); return 3; }
        ++frames;
    }
    const int read_failed = ferror(in);
    fclose(in);
    if (read_failed) { fprintf(stderr, "read error after %u frames\n", frames); return 3; }
    if (fflush(stdout) != 0 || ferror(stdout)) { fprintf(stderr, "cannot write the speech\n"); return 3; }
    fprintf(stderr, "%u voice frames\n", frames);
    return 0;
}
