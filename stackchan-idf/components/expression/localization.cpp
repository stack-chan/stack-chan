#include "stackchan/localization.hpp"
#include "../../sdk/include/stackchan/localization_abi.h"
#include "../../sdk/include/stackchan/mod_abi.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>

namespace stackchan::expression {
namespace {
struct Entry { std::string_view key; const char* text[3]; };
constexpr Entry catalog[]{
#include "host_messages.inc"
};
bool letter(char c) { return (c>='A' && c<='Z') || (c>='a' && c<='z'); }
bool digit(char c) { return c>='0' && c<='9'; }
struct Argument { std::string_view name, text; double number; bool numeric; };
struct Reader {
    const char* data;
    size_t remaining;
    bool consume(size_t n,std::string_view& out) {
        if (n>remaining) return false;
        out={data,n}; data+=n; remaining-=n; return true;
    }
    template<class T> bool read(T& out) {
        std::string_view bytes;
        if (!consume(sizeof(out),bytes)) return false;
        std::memcpy(&out,bytes.data(),bytes.size()); return true;
    }
};
std::string_view numericText(double n,char (&buf)[40]) {
    if (!std::isfinite(n)) return std::isnan(n) ? "NaN" : (n<0 ? "-Infinity" : "Infinity");
    if (!n) return "0";
    char scientific[32];
    const auto end=std::to_chars(scientific,scientific+sizeof(scientific),std::abs(n),std::chars_format::scientific).ptr;
    auto exponent=std::find(scientific,end,'e');
    int power=0;
    for (auto p=exponent+2;p<end;++p) power=power*10+(*p-'0');
    if (exponent[1]=='-') power=-power;
    char* dst=buf;
    if (n<0) *dst++='-';
    if (power>=21 || power<-6) {
        dst=std::copy(scientific,exponent+2,dst);
        auto p=exponent+2;
        while (p+1<end && *p=='0') ++p;
        dst=std::copy(p,end,dst);
    } else {
        char digits[20];
        auto last=std::remove_copy(scientific,exponent,digits,'.');
        int count=last-digits;
        if (power<0) {
            *dst++='0'; *dst++='.';
            dst=std::fill_n(dst,-power-1,'0');
            dst=std::copy(digits,last,dst);
        } else {
            int whole=std::min(power+1,count);
            dst=std::copy_n(digits,whole,dst);
            dst=std::fill_n(dst,power+1-whole,'0');
            if (whole<count) { *dst++='.'; dst=std::copy(digits+whole,last,dst); }
        }
    }
    return {buf,static_cast<size_t>(dst-buf)};
}
}
Locale normalizeLocale(std::string_view s) {
    constexpr std::string_view space=" \t\r\n\v\f";
    const auto start=s.find_first_not_of(space);
    if (start==s.npos) return Locale::ja;
    s=s.substr(start,s.find_last_not_of(space)-start+1);
    s=s.substr(0,s.find_first_of("-_"));
    if (s.size()==2) {
        char a=s[0]|32,b=s[1]|32;
        if (a=='e' && b=='n') return Locale::en;
        if (a=='z' && b=='h') return Locale::zhCN;
    }
    return Locale::ja;
}
std::string_view hostMessage(Locale locale,std::string_view key) {
    auto end=std::end(catalog);
    auto it=std::lower_bound(std::begin(catalog),end,key,[](auto& entry,auto k){return entry.key<k;});
    return it!=end && it->key==key ? std::string_view(it->text[unsigned(locale)]) : key;
}
int localizedMessage(void* data,size_t capacity) {
    if (!data || capacity>1024) return SC_INVALID;
    Reader r{static_cast<const char*>(data),capacity};
    sc_message h{};
    std::string_view key,primary;
    std::array<Argument,8> values{};
    if (!r.read(h) || h.locale>SC_ZH_CN || h.has_override>1 || h.count>values.size() ||
        !r.consume(h.key_size,key) || !r.consume(h.override_size,primary)) return SC_INVALID;
    for (unsigned i=0;i<h.count;++i) {
        auto& a=values[i];
        sc_message_arg arg{};
        if (!r.read(arg) || !arg.name_size || arg.number>1 || !r.consume(arg.name_size,a.name)) return SC_INVALID;
        if ((a.numeric=arg.number)) {
            if (arg.value_size!=sizeof(double) || !r.read(a.number)) return SC_INVALID;
        } else if (!r.consume(arg.value_size,a.text)) return SC_INVALID;
    }
    auto text=h.has_override ? primary : hostMessage(Locale(h.locale),key);
    char out[1024];
    size_t count=0;
    auto append=[&](std::string_view value) {
        if (value.size()>capacity-sizeof(uint32_t)-1-count) return false;
        if (value.size()) std::memcpy(out+count,value.data(),value.size());
        count+=value.size(); return true;
    };
    for (size_t i=0;i<text.size();) {
        if (text[i]=='{' && i+1<text.size() && letter(text[i+1])) {
            size_t j=i+2;
            while (j<text.size() && (letter(text[j]) || digit(text[j]) || text[j]=='_')) ++j;
            if (j<text.size() && text[j]=='}') {
                auto keyName=text.substr(i+1,j-i-1);
                auto match=std::find_if(values.begin(),values.begin()+h.count,[&](auto& a){return a.name==keyName;});
                if (match!=values.begin()+h.count) {
                    char buf[40];
                    if (!append(match->numeric ? numericText(match->number,buf) : match->text)) return SC_LIMIT;
                    i=j+1; continue;
                }
            }
        }
        if (!append(text.substr(i++,1))) return SC_LIMIT;
    }
    uint32_t bytes=count;
    std::memcpy(data,&bytes,sizeof(bytes));
    out[count]=0;
    std::memcpy(static_cast<char*>(data)+sizeof(bytes),out,count+1);
    return SC_OK;
}
}
