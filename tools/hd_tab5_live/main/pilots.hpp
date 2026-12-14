#pragma once
#include <complex>
namespace hd_pilots {
using Z=std::complex<float>;
// Smooth each sideband separately. Preserve edges and sharp channel changes.
// Carry the original left sample so the filter stays symmetric in place.
inline void smooth(Z (&p)[11]){
    Z left=p[0];
    for(unsigned i=1;i<10;++i){
        const Z center=p[i], right=p[i+1];
        const Z delta=(left-center)+(right-center);
        if(std::norm(delta)<std::norm(center))
            p[i]=center+delta*.25f;
        left=center;
    }
}
}
