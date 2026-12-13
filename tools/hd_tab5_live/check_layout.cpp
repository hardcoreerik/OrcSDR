// Model cold, fully associative LRU at two capacities. Count line fills,
// including write allocation, not physical cache misses or elapsed cycles.
#define HD_P1_EMBEDDED
#include "../hd_p1_replay.cpp"
#include <cassert>
#include <list>
#include <vector>

struct Cache {
    using List=std::list<unsigned>;
    unsigned capacity, fills=0;
    List lines;
    std::vector<List::iterator> position;
    explicit Cache(unsigned bytes):capacity(bytes/128),position(20000,lines.end()){}
    void touch(unsigned address){
        unsigned line=address/128;
        auto& p=position.at(line);
        if(p!=lines.end()) lines.splice(lines.begin(),lines,p);
        else {
            ++fills;
            if(lines.size()==capacity){
                position[lines.back()]=lines.end();
                lines.pop_back();
            }
            lines.push_front(line);
            p=lines.begin();
        }
    }
};

int main(){
    for(unsigned size:{131072u,262144u}){
        Cache writer(size), reader(size);
        for(unsigned j=0;j<metrics;++j) writer.touch(layout::physical(j));
        for(unsigned t=0;t<steps;++t){
            unsigned i=(t+n-pad)%n, first=i/2*5+(i&1)*3;
            for(unsigned j=0;j<3-(i&1);++j){
                unsigned logical=first+j;
                assert(layout::physical(cell(logical))==layout::ordered(logical));
                reader.touch(layout::ordered(logical));
            }
            reader.touch(metrics+8*t);
        }
        std::vector<bool> seen(metrics);
        for(unsigned i=0;i<metrics;++i){
            const unsigned pos=layout::physical(i);
            assert(pos<metrics && !seen[pos]);
            seen[pos]=true;
            assert(layout::physical(cell(i))==layout::ordered(i));
        }
        std::printf("%u %u %u %u\n",size,writer.fills,reader.fills,writer.fills+reader.fills);
    }
}
