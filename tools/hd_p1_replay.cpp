// Independent offline MP1 P1 replay decoder. Physical PM signed metrics on stdin.
// SY_IDD_1011s sections 9 and 10. Only emit closed paths, without L2 claims.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>

namespace {
constexpr unsigned n = 146176, pad = 32, steps = n + 2 * pad;
#ifdef HD_STORE_PATH
constexpr unsigned chunk = 1024, rows = steps;
constexpr unsigned path_index(unsigned t) { return t; }
#else
constexpr unsigned chunk = 2048, rows = chunk;
constexpr unsigned path_index(unsigned t) { return t % chunk; }
#endif
constexpr unsigned segments = (steps + chunk - 1) / chunk;
using Scores = std::array<int32_t, 64>;
constexpr unsigned metrics = 16 * 32 * 20 * 36;
#ifdef HD_PACK4
using Bank = std::array<uint8_t, metrics / 2>;
// Symmetric midtread quantizer. Preserve erasures and saturate both tails.
constexpr unsigned nibble(int x) {
    const int magnitude = std::min(7, ((x < 0 ? -x : x) + 6) / 12);
    return (x < 0 ? -magnitude : magnitude) & 15;
}
constexpr int unpack(unsigned x) {
    return static_cast<int>((x & 15) ^ 8) - 8;
}
static_assert(unpack(nibble(-128)) == -7 && unpack(nibble(127)) == 7);
static_assert(unpack(nibble(-5)) == 0 && unpack(nibble(6)) == 1);
#else
using Bank = std::array<int8_t, metrics>;
#endif
struct Workspace {
    Bank bank[2];  // retain space for the next producer
#ifndef HD_STORE_PATH
    std::array<uint16_t,64> saved[segments];
#endif
    Scores scores, next;
    uint64_t path[rows];
    uint8_t bytes[n / 8];
};
#ifdef HD_P1_EMBEDDED
Workspace* target_workspace;
#else
Workspace w;
#endif
#ifdef HD_STORE_PATH
static_assert(sizeof(Workspace) == 2 * sizeof(Bank) + 1188704);
// Worst absolute path score, even if all three inputs are -128.
static_assert(steps * 384u < INT32_MAX);
#else
static_assert(sizeof(Workspace) == 2 * sizeof(Bank) + 44384);
#endif

int metric(const Bank& bank, unsigned index) {
#ifdef HD_PACK4
    return unpack(bank[index / 2] >> (4 * (index & 1)));
#else
    return bank[index];
#endif
}

constexpr unsigned cell(unsigned index) {
    constexpr unsigned order[] = {5,1,9,3,7,4,8,0,6,2};
    const unsigned p = 2 * order[index % 10] + index % 20 / 10;
    const unsigned b = (index / 20 + 7 * p) % 16;
    const unsigned k = index / 320;
    const unsigned row = 11 * k % 32;
    const unsigned column = (11 * k + k / 288) % 36;
    return ((b * 32 + row) * 20 + p) * 36 + column;
}

constexpr int sign(unsigned x) {
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return (x & 1) ? 1 : -1;
}

namespace layout {
#ifdef HD_TILE4
#if defined(HD_PACK4) || defined(HD_SCHEDULE)
#error "HD_TILE4 requires byte input from the tiled producer"
#endif
// Inverse of the original 32 x 36 permutation for one partition.
constexpr unsigned offset(unsigned k){
    return (k/128*32+k%32)*80+(k/32)%4;
}
constexpr auto offsets=[]{
    std::array<uint16_t,1152> table{};
    for(unsigned k=0;k<table.size();++k){
        const unsigned row=11*k%32, col=(11*k+k/288)%36;
        table[row*36+col]=uint16_t(offset(k));
    }
    return table;
}();
constexpr unsigned physical(unsigned j){
    return j/23040*23040 + j/36%20*4 + offsets[j/720%32*36+j%36];
}
constexpr auto bases=[]{
    std::array<uint32_t,320> result{};
    for(unsigned j=0;j<320;++j) result[j]=physical(cell(j));
    return result;
}();
constexpr unsigned ordered(unsigned i){
    return bases[i%320]+offset(i/320);
}
#else
constexpr unsigned physical(unsigned j){return j;}
constexpr unsigned ordered(unsigned i){return cell(i);}
#endif
}

template<bool trace>
void advance(unsigned t, const Bank& bank) {
#ifdef HD_P1_EMBEDDED
    auto& w=*target_workspace;
#endif
    const unsigned i = (t + n - pad) % n;
    const unsigned first = i / 2 * 5 + (i & 1) * 3;
    const int a = metric(bank, layout::ordered(first));
    const int b = metric(bank, layout::ordered(first + 1));
    const int c = i & 1 ? 0 : metric(bank, layout::ordered(first + 2));
#ifdef HD_SCALAR_REFERENCE
    uint64_t decisions = 0;
    for (unsigned state = 0; state < 64; ++state) {
        const unsigned word = 2 * state;
        const int gain = a * sign(word & 0133) + b * sign(word & 0171) + c * sign(word & 0165);
        const int left = w.scores[word % 64] + gain;
        const int right = w.scores[word % 64 + 1] - gain;
        w.next[state] = std::max(left, right);
        if constexpr (trace) decisions |= uint64_t(right > left) << state;
    }
    if constexpr (trace) w.path[path_index(t)] = decisions;
    w.scores = w.next;
#else
    // Flipping either end bit complements all three encoder outputs.
    // Each predecessor pair therefore serves two destinations.
    static constexpr auto pattern = [] {
        std::array<uint8_t, 32> table{};
        for (unsigned k = 0; k < 32; ++k) {
            const unsigned word = k * 2;
            table[k] = (sign(word & 0133) > 0) | ((sign(word & 0171) > 0) << 1)
                       | ((sign(word & 0165) > 0) << 2);
        }
        return table;
    }();
    const int plus = a + b, minus = a - b;
    const int gains[] = {-plus-c, minus-c, -minus-c, plus-c,
                         -plus+c, minus+c, -minus+c, plus+c};
    // Checkpoints and frame endpoints are even, so they always use scores.
    static_assert(chunk % 2 == 0 && steps % 2 == 0);
    const auto& in = (t & 1) ? w.next : w.scores;
    auto& out = (t & 1) ? w.scores : w.next;
    uint32_t lo = 0, hi = 0;
    for (unsigned k = 0; k < 32; ++k) {
        const int g = gains[pattern[k]];
        const int l = in[k*2], r = in[k*2+1];
        const int u = l+g, v = r-g, x = l-g, y = r+g;
        out[k] = std::max(u, v);
        out[k+32] = std::max(x, y);
        if constexpr (trace) {
            lo |= uint32_t(v > u) << k;
            hi |= uint32_t(y > x) << k;
        }
    }
    if constexpr (trace) w.path[path_index(t)] = lo | (uint64_t(hi) << 32);
#endif
}

// One segment per call. A single owner must finish or cancel before reusing w.
constexpr unsigned terminal_seed() {
    unsigned seed = 1023;
    for (unsigned i = 0; i < n; ++i)
        seed = (seed >> 1) | (((seed ^ (seed >> 9)) & 1) << 10);
    return seed;
}

struct Job {
    unsigned done = 0, state = 0, end = 0, begin = 0, seed = terminal_seed();
    bool failed = false;

    bool running() const { return !failed && done < 2 * segments; }
    bool ready() const { return !failed && done == 2 * segments; }

    void step(const Bank& bank) {
#ifdef HD_P1_EMBEDDED
        auto& w=*target_workspace;
#endif
        if (!running()) return;
        const bool reverse = done >= segments;
        const unsigned part = reverse ? 2 * segments - done - 1 : done;
        const unsigned start = part * chunk, stop = std::min(steps, start + chunk);
        if (!reverse) {
            if (!done) w.scores.fill(0);
#ifdef HD_STORE_PATH
            for (unsigned t = start; t < stop; ++t) advance<true>(t, bank);
#else
            // Six steps reach any state. Relative spread <= 6 * 2 * 3 * 128.
            const auto floor = *std::min_element(w.scores.begin(), w.scores.end());
            for (unsigned j = 0; j < 64; ++j) {
                const int delta = w.scores[j] - floor;
                if (delta > 4608) {
                    failed = true;
                    return;
                }
                w.saved[part][j] = static_cast<uint16_t>(delta);
            }
            for (unsigned t = start; t < stop; ++t) advance<false>(t, bank);
#endif
            if (++done == segments)
                state = std::max_element(w.scores.begin(), w.scores.end()) - w.scores.begin();
            return;
        }
#ifndef HD_STORE_PATH
        std::copy(w.saved[part].begin(), w.saved[part].end(), w.scores.begin());
        for (unsigned t = start; t < stop; ++t) advance<true>(t, bank);
#endif
        for (unsigned t = stop; t-- > start;) {
            if (t == pad + n - 1) end = state;
            if (t >= pad && t < pad + n) {
                const unsigned i = t - pad;
                // Undo one whitening shift in traceback order. New bits 10
                // and 8 recover old bit 0. Avoid a frame-sized final pass.
                const unsigned bit = seed >> 10;
                seed = ((seed << 1) & 2047) | ((bit ^ (seed >> 8)) & 1);
                if (i % 8 == 7) w.bytes[i / 8] = 0;
                w.bytes[i / 8] |= ((state >> 5) ^ bit) << (i % 8);
            }
            state = (state * 2 + ((w.path[path_index(t)] >> state) & 1)) % 64;
            if (t == pad) begin = state;
        }
        if (++done == 2 * segments) failed = begin != end || seed != 1023;
    }
};
}

#if defined(HD_P1_EMBEDDED)
// The live test owns the workspace and drives Job directly.
#elif defined(HD_SCHEDULE)
#include "hd_p1_schedule.inc"
#else
int main() {
#ifdef HD_PACK4
    // CLI adapter only. A streaming producer can store each pair directly.
    std::array<int8_t, 256> block;
    static_assert(metrics % block.size() == 0);
    for (unsigned offset = 0; offset < metrics; offset += block.size()) {
        if (std::fread(block.data(), 1, block.size(), stdin) != block.size()) return 2;
        for (unsigned i = 0; i < block.size(); i += 2)
            w.bank[0][(offset + i) / 2] = nibble(block[i]) | (nibble(block[i+1]) << 4);
    }
    if (std::getchar() != EOF || std::ferror(stdin)) return 2;
#else
#ifdef HD_TILE4
    for(unsigned j=0;j<metrics;j+=720){
        int8_t input[720];
        if(std::fread(input,1,sizeof(input),stdin)!=sizeof(input)) return 2;
        for(unsigned i=0;i<720;++i) w.bank[0][layout::physical(j+i)]=input[i];
    }
    if(std::getchar()!=EOF || std::ferror(stdin)) return 2;
#else
    if (std::fread(w.bank[0].data(), 1, sizeof(Bank), stdin) != sizeof(Bank) ||
        std::getchar() != EOF || std::ferror(stdin)) return 2;
#endif
#endif
    if (std::all_of(w.bank[0].begin(), w.bank[0].end(), [](auto x) { return !x; })) return 3;
    const auto start = std::chrono::steady_clock::now();
    Job job;
    while (job.running()) job.step(w.bank[0]);
    const bool closed = job.ready();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "workspace=%zu closed=%d us=%lld\n", sizeof(w), int(closed), (long long)us);
    if (!closed) return 4;
    return std::fwrite(w.bytes, 1, sizeof(w.bytes), stdout) == sizeof(w.bytes) && !std::fflush(stdout) ? 0 : 5;
}
#endif
