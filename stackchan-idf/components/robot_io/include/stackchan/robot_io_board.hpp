#pragma once

#include "stackchan/robot_io.hpp"

namespace stackchan::board {
class Board;
}
namespace stackchan::robot_io {
Capabilities open(board::Board& board);
} // namespace stackchan::robot_io
