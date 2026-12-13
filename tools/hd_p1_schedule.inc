// Offline serial producer/consumer model. Each group has 16 equal windows.
// Arguments: number of input frames, reports to skip on first job, cancel report.
#include <cstdlib>
int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const int count = std::atoi(argv[1]), skip = std::atoi(argv[2]), cancel = std::atoi(argv[3]);
    if (count < 1 || count > 10000 || skip < 0 || skip > 16 || cancel < 0 || cancel > 16)
        return 2;
    constexpr unsigned block = sizeof(Bank) / 16;
    Job job;
    bool empty = true;
    for (int group = 0; group <= count; ++group) {
        auto& incoming = w.bank[group % 2];
        const auto& retained = w.bank[1 - group % 2];
        bool blank = true, cancelled = false;
        int ready = 0;
        long long peak = 0, total = 0;
        for (int slot = 1; slot <= 16; ++slot) {
            if (group < count) {
                auto* dst = incoming.data() + block * (slot - 1);
                if (std::fread(dst, 1, block, stdin) != block) return 2;
                blank &= std::all_of(dst, dst + block, [](auto x) { return x == 0; });
            }
            if (group == 1 && cancel == slot) cancelled = true;
            if (empty || cancelled || (group == 1 && slot <= skip) || !job.running()) continue;
            const unsigned quota = job.done < segments ? 12 : 9;
            for (unsigned i = 0; i < quota && job.running(); ++i) {
                const auto start = std::chrono::steady_clock::now();
                job.step(retained);
                const long long ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - start).count();
                peak = std::max(peak, ns);
                total += ns;
            }
            if (job.ready()) ready = slot;
        }
        if (group) {
            const char* status = cancelled ? "cancel" : empty ? "blank" :
                job.failed ? "invalid" : job.ready() ? "publish" : "miss";
            std::fprintf(stderr, "%d %s %u %d %lld %lld %zu\n",
                         group, status, job.done, ready, peak, total, sizeof(job));
            if (!cancelled && !empty && job.ready() &&
                std::fwrite(w.bytes, 1, sizeof(w.bytes), stdout) != sizeof(w.bytes)) return 5;
        }
        // Retire before the next write into this bank, even on a missed deadline.
        job = Job{};
        empty = blank;
    }
    if (std::getchar() != EOF || std::ferror(stdin)) return 2;
    return std::fflush(stdout) ? 5 : 0;
}
