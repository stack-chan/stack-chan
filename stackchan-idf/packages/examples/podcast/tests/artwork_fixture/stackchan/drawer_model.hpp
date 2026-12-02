#pragma once
#include "stackchan/mod_abi.h"
#include "stackchan/thumbnail_image.hpp"
namespace stackchan::expression {
struct DrawerModel {
    uint32_t session{27};
    uint16_t id{3};
    thumbnail::Image image;
    bool setThumbnail(uint32_t owner, uint16_t node, const thumbnail::Image& frame) {
        if (owner != session || node != id)
            return false;
        image = frame;
        return true;
    }
};
} // namespace stackchan::expression
