// Graphics3D: a frame streamed through a StripQueue (beginStream()).
//
// In a file of its own, out of gfx3d.cpp: a call per strip, not per span, so
// it stays out of the RAM of a build that places the rasterization side
// there by object file.

#include <algorithm>

#include "shapoco/gfx3d/gfx3d.hpp"

namespace shapoco::gfx3d {

namespace {

// The formats render() draws into (rasterTable() of gfx3d.cpp)
bool renderable(gfx2d::PixelFormat f) {
  switch (f) {
#if SHAPOGFX_FORMAT_RGB565_SWAPPED
    case gfx2d::PixelFormat::RGB565_SWAPPED: return true;
#endif
#if SHAPOGFX_FORMAT_RGB565
    case gfx2d::PixelFormat::RGB565: return true;
#endif
#if SHAPOGFX_FORMAT_RGB444
    case gfx2d::PixelFormat::RGB444: return true;
#endif
    default: return false;
  }
}

}  // namespace

bool Graphics3D::beginStream(const StreamConfig &cfg) {
  stream_ = {};
  if (!recBase_ || !cfg.queue || !renderable(cfg.queue->format())) return false;
  const int x = std::max((int)cfg.x, 0), y = std::max((int)cfg.y, 0);
  const int w = std::min(cfg.w > 0 ? cfg.x + cfg.w : (int)screenW_, (int)screenW_) - x;
  const int h = std::min(cfg.h > 0 ? cfg.y + cfg.h : (int)screenH_, (int)screenH_) - y;
  if (w <= 0 || h <= 0) return false;
  if (!cfg.queue->beginFrame((int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h)) return false;
  stream_ = cfg;
  return true;
}

StreamStatus Graphics3D::stepStream(int ctx, void *user) {
  if (!stream_.queue) return StreamStatus::DONE;
  gfx2d::Strip strip;
  switch (stream_.queue->acquire(strip)) {
    case gfx2d::StripStatus::DONE: return StreamStatus::DONE;
    case gfx2d::StripStatus::BUSY: return StreamStatus::BUSY;
    default: break;
  }
  if (stream_.underlay) stream_.underlay(user, strip);
  DepthOutput depth;
  const DepthOutput *dp = nullptr;
  if (ctx >= 0 && ctx < 4 && stream_.depth[ctx]) {
    const int m = std::max((int)stream_.depthMargin, 0);
    depth.pixels = stream_.depth[ctx];
    depth.stride = strip.target.width;
    depth.x = strip.x;
    depth.y = (int16_t)(strip.y - m);
    depth.rows = (int16_t)(strip.target.height + 2 * m);
    depth.scale = stream_.depthScale;
    dp = &depth;
    // Margin rows beyond the screen hold nothing
    for (int r = 0; r < depth.rows; r++) {
      const int sy = depth.y + r;
      if (sy >= 0 && sy < screenH_) continue;
      std::fill(depth.pixels + (size_t)r * depth.stride,
                depth.pixels + (size_t)(r + 1) * depth.stride, (uint16_t)0xFFFF);
    }
  }
  render(ctx, strip.x, strip.y, strip.target.width, strip.target.height,
         strip.target, 0, 0, dp);
  if (stream_.overlay) stream_.overlay(user, strip);
  stream_.queue->commit(strip);
  return StreamStatus::DREW;
}

void Graphics3D::finishStream(int ctx, void *user) {
  for (;;) {
    const StreamStatus st = stepStream(ctx, user);
    if (st == StreamStatus::DONE) return;
    if (st == StreamStatus::BUSY) stream_.queue->waitFree();
  }
}

}  // namespace shapoco::gfx3d
