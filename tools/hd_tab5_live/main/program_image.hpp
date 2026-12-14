#pragma once
#include "image_object.hpp"
#include "service_guide.hpp"
namespace hd_transport {
// A collector belongs to one tuning session. Reset it when that session ends.
struct ProgramImage {
    ImageObject object{};
    unsigned program=0;
    int expected=-1;
    uint16_t port=0;
    void select(const Guide& guide,unsigned service,int id,uint32_t now){
        const uint16_t channel=service && service<=8?guide.art_port[service-1]:0;
        if(!channel || id<0 || id>65535 || service!=program || expected!=id || channel!=port)
            object={};
        program=service;expected=id;port=channel;
        object.age(program,now);
    }
    bool accepts(uint16_t channel)const{
        return channel && channel==port && expected>=0 && expected<=65535;
    }
    void receive(uint8_t* buffer,size_t capacity,uint32_t now,uint16_t channel,
                 const uint8_t* p,size_t n){
        if(accepts(channel))object.push(buffer,capacity,program,now,port,expected,p,n);
    }
    unsigned complete_bytes()const{return object.remaining?0:object.size;}
};

// Station logo for the selected program, kept apart from song art. PSD does
// not name a logo object, so hold the first object that starts on the port SIG
// advertises for this program. The owner resets this when the tune ends and
// must not give it the same buffer as ProgramImage.
struct ProgramLogo {
    ImageObject object{};
    unsigned program=0;
    uint16_t port=0;
    void select(const Guide& guide,unsigned service,uint32_t now){
        const uint16_t channel=service && service<=8?guide.logo_port[service-1]:0;
        // A guide that is briefly missing keeps the logo; another program or
        // another advertised port drops it.
        if(service!=program){object={};port=0;}
        else if(channel && port && channel!=port)object={};
        program=service;
        if(channel)port=channel;
        if(object.remaining)object.age(program,now);
    }
    bool accepts(uint16_t channel)const{return channel && channel==port;}
    void receive(uint8_t* buffer,size_t capacity,uint32_t now,uint16_t channel,
                 const uint8_t* p,size_t n){
        if(!accepts(channel) || !p || n<8 || complete_bytes())return;
        const uint16_t lot=uint16_t(p[2]|(p[3]<<8));
        object.push(buffer,capacity,program,now,port,object.size?object.id:lot,p,n);
    }
    unsigned complete_bytes()const{return object.remaining?0:object.size;}
};
}
