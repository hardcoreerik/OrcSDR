// Synthetic ID3 text-encoding regressions. No broadcast data.
#include "main/program_text.hpp"
#include <cstdio>
#include <string>
#include <vector>
using namespace hd_transport;

static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);++failures;}}while(0)

// One PSD message for HD1 holding a single TIT2 frame: encoding byte, then `body`.
static std::string title(int encoding,const std::vector<uint8_t>& body){
    std::vector<uint8_t> b={0x21,0x00,0x51,0,0,'I','D','3',3,0,0,0,0,0,0,'T','I','T','2',0,0,0,0,0,0};
    b.push_back(uint8_t(encoding));
    b.insert(b.end(),body.begin(),body.end());
    const unsigned len=unsigned(body.size())+1;
    b[14]=uint8_t(len+10);b[22]=uint8_t(len);
    unsigned crc=65535;
    for(auto c:b){
        crc^=c;
        for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1)?0x8408:0);
    }
    b.push_back(uint8_t(~crc));b.push_back(uint8_t(~crc>>8));
    static ProgramText t{};
    t.reset(1,1);
    memcpy(t.buf,b.data(),b.size());t.used=unsigned(b.size());
    return t.parse()?t.title:"<rejected>";
}

int main(){
    CHECK(title(0,{'A','B','C'})=="ABC");
    // ISO-8859-1 accents fold to the plain letter the panel font can draw.
    CHECK(title(0,{'C','a','f',0xe9,' ',0xd1,'u'})=="Cafe Nu");
    // UTF-16, either byte order.
    CHECK(title(1,{0xff,0xfe,'H',0,'i',0})=="Hi");
    CHECK(title(1,{0xfe,0xff,0,'H',0,'i'})=="Hi");
    CHECK(title(1,{0xff,0xfe,'D',0,'o',0,'n',0,0x19,0x20,'t',0})=="Don't");
    // UTF-16 stops at its terminator and ignores a trailing odd byte.
    CHECK(title(1,{0xff,0xfe,'A',0,0,0,'B',0})=="A");
    CHECK(title(1,{0xff,0xfe,'A',0,'B'})=="A");
    // UTF-8: one character in, one character out, never a run of '?'.
    CHECK(title(3,{'B','e','y','o','n','c',0xc3,0xa9})=="Beyonce");
    CHECK(title(3,{'a',0xe2,0x80,0x93,'b',0xe2,0x80,0x9c,'c',0xe2,0x80,0x9d})=="a-b\"c\"");
    CHECK(title(3,{0xe6,0x97,0xa5,'x'})=="?x");
    // Malformed and truncated UTF-8 stays in bounds.
    CHECK(title(3,{'a',0xc3})=="a?");
    CHECK(title(3,{0x80,'a'})=="?a");
    // Output is capped at 64 characters.
    CHECK(title(0,std::vector<uint8_t>(100,'x'))==std::string(64,'x'));
    if(!failures)std::printf("check_metadata_text: all passed\n");
    return failures?1:0;
}
