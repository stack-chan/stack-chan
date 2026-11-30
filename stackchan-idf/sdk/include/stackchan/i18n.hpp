#pragma once
#include "localization_abi.h"

namespace stackchan {
enum class Locale : uint8_t { ja, en, zhCN };
struct Translation { Text key; const char* text[3]; };
struct LocalizationValue {
    Text name, text;
    double number{};
    bool numeric{};
    constexpr LocalizationValue(Text key,Text value):name(key),text(value) {}
    constexpr LocalizationValue(Text key,double value):name(key),number(value),numeric(true) {}
};
template<size_t N> struct MessageBuffer {
    static_assert(N>=16 && N<=1024);
    uint8_t data[N]{};
};
struct I18n {
    const Translation* catalog{};
    size_t count{};
    template<size_t N> void useCatalog(const Translation (&entries)[N]) { catalog=entries; count=N; }
    Result<Locale> locale() const {
        return detail::read<uint32_t>(static_cast<sc_operation>(SC_LOCALE_GET)).map([](uint32_t n){return Locale(n);});
    }
    Status setLocalizationLanguage(Text code) const { return detail::text(static_cast<sc_operation>(SC_LOCALE_SET),code); }

    template<size_t N> Result<Text> localize(Text key, MessageBuffer<N>& buffer,
                                           const LocalizationValue* values=nullptr,size_t valueCount=0) const {
        if ((key.size && !key.data) || key.size>65535 || valueCount>8 || (valueCount && !values))
            return Result<Text>::err(SC_INVALID);
        auto current=locale();
        if (current.isErr()) return Result<Text>::err(current.error());
        auto language=static_cast<uint8_t>(current.value());
        if (language>SC_ZH_CN) return Result<Text>::err(SC_INVALID);
        const char* primary=nullptr;
        for (size_t i=0;i<count;++i) {
            const auto k=catalog[i].key;
            if (k.size!=key.size) continue;
            size_t j=0; while(j<k.size && k.data[j]==key.data[j]) ++j;
            if (j==k.size) { primary=catalog[i].text[language]; break; }
        }
        size_t length=0;
        if (primary) while(primary[length]) ++length;
        if (length>65535) return Result<Text>::err(SC_LIMIT);
        size_t pos=0;
        auto append=[&](const void* p,size_t n) {
            if (n>N-pos || (!p && n)) return false;
            detail::copy(buffer.data+pos,p,n); pos+=n; return true;
        };
        sc_message h{uint16_t(key.size),uint16_t(length),uint16_t(valueCount),language,uint8_t(primary!=nullptr)};
        if (!append(&h,sizeof(h)) || !append(key.data,key.size) || !append(primary,length))
            return Result<Text>::err(SC_LIMIT);
        for (size_t i=0;i<valueCount;++i) {
            const auto& a=values[i];
            if (!a.name.size || a.name.size>255 || a.text.size>65535) return Result<Text>::err(SC_INVALID);
            sc_message_arg arg{uint8_t(a.name.size),uint8_t(a.numeric),uint16_t(a.numeric ? sizeof(double):a.text.size)};
            if (!append(&arg,sizeof(arg)) || !append(a.name.data,a.name.size) ||
                !append(a.numeric ? static_cast<const void*>(&a.number):a.text.data,arg.value_size))
                return Result<Text>::err(SC_LIMIT);
        }
        auto s=detail::call(static_cast<sc_operation>(SC_LOCALIZE),buffer.data,N);
        if (s.isErr()) return Result<Text>::err(s.error());
        uint32_t bytes{};
        detail::copy(&bytes,buffer.data,sizeof(bytes));
        if (bytes>=N-sizeof(bytes)) return Result<Text>::err(SC_INVALID);
        return Result<Text>::ok({reinterpret_cast<const char*>(buffer.data+sizeof(bytes)),bytes});
    }
};
}
