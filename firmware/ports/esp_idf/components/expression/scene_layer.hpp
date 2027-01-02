#pragma once
#include <chrono>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <stackchan/scene3d_v2_abi.h>
#include <stackchan/mod_abi.h>
namespace stackchan::expression::layers {
using namespace shapoco::gfx3d;
struct Mask {
    uint16_t top[480]{}, bottom[480]{};
    void clear() {
        std::fill_n(top, 480, 480);
        std::fill_n(bottom, 480, 0);
    }
    bool covers(int x, int y) const { return top[x] <= y && y <= bottom[x]; }
};
using V = shapoco::gfx3d::vec3f;
constexpr float pi = 3.14159265f;

// Oblique orthographic camera. Depth recedes up the screen.
struct Point {
    float x, y;
};
inline Point project(V p) {
    return {p.x, p.y - .58f * p.z};
}
inline uint16_t color(unsigned c) {
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31);
}
struct Brush {
    uint16_t* pixels;
    Mask* mask = nullptr;
    int extent = 480, stride = 480;
    int height;
    void poly(const V* vertex, int count, unsigned c) {
        Point q[32];
        float low = 480, high = 0;
        for (int i = 0; i < count; i++) {
            q[i] = project(vertex[i]);
            // Match the even sample centers of the original 480-unit rig.
            if (extent == 240) {
                q[i].x = q[i].x * .5f + .25f;
                q[i].y = q[i].y * .5f + .25f;
            }
            low = std::min(low, q[i].y);
            high = std::max(high, q[i].y);
        }
        for (int y = std::max(0, int(ceilf(low - .5f))); y < height && y + .5f < high; y++) {
            float a = 480, b = 0;
            for (int i = 0, j = count - 1; i < count; j = i++) {
                auto p = q[i], r = q[j];
                if ((p.y > y + .5f) == (r.y > y + .5f))
                    continue;
                float x = p.x + (r.x - p.x) * (y + .5f - p.y) / (r.y - p.y);
                a = std::min(a, x);
                b = std::max(b, x);
            }
            int x = std::max(0, int(ceilf(a - .5f))), end = std::min(extent, int(ceilf(b - .5f)));
            if (mask)
                for (int u = x; u < end; u++) {
                    mask->top[u] = std::min(mask->top[u], uint16_t(y));
                    mask->bottom[u] = std::max(mask->bottom[u], uint16_t(y));
                }
            if (x < end) {
                std::fill(pixels + stride * y + x, pixels + stride * y + end, color(c));

            }
        }
    }
    void quad(V a, V b, V c, V d, unsigned ink) {
        V v[] = {a, b, c, d};
        poly(v, 4, ink);
    }
    void block(float x, float y, float w, float h, float depth, unsigned top, unsigned front) {
        V a{x, y, 0}, b{x + w, y, 0}, up{0, h, 0}, back{0, 0, depth};
        quad(a, b, b + back, a + back, top);
        quad(a, b, b + up, a + up, front);
    }
    void disc(V center, float r, unsigned ink, bool flat, float aspect) {
        V v[32];
        for (int i = 0; i < 32; i++) {
            float t = i * pi / 16;
            float s = r * sinf(t);
            v[i] = center + V{r * cosf(t), flat ? 0.f : s*aspect, flat ? s : 0.f};
        }
        poly(v, 32, ink);
    }
    void rod(V a, V b, float width, unsigned ink) {
        auto p = project(a), q = project(b);
        float x = q.x - p.x, y = q.y - p.y;
        V d = V{-y, x, 0} * (width * .5f / std::max(1.f, sqrtf(x * x + y * y)));
        quad(a + d, b + d, b - d, a - d, ink);
    }
};


struct Tile {
    static constexpr int size=68, step=2;
    static uint16_t color565(unsigned c) { return layers::color(c); }
    uint16_t color[size * size];
    uint8_t depth[size * size];
    uint16_t palette[256];

    void init() {
        for (int i = 0; i < 256; i++)
            palette[i] =
                color565(((117 + 138 * i / 255) << 16) | ((137 + 118 * i / 255) << 8) | (184 + 71 * i / 255));
    }
    void put(int i, float z, V n) {
        int d = int(128 + z * step * 1.8f);
        if (d <= depth[i])
            return;
        depth[i] = uint8_t(std::min(d,255));
        float shade = .64f - .15f * n.x - .24f * n.y + .34f * n.z;
        color[i] = palette[std::clamp(int(shade * 255), 0, 255)];
    }

    // Orthographic front intersection with a finite cylinder and its round caps.
    void capsule(V a, V b, float r) {
        V axis = b - a;
        float len = length(axis);
        axis = axis * (1 / len);
        float along = sqrtf(axis.x * axis.x + axis.y * axis.y);
        float inv = 1 / std::max(.0001f, along);
        float u = axis.x * inv, v = axis.y * inv;
        int x0 = std::max(0, int(std::min(a.x, b.x) - r)),
            x1 = std::min(size, int(std::max(a.x, b.x) + r) + 1);
        int y0 = std::max(0, int(std::min(a.y, b.y) - r)),
            y1 = std::min(size, int(std::max(a.y, b.y) + r) + 1);
        float ir = 1 / r;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                float dx = x - a.x, dy = y - a.y;
                float across = dy * u - dx * v;
                float q = r * r - across * across;
                if (q <= 0)
                    continue;
                float h = sqrtf(q);
                float t = along < .0001f ? (axis.z > 0 ? len : 0)
                                         : std::clamp((dx * u + dy * v + axis.z * h) * inv, 0.f, len);
                dx -= axis.x * t;
                dy -= axis.y * t;
                float nz = r * r - dx * dx - dy * dy;
                if (nz <= 0)
                    continue;
                float dz = sqrtf(nz);
                put(y * size + x, a.z + t * axis.z + dz, {dx * ir, dy * ir, dz * ir});
            }
    }

    void ellipsoid(V center, V normal, float r, float ratio) {
        // Oblate ellipsoid: the thickness axis rotates with the palm.
        float k = ratio*ratio-1;
        float inv = 1 / (1 + k * normal.z * normal.z);
        int lo = std::max(0, int(center.x - r)), hi = std::min(size, int(center.x + r) + 1);
        for (int y = std::max(0, int(center.y - r)); y < std::min(size, int(center.y + r) + 1); y++)
            for (int x = lo; x < hi; x++) {
                float dx = x - center.x, dy = y - center.y;
                float p = dx * normal.x + dy * normal.y;
                float b = k * normal.z * p;
                float d = b * b * inv - (dx * dx + dy * dy + k * p * p - r * r);
                if (d <= 0)
                    continue;
                float z = sqrtf(d * inv) - b * inv;
                V n = V{dx, dy, z} + normal * (k * (p + normal.z * z));
                put(y * size + x, center.z + z, normalize(n));
            }
    }

    void finish() {
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                int i = y * size + x;
                if (!depth[i]) {
                    constexpr int radius = 4 / step, diagonal = 3 / step;
                    bool edge =
                        x >= radius && x < size - radius && y >= radius && y < size - radius &&
                        (depth[i - radius] || depth[i + radius] || depth[i - radius * size] ||
                         depth[i + radius * size] || depth[i - diagonal * size - diagonal] ||
                         depth[i - diagonal * size + diagonal] || depth[i + diagonal * size - diagonal] ||
                         depth[i + diagonal * size + diagonal]);
                    color[i] = edge ? color565(0x171d37) : 0;
                } else {
                    if (x > 0 && y > 0 && (depth[i - 1] > depth[i] + 15 || depth[i - size] > depth[i] + 15))
                        color[i] = color565(0x62769d);
                }
            }
        }
    }
};

struct Scratch {
    Tile tile;
    Mask mask;
};
inline int32_t render(Scratch& scratch, uint16_t* pixels,int height,const uint8_t* bytes,unsigned count,
                   std::chrono::steady_clock::time_point deadline) {
    if(!bytes || count>SC_LAYER_MAX || height>240) return SC_LIMIT;
    auto& tile=scratch.tile;
    auto& mask=scratch.mask;
    mask.clear();
    Brush b{pixels+40,nullptr,240,320,height};
    bool active=false, behind=false;
    int left=0,top=0;
    unsigned groups=0, solids=0, lenses=0, work=0;
    for(unsigned i=0;i<count;++i) {
        if(std::chrono::steady_clock::now()>=deadline) return SC_BUSY;
        sc_layer_command cmd;
        std::memcpy(&cmd,bytes+i*sizeof(cmd),sizeof(cmd));
        auto* v=cmd.v;
        for(float x:cmd.v) if(!(x>=-2048 && x<=2048)) return SC_LIMIT;
        V a{v[0],v[1],v[2]}, d{v[3],v[4],v[5]};
        if(active!=(cmd.kind>=SC_LAYER_ELLIPSOID)) return SC_LIMIT;
        switch(cmd.kind) {
        case SC_LAYER_QUAD:
            b.quad(a,d,{v[6],v[7],v[8]},{v[9],v[10],v[11]},cmd.rgb);
            work+=4;
            break;
        case SC_LAYER_FLAT_DISC:
        case SC_LAYER_DISC:
            if(v[4]<0 || v[4]>1.001f) return SC_LIMIT;
            b.disc(a,v[3],cmd.rgb,cmd.kind==SC_LAYER_FLAT_DISC,v[4]);
            work+=32;
            break;
        case SC_LAYER_ROD:
            b.rod(a,d,v[6],cmd.rgb);
            work+=4;
            break;
        case SC_LAYER_MASK_BEGIN:
            if(b.mask) return SC_LIMIT;
            b.mask=&mask;
            break;
        case SC_LAYER_MASK_END:
            if(!b.mask) return SC_LIMIT;
            b.mask=nullptr;
            break;
        case SC_LAYER_LENS: {
            if(++lenses>2 || v[4]<0 || v[4]>255 || v[5]<0 || v[5]>255) return SC_LIMIT;
            int cx=int(a.x),cy=int(a.y),r=int(v[3]);
            if(r<1 || r>100 || cx<r || cx+r>=480 || cy<r || cy+r>=height*2) return SC_LIMIT;
            uint16_t row[101];
            for(int sign:{-1,1}) for(int dy=r;dy>=(sign<0?1:0);--dy) {
                if((cy+sign*dy)%2) continue;
                int span=int(sqrtf(r*r-dy*dy)), first=-span+(cx-span)%2, n=0;
                for(int x=first;x<=span;x+=2) {
                    auto pixel=b.pixels[((cy+sign*dy*2/3)/2)*320+(cx+x*2/3)/2];
                    row[n++]=pixel==uint16_t(v[4]*256+v[5]) ? color(cmd.rgb) : pixel;
                }
                std::copy_n(row,n,b.pixels+(cy+sign*dy)/2*320+(cx+first)/2);
            }
            break;
        }
        case SC_LAYER_TILE:
            if(++groups>4 || b.mask) return SC_LIMIT;
            active=true;
            left=int(v[0]); top=int(v[1]); behind=cmd.rgb!=0;
            tile.init();
            std::fill_n(tile.depth,Tile::size*Tile::size,0);
            break;
        case SC_LAYER_ELLIPSOID:
            if(++solids>40 || v[6]<.01f || v[7]<1 || v[7]>4 || fabsf(length(d)-1)>.001f) return SC_LIMIT;
            tile.ellipsoid(a,d,v[6],v[7]);
            break;
        case SC_LAYER_CAPSULE:
            if(++solids>40 || v[6]<.01f || length(d-a)<.001f) return SC_LIMIT;
            tile.capsule(a,d,v[6]);
            break;
        case SC_LAYER_END:
            tile.finish();
            for(int y=0;y<Tile::size;++y) for(int x=0;x<Tile::size;++x) {
                int u=left+x,w=top+y;
                auto pixel=tile.color[y*Tile::size+x];
                if(pixel && unsigned(u)<320 && w>=0 && w<height &&
                   !(behind && unsigned(u-40)<240 && mask.covers(u-40,w)))
                    pixels[w*320+u]=pixel;
            }
            active=false;
            break;
        default: return SC_LIMIT;
        }
        if(work>6400) return SC_LIMIT;
    }
    if(active || b.mask) return SC_LIMIT;
    return std::chrono::steady_clock::now()<deadline ? SC_OK : SC_BUSY;
}
}
