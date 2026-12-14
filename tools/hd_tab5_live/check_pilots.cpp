#include "main/pilots.hpp"
#include <cassert>
#include <cstdio>
#include <random>
int main(){
    using namespace hd_pilots;
    std::mt19937 rng(919);
    std::normal_distribution<float> noise(0,0.12f);
    double raw=0,filtered=0;
    for(int k=0;k<5000;++k){
        Z truth[11],p[11];
        for(int j=0;j<11;++j){
            truth[j]=std::polar(1.f+0.025f*j,k*0.01f+j*0.14f);
            p[j]=truth[j]+Z(noise(rng),noise(rng));
            raw+=std::norm(p[j]-truth[j]);
        }
        smooth(p);
        for(int j=0;j<11;++j)filtered+=std::norm(p[j]-truth[j]);
    }
    assert(filtered<0.75*raw);
    Z sharp[11]{};
    sharp[3]=1;sharp[4]=-1;sharp[5]=1;
    smooth(sharp);
    assert(sharp[4]==Z(-1,0));
    Z linear[11]{};
    for(int j=0;j<11;++j)linear[j]=Z(j+1,2*j+1);
    smooth(linear);
    for(int j=0;j<11;++j)assert(linear[j]==Z(j+1,2*j+1));
    printf("synthetic MSE ratio %.3f\n",filtered/raw);
}
