#pragma once

#include "stackchan/expression.hpp"
#include <mutex>

namespace stackchan::lcd {
void begin();

class Frame {
  public:
    Frame();
    ~Frame();
    void write(expression::Surface band);
    void finish();

  private:
    std::unique_lock<std::mutex> bus_;
};
} // namespace stackchan::lcd
