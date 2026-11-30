#include "stackchan/mod.hpp"
#include "stackchan/localization.hpp"
#include <cassert>
#include <cstring>
using namespace stackchan;
expression::Locale current{};
extern "C" int32_t stackchan_call(uint32_t op,void* data,uint32_t size) {
    if (op==SC_LOCALE_GET) {
        uint32_t result=unsigned(current);
        std::memcpy(data,&result,4);
    } else if (op==SC_LOCALE_SET) current=expression::normalizeLocale({static_cast<char*>(data),size});
    else if (op==SC_LOCALIZE) return expression::localizedMessage(data,size);
    else return SC_INVALID;
    return SC_OK;
}
int main() {
    I18n i18n{};
    const Translation tr[]{{"status.ready",{"MOD ja",nullptr,"MOD 中文"}},
         {"repeat",{"{who} {value} {who} {missing} {1x}",nullptr,nullptr}}};
    i18n.useCatalog(tr);
    MessageBuffer<256> buf;
    auto run=[&](Text key,const char* expected,const LocalizationValue* args=nullptr,unsigned count=0) {
        auto t=i18n.localize(key,buf,args,count);
        assert(t.isOk() && std::string_view(t.value().data,t.value().size)==expected);
    };
    run("status.ready","MOD ja");
    const LocalizationValue values[]{{"who","a{b}"},{"value",.25}};
    run("repeat","a{b} 0.25 a{b} {missing} {1x}",values,2);
    run("unknown.{who}","unknown.a{b}",values,2);
    const LocalizationValue big[]{{"n",1000000000000000128.0}};
    run("{n}","1000000000000000100",big,1);
    const LocalizationValue tiny[]{{"n",.0000001}};
    run("{n}","1e-7",tiny,1);
    i18n.setLocalizationLanguage(" EN_us  ");
    run("status.ready","Ready");
    i18n.setLocalizationLanguage(" zh-Hant ");
    run("status.ready","MOD 中文");
    i18n.setLocalizationLanguage("fr");
    run("status.ready","MOD ja");
    MessageBuffer<16> shortBuffer{};
    assert(i18n.localize("mods.confirm",shortBuffer).isErr());
}
