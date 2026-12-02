#pragma once
#include <cstdint>
namespace stackchan::expression {
class DrawerModel;
}
namespace stackchan::thumbnail {
int32_t call(uint32_t, uint8_t*, uint32_t, expression::DrawerModel*);
void close();
} // namespace stackchan::thumbnail
