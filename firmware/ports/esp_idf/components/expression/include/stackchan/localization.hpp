#pragma once
#include <cstdint>
#include <string_view>
namespace stackchan::expression {
enum class Locale : uint8_t { ja, en, zhCN };
Locale normalizeLocale(std::string_view code);
std::string_view hostMessage(Locale locale,std::string_view key);
int localizedMessage(void* data,size_t capacity);
}
