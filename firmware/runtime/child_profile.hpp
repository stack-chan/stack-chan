#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace stackchan::child {
// Keep admission smaller than a general Wasm parser. The loader still validates the module.
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool byte(uint8_t& out){if(p==end)return false;out=*p++;return true;}
    bool leb(uint32_t& out){
        out=0;
        for(unsigned shift=0;shift<35;shift+=7){
            uint8_t b{};if(!byte(b)||(shift==28 && (b&0xf0)))return false;
            out|=uint32_t(b&127)<<shift;
            if(!(b&128))return true;
        }
        return false;
    }
    bool sub(uint32_t n,Reader& section){
        if(size_t(end-p)<n)return false;
        section={p,p+n};p+=n;return true;
    }
    bool name(const char* text){
        uint32_t n{};if(!leb(n)||n!=std::strlen(text)||size_t(end-p)<n)return false;
        if(std::memcmp(p,text,n))return false;
        p+=n;
        return true;
    }
    bool done() const {return p==end;}
};
inline bool childProfile(const uint8_t* data,size_t size) {
    constexpr uint8_t magic[]{0,97,115,109,1,0,0,0};
    if(!data || size<8 || std::memcmp(data,magic,8))return false;
    Reader module{data+8,data+size},s{};
    unsigned previous=0,types=0,functions=0,imports=0;
    bool memory=false,code=false,exports=false;
    auto valueType=[](uint8_t b){return b>=0x7c && b<=0x7f;};
    while(!module.done()){
        uint8_t id{};uint32_t bytes{},count{};
        if(!module.byte(id)||id<=previous||!module.leb(bytes)||!module.sub(bytes,s) || !s.leb(count))return false;
        previous=id;
        switch(id){
        case 1: // Scalar function types; no recursive reference-type metadata.
            if(!count || count>64)return false;
            types=count;
            for(unsigned i=0;i<count;++i){
                uint8_t kind{},v{};uint32_t args{},results{};
                if(!s.byte(kind)||kind!=0x60||!s.leb(args)||args>16)return false;
                while(args--)if(!s.byte(v)||!valueType(v))return false;
                if(!s.leb(results)||results>1)return false;
                while(results--)if(!s.byte(v)||!valueType(v))return false;
            }
            if(!s.done())return false;
            break;
        case 2: {
            if(count!=1 || !s.name("stackchan") || !s.name("call"))return false;
            uint8_t kind{};uint32_t type{};
            if(!s.byte(kind)||kind!=0||!s.leb(type)||type>=types||!s.done())return false;
            imports=1;break;
        }
        case 3:
            if(!count || count>128)return false;
            functions=count;
            for(unsigned i=0;i<count;++i){uint32_t type{};if(!s.leb(type)||type>=types)return false;}
            if(!s.done())return false;
            break;
        case 5: {
            uint32_t flags{},minimum{},maximum{};
            if(count!=1||!s.leb(flags)||flags!=1||!s.leb(minimum)||!s.leb(maximum)||
               !minimum||minimum>maximum||maximum>2||!s.done())return false;
            memory=true;break;
        }
        case 6:
            if(count>32 || count>bytes)return false;
            break;
        case 7:
            if(count!=3)return false;
            // The native loader checks exact event/version signatures. Restrict all other exports.
            {
                unsigned mask=0;
                for(unsigned i=0;i<count;++i){
                    auto alternative=s;
                    uint8_t kind{};uint32_t index{};unsigned bit{};
                    if(s.name("memory"))bit=1;
                    else {s=alternative;if(s.name("stackchan_abi_version"))bit=2;
                    else {s=alternative;if(s.name("stackchan_event"))bit=4;else return false;}}
                    if(mask&bit || !s.byte(kind) || !s.leb(index) ||
                       (bit==1 ? kind!=2 || index!=0 : kind!=0 || index<imports || index>=imports+functions))return false;
                    mask|=bit;
                }
                if(mask!=7 || !s.done())return false;
            }
            exports=true;break;
        case 10:
            if(count!=functions)return false;
            for(unsigned i=0;i<count;++i){
                Reader body{};uint32_t size{},blocks{},locals=0;
                if(!s.leb(size)||!size||size>16384||!s.sub(size,body)||!body.leb(blocks)||blocks>64)return false;
                while(blocks--){
                    uint32_t n{};uint8_t type{};
                    if(!body.leb(n)||n>256-locals||!body.byte(type)||!valueType(type))return false;
                    locals+=n;
                }
                if(body.done())return false;
            }
            if(!s.done())return false;
            code=true;break;
        case 11:
            if(count>32 || count>bytes)return false;
            break;
        // No table, elements, start function, bulk-memory data count, tags or custom metadata.
        default:return false;
        }
    }
    return types&&functions&&memory&&exports&&code;
}
}
