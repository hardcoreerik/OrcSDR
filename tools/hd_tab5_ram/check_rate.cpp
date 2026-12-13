#include "main/cu8_rate.hpp"
#include <cstdio>
#include <cstdlib>
int main(int argc,char** argv) {
    Cu8Rate c;
    if (argc!=2 || !c.reset(std::atoi(argv[1]))) return 2;
    for (const auto& row:c.table) {
        int sum=0;
        for (int v:row) sum+=v;
        if (sum!=32768) return 3;
    }
    int16_t data[Cu8Rate::symbol][2];
    int received=0;
    for (int block=0;block<320;++block) {
        int want=c.request();
        if (want<=0 || c.count>c.max_pairs ||
            std::fread(c.input+c.held,2,want,stdin)!=size_t(want)) return 4;
        received+=want;
        c.convert(data);
        const auto total=1LL*(block+1)*c.symbol*c.advance;
        if (c.phase!=total%c.den || received+11-c.held!=total/c.den) return 5;
        if (std::fwrite(data,1,sizeof(data),stdout)!=sizeof(data)) return 6;
    }
    std::fprintf(stderr,"input=%d clips=%d state=%zu\n",received,c.clips,sizeof(c));
}
