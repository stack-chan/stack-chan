#pragma once
#include "acting.hpp"
#include <stackchan/scene3d_v2_abi.h>
namespace acting {
inline float roundf(float x){return float(int(x+(x<0?-.5f:.5f)));}
inline float floorf(float x){return __builtin_floorf(x);}
inline float fmodf(float x,float y){return x-int(x/y)*y;}
inline float atan2f(float y,float x) {
    // Lever shaft always has positive vertical displacement.
    float a=y/x, t=a*a;
    return a*(.99997726f+t*(-.33262347f+t*(.19354346f+t*(-.11643287f+t*(.05265332f-.0117212f*t)))));
}
namespace scene {
using namespace ui;
constexpr float pi=3.14159265f;
struct V {
    float x,y,z;
    V operator+(V p) const{return {x+p.x,y+p.y,z+p.z};}
    V operator-(V p) const{return {x-p.x,y-p.y,z-p.z};}
    V operator*(float k) const{return {x*k,y*k,z*k};}
};
struct Point {float x,y;};
inline Point project(V p){return {p.x,p.y-.58f*p.z};}
inline sc_scene3d_composition frame;
inline unsigned used;
struct Values { float v[12]; };
__attribute__((always_inline)) inline void emit(unsigned kind,unsigned rgb=0,Values values={}) {
    if(used<SC_LAYER_MAX) {
        auto& cmd=frame.commands[used];
        cmd.kind=kind;
        cmd.rgb=rgb;
        cmd.v[0]=values.v[0];
        cmd.v[1]=values.v[1];
        cmd.v[2]=values.v[2];
        cmd.v[3]=values.v[3];
        cmd.v[4]=values.v[4];
        cmd.v[5]=values.v[5];
        cmd.v[6]=values.v[6];
        cmd.v[7]=values.v[7];
        cmd.v[8]=values.v[8];
        cmd.v[9]=values.v[9];
        cmd.v[10]=values.v[10];
        cmd.v[11]=values.v[11];
    }
    ++used;
}
struct Brush {
    void quad(V a,V b,V c,V d,unsigned rgb) {
        emit(SC_LAYER_QUAD,rgb,{a.x,a.y,a.z,b.x,b.y,b.z,c.x,c.y,c.z,d.x,d.y,d.z});
    }
    void disc(V a,float r,unsigned rgb,bool flat=false) {
        emit(flat?SC_LAYER_FLAT_DISC:SC_LAYER_DISC,rgb,{a.x,a.y,a.z,r,1});
    }
    void rod(V a,V b,float r,unsigned rgb) {
        emit(SC_LAYER_ROD,rgb,{a.x,a.y,a.z,b.x,b.y,b.z,r});
    }
    void block(float x, float y, float w, float h, float depth, unsigned top, unsigned front) {
        V a{x, y, 0}, b{x + w, y, 0}, up{0, h, 0}, back{0, 0, depth};
        if(depth) quad(a, b, b + back, a + back, top);
        quad(a, b, b + up, a + up, front);
    }
};
// The same contact coordinates drive the object surfaces and the wrists.
struct Rig {
    float phase, turn, scratch;
    bool wideFace;
    static float smooth(float v) {
        v = clamp(v, 0.f, 1.f);
        return v * v * (3 - 2 * v);
    }
    explicit Rig(uint32_t ms, bool wide = false)
        : phase((ms % 2400) * (2 * pi / 2400)), turn(pi * smooth((phase - .45f) * (1.f/3.65f))),
          scratch(1.05f * sinf(phase * 3)), wideFace(wide) {}
    V page(float t) const { return {240 - 127 * cosf(turn), 338 + 119 * t, 43 + 48 * sinf(turn)}; }
    float arm(int side) const { return .66f * sinf(phase + side * pi * .65f); }
    V knob(int side) const {
        float a = arm(side);
        return {139.f + 202 * side + 81 * sinf(a), 433 - 98 * cosf(a), 0};
    }
    V needle() const { return {126 + 41 * sinf(scratch), 449, 71 + 41 * cosf(scratch)}; }
    float fader() const { return 244 + 32 * sinf(2 * phase); }
    int key(int side, int next = 0) const {
        int beat = int(phase * (8 / (2 * pi))) % 8;
        constexpr int tune[] = {0, 2, 4, 3, 5, 4, 2, 1};
        return 2 + 6 * side + tune[(beat + next + side * 3) % 8];
    }
    float beatTime() const {
        float beat = phase * (8 / (2 * pi));
        return beat - floorf(beat);
    }
    float press(int side) const { return sinf(pi * min(1.f, beatTime() * (side ? 1/.60f : 1/.67f))); }
    float finger(int side) const {
        return key(side) + (key(side, 1) - key(side)) * smooth((beatTime() - .67f) * (1.f/.33f));
    }
    float release() const { return smooth((phase - 4.1f) * (1/(2 * pi - 4.1f))); }
    float pageRoll() const { return .28f - .45f * sinf(turn) - .37f * sinf(pi * release()); }
    static constexpr float pageYaw = .36f;
    // Place the straight index fingertip at the moving corner. On release
    // the wrist travels back below the visible top of the book.
    Point pageContact() const {
        auto p = project(page(0));
        float back = release();
        return {p.x - 254 * back, p.y - 2 + 55 * sinf(pi * back)};
    }
    float lift() const { return .5f - .5f * cosf(phase); }
    float beat(int side) const { return .5f + .5f * cosf(4 * phase + side * pi); }
    float steer() const { return .61f * sinf(phase); }
    V wheel(float a) const {
        a += steer();
        return {240 + 95 * cosf(a), 359 + 79 * sinf(a), -16 * sinf(a)};
    }
    // The original seven holds total 2320 ms. Keep their relative timing
    // inside one 2400 ms scene. The rim stays on the lip while the base rises.
    float sip() const {
        float t = phase * (2320 / (2 * pi));
        return smooth((t - 870) * (1.f/410)) * smooth((2320 - t) * (1.f/320));
    }
    float cupAngle() const { return (-20 + 75 * sip()) * (pi / 180); }
    V rim() const { return {251 - 11 * sip(), 359 - 49 * sip(), 0}; }
    V cup(float x, float down, float depth = 0) const {
        float a = cupAngle();
        return rim() + V{x, down * cosf(a) - depth * sinf(a), 0};
    }
    float shutter() const { return smooth((.48f - fabsf(phase - pi)) * (1.f/.23f)); }
    float micTilt() const { return .67f + .13f * sinf(phase); }
    V micAxis() const { return {sinf(micTilt()), cosf(micTilt()), 0}; }
    static constexpr float keyRoll = pi - .18f;
    // Inverse of the extended index rig, yaw = pi, total length = 25.
    Point pointAt(V tip, int side, float roll) const {
        float u = 13 * cosf(roll) - 28 * sinf(roll);
        float v = 13 * sinf(roll) + 28 * cosf(roll);
        return {tip.x - (side ? 1 : -1) * 1.31f * u, tip.y + 1.31f * v};
    }
    V camera() const { return {240, 389 - 65 * smooth(lift() * 1.8f), 0}; }
    V mic() const { return {302 + 23 * cosf(phase), 326 + 11 * sinf(phase * 2), 0}; }
    V whisk() const { return {240 + 42 * cosf(phase * 3), 392, 28 * sinf(phase * 3)}; }
    V tip(float t) const { return {125 + 170 * t, 370 + 19 * sinf(2 * pi * t), 0}; }
    V lens() const {
        if (wideFace)
            return {363 + 7 * cosf(phase), 192 + 5 * sinf(phase), 0};
        return {340 + 14 * cosf(phase), 205 + 10 * sinf(phase), 0};
    }
    V can(float x, float y) const {
        float a = -.4f * lift();
        return {86 - (x - 78) * cosf(a) + y * sinf(a), 346 - 45 * lift() + (x - 78) * sinf(a) + y * cosf(a),
                0};
    }
    // A drop keeps its launch position as the can moves away.
    static V drop(V source, float t) {
        return {source.x + (360 - source.x) * t, source.y + (402 - source.y) * t * t, 0};
    }
    float shaftTilt(int side) const {
        auto k = knob(side);
        return atan2f(139 + 202 * side - k.x, 433 - k.y);
    }
    Point wrist(Gesture g, int side) const {
        switch (g) {
        case Mic:
            return project(mic() + micAxis() * 88);
        case Guitar:
            return side ? Point{333 + 28 * sinf(phase * 2), 347 - 9 * sinf(phase * 2)}
                        : Point{130, 383 + 22 * sinf(phase * 4)};
        case Mug:
            return project(cup(100, 45));
        case Bongo:
            return {side ? 336.f : 144.f, 286 + 51 * beat(side)};
        case Wheel:
            return project(wheel(side ? 0 : pi));
        case Camera:
            return side ? project(camera() + V{110, 6, 0})
                        : pointAt(camera() + V{-68, -81 + 16 * shutter(), 0}, 0, 1.24f);
        case Whisk:
            return side ? project(whisk() + V{69, -84, 0}) : Point{113, 407};
        case Paint:
            return side ? project(tip(lift()) + V{49, -70, 0}) : Point{79, 406};
        case Water:
            return project(can(78, 0));
        case Loupe:
            return project(lens() + (wideFace ? V{42, 62, 0} : V{56, 82, 0}));
        default:
            break;
        }
        if (g == Book) {
            if (side)
                return {387, 394};
            auto p = pageContact();
            float angle = pageRoll();
            float x = -13 * cosf(pageYaw) - 2 * sinf(pageYaw);
            return {p.x + 1.31f * (x * cosf(angle) - 28 * sinf(angle)),
                    p.y + 1.31f * (x * sinf(angle) + 28 * cosf(angle))};
        }
        if (g == DJ) {
            if (side)
                return pointAt({fader(), 429, 0}, 1, 2.82f);
            auto p = project(needle());
            return {p.x - 8, p.y - 27};
        }
        if (g == Keys)
            return pointAt({45.f + 26 * finger(side), 345 + 28 * press(side), 0}, side, keyRoll);
        auto p = project(knob(side));
        float a = shaftTilt(side);
        return {p.x + 26 * sinf(a), p.y + 26 * cosf(a)};
    }
};

inline void book(Brush b, const Rig& r) {
    // The reader is behind the book. Only the turning leaf and page
    // edges rise above the covers; the binding is closest to the camera.
    V hinge{240, 339, 0}, down{0, 123, 0};
    b.quad(hinge, r.page(0), r.page(1), hinge + down, 0xfff3d5);
    b.rod(hinge, r.page(0), 3, 0xe2b977);
    for (int side : (int[]){-1, 1}) {
        V inner{240.f + side * 10, 344, 0}, outer{240.f + side * 136, 344, 43};
        for (int j = 3; j > 0; j--) {
            V inset{-2.f * side * j, -3.f * j, 0};
            V a = inner + V{0, -3.f * j, 0}, d = outer + inset;
            b.quad(a, d, d + down, a + down, j == 2 ? 0xe2ba83 : 0xfff4d6);
        }
        b.quad(inner, outer, outer + down, inner + down, side < 0 ? 0x247e82 : 0x175866);
        V across = outer - inner;
        auto point = [&](float u, float v) { return inner + across * u + down * v; };
        for (float t : (float[]){.075f, .925f}) {
            b.rod(point(.07f, t), point(.93f, t), 2, 0xeabb73);
            b.rod(point(t, .07f), point(t, .93f), 2, 0xeabb73);
        }
        if (side < 0) {
            // Gold four-point star on the front cover.
            for (float s : (float[]){-1.f, 1.f})
                b.quad(point(.5f, .23f), point(.5f + s * .072f, .43f), point(.5f + s * .23f, .5f),
                       point(.5f, .5f), 0xffdf90);
            for (float s : (float[]){-1.f, 1.f})
                b.quad(point(.5f, .77f), point(.5f + s * .072f, .57f), point(.5f + s * .23f, .5f),
                       point(.5f, .5f), 0xffdf90);
            b.disc(point(.29f, .29f), 4, 0xffdf90);
            b.disc(point(.74f, .71f), 3, 0xffdf90);
        }
    }
    b.block(226, 343, 28, 125, 8, 0x34888b, 0x0b3647);
    b.block(230, 343, 5, 125, 0, 0, 0x296576);
    for (int y : (int[]){353, 360, 448, 455})
        b.block(226, y, 28, 3, 0, 0, 0xf5c577);
    b.disc({240, 405, 0}, 6, 0xf5c577);
}
inline void deck(Brush b, const Rig& r) {
    b.block(24, 454, 432, 21, 163, 0x374564, 0x18253e);
    b.block(33, 461, 414, 3, 0, 0, 0x6ce8df);
    for (int s : (int[]){0, 1}) {
        V c{s ? 358.f : 126.f, 449, 71};
        b.disc(c, 69, 0x91b3d8, true);
        for (int j = 0; j < 7; j++)
            b.disc(c, 65 - 6 * j, j % 2 ? 0x26314b : 0x121a2f, true);
        b.disc(c, 21, s ? 0xff6694 : 0x50e3c4, true);
        b.disc(c, 5, 0xfafafa, true);
        float a = s ? r.phase * 2 : r.scratch;
        V radial{sinf(a), 0, cosf(a)};
        b.rod(c + radial * 27, c + radial * 59, 5, 0xffffff);
        for (int j = 0; j < 4; j++)
            b.block(66 + 232 * s + 29 * j, 365, 21, 4, 13, 0xffbf58, 0xb6623f);
    }
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 10; j++)
            b.block(205 + i * 16, 404 - j * 4, 10, 2, 0, 0,
                    j < 5 + 4 * sinf(4 * r.phase + i) ? (j < 6 ? 0x65f4cb : 0xffad5e) : 0x172034);
    b.block(201, 433, 86, 4, 0, 0, 0x0c1523);
    b.block(r.fader() - 9, 436, 18, 7, 25, 0xf2efda, 0xaab3cb);
}
inline void keyboard(Brush b, const Rig& r) {
    b.block(23, 456, 434, 20, 188, 0xb53940, 0x712136);
    int keys[]={r.key(0),r.key(1)};
    for (int i = 0; i < 16; i++) {
        float press = 0;
        for (int s : (int[]){0, 1})
            if (i == keys[s])
                press = r.press(s);
        b.block(33 + i * 26, 429 + press * 7, 24, 5, 132, press > .6f ? 0xffcc76 : 0xfff8eb, 0xadb6c9);
    }
    // Black keys sit on the audience side, opposite the fingertips.
    for (int i = 0; i < 15; i++) {
        int k = i<1 ? 0 : i<8 ? 7-i : 14-i;
        if (k != 2 && k != 6)
            b.block(51 + i * 26, 423, 15, 8, 66, 0x364462, 0x14192c);
    }
    for (int i = 0; i < 9; i++)
        b.block(427 - i * 17, 450, 10, 3, 9, 0xffc875, 0x61223c);
    b.block(214, 450, 52, 3, 14, 0x70f3da, 0x183344);
}
inline void lever(Brush b, const Rig& r, int side) {
    float x = 139 + 202 * side;
    b.block(x - 93, 449, 186, 26, 53, 0x7996b7, 0x354865);
    for (int i = 0; i < 8; i++)
        b.block(x - 85 + 22 * i, 456, 16, 11, 0, 0, i < 4 + 4 * sinf(r.arm(side)) ? 0x67fadc : 0x172232);
    V base{x, 433, 0}, end = r.knob(side);
    b.disc(base, 31, 0x18243b, true);
    b.rod(base, end, 18, 0x697e9f);
    b.rod(base, end, 7, 0xd8e9ff);
    b.disc(end, 32, 0xa32a3e);
    b.disc(end + V{-3, -5, 0}, 27, 0xff6459);
    b.disc(end + V{-13, -15, 0}, 8, 0xffdcc1);
}

// Rotate extruded strokes about their vertical axis. Draw the rear cap first.
struct Symbol {
    Brush b;
    V origin;
    float angle, scale;
    unsigned ink, shade;
    float cosine=cosf(angle), sine=sinf(angle);
    V at(float x, float y, float z) const {
        return origin + V{x*cosine+z*sine,y,z*cosine-x*sine}*scale;
    }
    void stroke(float x, float y, float u, float v, float radius, float z, unsigned c) {
        V a = at(x, y, z), d = at(u, v, z);
        b.rod(a, d, 2 * radius * scale, c);
        b.disc(a, radius * scale, c);
        b.disc(d, radius * scale, c);
    }
    void draw(Gesture g) {
        for (int layer = 3; layer >= 0; --layer) {
            float z = layer * 3;
            auto c = layer ? shade : ink;
            if (g == Love) {
                stroke(-13, -9, 0, 9, 15, z, c);
                stroke(13, -9, 0, 9, 15, z, c);
                b.quad(at(-25, 0, z), at(0, -8, z), at(25, 0, z), at(0, 29, z), c);
            } else if (g == Angry) {
                for (int x : (int[]){-1, 1})
                    for (int y : (int[]){-1, 1}) {
                        stroke(x * 6, y * 24, x * 10, y * 10, 4, z, c);
                        stroke(x * 10, y * 10, x * 24, y * 6, 4, z, c);
                    }
            } else if (g == Sleep) {
                stroke(-15, -17, 15, -17, 4, z, c);
                stroke(15, -17, -15, 17, 4, z, c);
                stroke(-15, 17, 15, 17, 4, z, c);
            } else if (g == Cry || g == Worried) {
                b.quad(at(0, -28, z), at(14, 3, z), at(0, 19, z), at(-14, 3, z), c);
                b.disc(at(0, 7, z), 14 * scale, c);
                if (!layer)
                    b.disc(at(-5, 4, z), 4 * scale, 0xd2fbff);
            } else {
                stroke(6, 11, 6, -21, 3, z, c);
                stroke(6, -21, 19, -13, 4, z, c);
                b.disc(at(-2, 12, z), 10 * scale, c);
            }
        }
    }
};
// Included in namespace scene. Palettes follow hand_props at 7657000ec.
inline void drawProp(Brush b,const Rig& r,Gesture g,uint16_t background) {
    const float a=r.phase;
    auto line=[&](V p,V q,float width,unsigned color) {
        b.rod(p,q,width,color);
        b.disc(p,width*.5f,color);
        b.disc(q,width*.5f,color);
    };
    auto ring=[&](V c,float radius,float w,unsigned color) {
        constexpr float xStep=.9807852804f,yStep=.195090322f;
        float x=radius,y=0;
        for(int i=0;i<32;i++) {
            float next=x*xStep-y*yStep,h=x*yStep+y*xStep;
            b.rod(c+V{x,y,0},c+V{next*.99972243f-h*.02355976f,h*.99972243f+next*.02355976f,0},w,color);
            x=next;
            y=h;
        }
    };
    switch(g) {
    case Mic: {
        V c=r.mic(),end=c+r.micAxis()*134;
        line(c,end,35,0x313a59);
        b.rod(c+V{0,8,0},end+V{-5,0,0},7,0x6681a8);
        V tangent{r.micAxis().y,-r.micAxis().x,0};
        V band=c+r.micAxis()*53;
        b.rod(band-tangent*17,band+tangent*17,8,0xfc83bf);
        b.disc(c,42,0x313a59);
        b.disc(c+V{-3,-4,0},37,0x6681a8);
        for(int y=-30;y<=30;y+=9) for(int x=-30;x<=30;x+=9)
            if(x*x+y*y<1100) b.disc(c+V{float(x),float(y),0},2.6f,0x313a59);
        line(c-tangent*39,c+tangent*39,7,0xfc83bf);
        break;
    }
    case Guitar: {
        for(int i=1;i>=0;i--) {
            unsigned color=i?0x963e3d:0xf2a448;
            b.disc({111,402.f+9*i,0},65,color);
            b.disc({198,375.f+9*i,0},51,color);
        }
        V hole{169,384,0},neck{397,313,0};
        b.rod(hole,neck,39,0x963e3d);
        for(int i=0;i<10;i++) {
            V p=hole+(neck-hole)*(.28f+.069f*i);
            b.rod(p+V{-5,-17,0},p+V{5,17,0},3,0xeeb475);
        }
        line(neck,neck+V{41,-13,0},42,0xf2a448);
        for(int i=0;i<3;i++) for (int s : (int[]){-1,1})
            b.disc(neck+V{8.f+i*14+6*s,-3.f-4*i+23*s,0},5,0xffddb0);
        b.disc(hole,32,0xffddb0); b.disc(hole,27,0x4b2430);
        line({89,391,0},{99,426,0},11,0x632835);
        for(int j=-2;j<=2;j++) {
            V d{0,5.f*j,0};
            b.rod(V{94,408,0}+d,neck+d,2,0xffe6c4);
        }
        break;
    }
    case Mug: {
        // Pitch the tapered cup around its rim. Draw the farther cap first.
        float tilt=sinf(r.cupAngle());
        auto cap=[&](V center,float radius,unsigned ink) {
            emit(SC_LAYER_DISC,ink,{center.x,center.y,center.z,radius,fabsf(tilt)});
        };
        V rim=r.rim();
        float upright=cosf(r.cupAngle());
        auto cup=[&](float x,float y,float depth=0.f){return rim+V{x,y*upright-depth*tilt,0};};
        V base=cup(0,90);
        V prev=cup(48,15);
        for(int i=1;i<=16;i++) {
            float t=i*pi/16;
            V p=cup(48+53*sinf(t),45-30*cosf(t));
            line(prev,p,12,0x227f82);
            prev=p;
        }
        cap(base,52,0x227f82);
        cap(rim,60,0x53c6ae);
        b.quad(cup(-60,0),cup(60,0),cup(52,90),cup(-52,90),0x53c6ae);
        cap(base,48,0x53c6ae);
        V top=cup(60,0), bottom=cup(52,90);
        for(int i=0;i<24;i++) {
            float angle=pi*(i+1)*(1.f/24);
            float x=cosf(angle),z=sinf(angle);
            V nextTop=cup(60*x,0,60*z),nextBottom=cup(52*x,90,52*z);
            // Project the visible half of the tapered wall between both rims.
            unsigned shade=i<3?0x28948e:i<6?0x40b4a2:i<16?0x53c6ae:i<20?0x64d4b9:0x42b5a1;
            b.quad(top,nextTop,nextBottom,bottom,shade);
            b.rod(top,nextTop,5,0xcff9e7);
            b.rod(bottom,nextBottom,4,0x227f82);
            top=nextTop;
            bottom=nextBottom;
        }
        if(tilt<0) {
            cap(rim,59,0xcff9e7);
            cap(rim,53,0x613f38);
            cap(rim,45,0xa56a45);
            if(r.sip()<.14f) for (int j : (int[]){-1,1}) for(int k=0;k<6;k++) {
                float t=a*3+k*.72f;
                V p=rim+V{j*15.f+4*sinf(t),-26.f-k*5,0};
                b.rod(p,p+V{4*(sinf(t+.72f)-sinf(t)),-5,0},3,0xcff9e7);
            }
        }
        for (int j : (int[]){-1,1}) {
            V p=cup(10.f*j,39,55),q=cup(0,52,55);
            float h=7*cosf(r.cupAngle());
            b.rod(p,q,13,0xfff5d8);
            b.disc(p,h,0xfff5d8); b.disc(q,h,0xfff5d8);
        }
        if(tilt>0) {
            cap(base,52,0x227f82);
            cap(base,47,0x53c6ae);
            cap(base,39,0xcff9e7);
            cap(base,35,0x41ac9e);
        }
        break;
    }
    case Bongo: {
        b.block(200,393,80,18,14,0xffda8b,0x8b4548);
        for (int i : (int[]){0,1}) {
            float x=i?336:144,y=373+7*r.beat(i);
            b.disc({x,437,0},56,0x8b4548,true);
            b.quad({x-76,y,0},{x+76,y,0},{x+55,441,0},{x-55,441,0},0xcb764b);
            b.disc({x,436,0},54,0xcb764b,true);
            for(int j=-2;j<=2;j++) line({x+30*j,y+15,0},{x+22*j,448,0},5,0x8b4548);
            b.disc({x,y,0},78,0x8b4548,true);
            b.disc({x,y-8,0},75,0xffda8b,true);
            b.disc({x,y-10,0},64,r.beat(i)>.92f?0xfff8c7:0xffe9b3,true);
        }
        break;
    }
    case Wheel: {
        V hub{240,359,0};
        for (float angle : (float[]){0.f,pi,pi*.5f}) b.rod(hub,r.wheel(angle),25,0x797d98);
        // Cache the two staggered sets of directions across both rim layers.
        V starts[48],ends[48];
        float t=r.steer();
        float x=cosf(t),y=sinf(t);
        constexpr float c=.9914448614f,d=.1305261922f;
        float offset=1.18f*pi*(1.f/24),u=cosf(offset),v=sinf(offset);
        for(int i=0;i<48;i++) {
            starts[i]={240+95*x,359+79*y,-16*y};
            float a=x*u-y*v,b=x*v+y*u;
            ends[i]={240+95*a,359+79*b,-16*b};
            float next=x*c-y*d;
            y=x*d+y*c;
            x=next;
        }
        for(int j=1;j>=0;j--) for(int i=0;i<48;i++) {
            V delta{0,7.f*j,0};
            b.rod(starts[i]+delta,ends[i]+delta,23,j?0x292f48:0x596889);
        }
        b.rod(r.wheel(-pi*.5f-.1f),r.wheel(-pi*.5f+.1f),24,0xf6be69);
        b.disc(hub,37,0x363f60); b.disc(hub,25,0x797d98);
        b.disc(hub,13,0xf6be69);
        break;
    }
    case Camera: {
        V c=r.camera();
        bool flash=fabsf(a-pi)<.27f;
        b.block(c.x-102,c.y-48,204,110,27,0xcebaf2,0x6b627f);
        b.block(c.x-102,c.y-26,204,75,0,0,0xaa80d4);
        b.block(c.x-32,c.y-73,64,25,19,0xc5afea,0x827499);
        b.block(c.x-83,c.y-65+6*r.shutter(),32,10,12,0xffedac,0xffd56a);
        V lens=c+V{0,7,0};
        b.disc(lens,58,0x312f4c); b.disc(lens,48,0x807694);
        b.disc(lens,41,0x171d38); b.disc(lens,28,0x315582);
        b.disc(lens+V{-12,-10,0},10,0xb8eeff);
        V light=c+V{69,-33,0};
        b.disc(light,10,0xffd56a);
        if(flash) for(int i=0;i<8;i++) {
            V d{cosf(i*pi/4),sinf(i*pi/4),0};
            b.rod(light+d*12,light+d*49,6,0xfff3b8);
        }
        break;
    }
    case Whisk: {
        V c{233,397,0},w=r.whisk();
        b.disc(c+V{0,40,0},57,0x4a7f91,true);
        b.quad({114,390,0},{350,390,0},{290,442,0},{176,442,0},0x75c8c6);
        b.disc(c+V{0,30,0},78,0x75c8c6,true);
        for(int j=0;j<3;j++) b.disc(c+V{0,8.f-6*j,0},112-10*j,j==0?0x4a7f91:j==1?0xa8ede3:0xfaf0bc,true);
        V joint=w+V{35,-43,0};
        for(int i=-1;i<=1;i++) {
            V mid=w+V{7.f+18*i,-24.f+10*i,0};
            b.rod(w,mid,4,0x62839d); b.rod(mid,joint,4,0x62839d);
        }
        line(joint,w+V{90,-111,0},17,0xf28d74);
        break;
    }
    case Paint: {
        b.block(75,308,264,146,15,0xb89877,0xf3dab3);
        b.block(83,315,248,130,0,0,0xfff5dc);
        V tip=r.tip(r.lift());
        for(int i=0;i<32;i++) {
            float t=i * (1.f/32.f);
            if(t>=r.lift()) break;
            line(r.tip(t),r.tip(min(t+.03125f,r.lift())),14,0xd8517c);
        }
        V d{.574f,-.819f,0};
        line(tip+d*43,tip+d*157,16,0x786391);
        line(tip+d*24,tip+d*52,19,0x799bbb);
        b.disc(tip+d*19,14,0x833e4b);
        b.rod(tip,tip+d*19,15,0xd8517c);
        break;
    }
    case Water: {
        V pot{360,407,0};
        b.quad({316,407,0},{404,407,0},{391,466,0},{329,466,0},0xa56449);
        b.disc(pot,49,0xe68e56,true); b.disc(pot,39,0x57332d,true);
        line(pot,{360,354,0},6,0x63b765);
        for (int s : (int[]){-1,1}) {
            V p{360.f+27*s,367.f+13*s-9*r.lift(),0};
            line({360,382,0},p,17,0x63b765);
            b.disc(p,15,0xa7da63);
        }
        auto can=[&](float x,float y){return r.can(x,y);};
        V spout=can(-157,-58);
        ring(can(55,-2),32,14,0x3883a6);
        b.rod(can(-38,20),spout,22,0x68c8ed);
        b.rod(can(-163,-75),can(-151,-41),12,0x96e4f4);
        b.quad(can(-56,-38),can(56,-38),can(56,45),can(-56,45),0x68c8ed);
        b.rod(can(-56,-38),can(56,-38),12,0xc4f5ff);
        b.rod(can(-56,45),can(56,45),12,0x3883a6);
        // 160 ms spacing prevents the pattern aliasing backwards at 20 fps.
        float ms=a*(1200.f/pi);
        for(int start=640;start<=1760;start+=160) {
            float t=(ms-start) * (1.f/600.f);
            if(t<0 || t>=1) continue;
            V source=Rig(start).can(-157,-58);
            V pos=Rig::drop(source,t);
            b.rod(Rig::drop(source,max(0.f,t-.045f)),pos,4,0x59bdf8);
            b.disc(pos,3+(start/160)%2,0x95e8ff);
        }
        break;
    }
    case Loupe: {
        V c=r.lens();
        line(c+V{30,44,0},c+V{78,113,0},23,0xebdabb);
        emit(SC_LAYER_LENS,background?0xb9e8ed:0x123546,
             {c.x,c.y,0,52,float(background>>8),float(background&255)});
        ring(c,57,11,0x62839d); ring(c,52,4,0x63c78c);
        b.rod(c+V{-39,-13,0},c+V{-19,-36,0},6,0xb5faff);
        break;
    }
    default: break;
    }
}


// Short accents in screen space. Keep them out of the book occlusion mask.
inline void accents(Brush b, const Rig& r, Gesture g) {
    float a = r.phase;
    auto sparkle = [&](V center, float strength, unsigned ink) {
        if (strength < .04f)
            return;
        Symbol star{b, center, .7f * sinf(3 * a), strength, ink, 0};
        for (int layer : (int[]){1, 0}) {
            float z = layer * 5;
            for (int sign : (int[]){-1, 1})
                b.quad(star.at(0, sign * 18, z), star.at(4, sign * 4, z), star.at(13, 0, z),
                       star.at(-4, 0, z), layer ? 0x5c6389 : ink);
            for (int sign : (int[]){-1, 1})
                b.quad(star.at(-13, 0, z), star.at(-4, sign * 4, z), star.at(0, sign * 18, z),
                       star.at(4, 0, z), layer ? 0x5c6389 : ink);
        }
    };
    switch (g) {
    case Book: {
        float f = sinf(r.turn);
        if (f > .12f)
            for (int j : (int[]){0, 1}) {
                V edge = r.page(0) + V{-18.f, -13.f - 12 * j, 0};
                b.rod(edge, edge + V{-36 * f, 8 * f, 0}, 4 * f, 0xffe0a1);
            }
        break;
    }
    case Mug: {
        float t = clamp((a - 3.7f) * (1.f/2.5f), 0.f, 1.f);
        if (t > 0 && t < 1)
            Symbol{b, {112, 303 - 66 * t, 0}, .6f * sinf(a * 4), .74f * sinf(pi * t), 0xff7199, 0xad3b67}
                .draw(Love);
        break;
    }
    case Lever:
        for (int side : (int[]){0, 1}) {
            float hit = (fabsf(r.arm(side)) - .55f) * 9;
            if (hit > 0)
                for (int j : (int[]){-1, 0, 1}) {
                    V k = r.knob(side), dir{.48f * j, -1 + .13f * fabsf(j), 0};
                    b.rod(k + dir * 40, k + dir * (40 + 18 * hit), 5 * hit, 0xffcc63);
                }
        }
        break;
    case Wheel:
        for (int side : (int[]){-1, 1})
            for (int j = 0; j < 3; j++) {
                float t = fmodf(4 * a * (1/(2 * pi)) + j * .33f, 1.f);
                V start{240 + side * (123 + 55 * t), 294 + 99 * t, 0};
                b.rod(start, start + V{side * 17.f, 31, 0}, 5 * sinf(pi * t), j == 1 ? 0xffc75e : 0x8fddff);
            }
        break;
    case Camera:
        sparkle(r.camera() + V{88, -67, 0}, 1 - fabsf(a - pi - .45f) * 2, 0xfff6b8);
        break;
    case Whisk:
        for (int j = 0; j < 3; j++) {
            float t = fmodf(3 * a * (1/(2 * pi)) + j * (1.f/3.f), 1.f);
            V c{191 + 17 * cosf(3 * a + j) + j * 19, 374 - 55 * t, 0};
            b.disc(c, 8 * sinf(pi * t), 0xffdc91);
            b.disc(c + V{-1, -1, 0}, 5 * sinf(pi * t), 0xfffce0);
        }
        break;
    case Paint:
        sparkle(r.tip(r.lift()) + V{-16, -19, 0}, .8f * fabsf(sinf(3 * a)), 0xffa2bb);
        break;
    case Water:
        sparkle({410, 329, 0}, 1 - fabsf(a - 4.4f) * .78f, 0xe2ff83);
        sparkle({381, 303, 0}, .66f - fabsf(a - 5.f) * .74f, 0x8aeaff);
        break;
    case Loupe:
        sparkle(r.lens() + V{51, -48, 0}, 1 - fabsf(a - pi) * .85f, 0xffe778);
        break;
    default:
        break;
    }
}

inline void paint(const Point* eyes, const GestureState& m, uint16_t background = 0) {
    auto g = m.gesture;
    if (g < Angry)
        return;
    // The square stage is centered on both the 320x240 and 480x480 canvases.
    Brush b;
    Rig r(m.lastFrame - m.gestureStart, m.wideFace);
    float a = r.phase, spin = .55f * sinf(2 * a), pulse = 1 + .11f * sinf(3 * a);
    if (g == Book) {
        emit(SC_LAYER_MASK_BEGIN);
        book(b, r);
    }
    if (g >= Mic)
        drawProp(b, r, g, background);
    if (g == Lever)
        for (int side : (int[]){0, 1})
            lever(b, r, side);
    if (g >= Mic) {
        if(g==Book) emit(SC_LAYER_MASK_END);
        accents(b, r, g);
    }
    if (g == DJ || g == Keys || g == Mic || g == Guitar || g == Bongo) {
        if (g == DJ)
            deck(b, r);
        if (g == Keys)
            keyboard(b, r);
    } else if (g == Angry || g == Love || g == Worried) {
        bool drop = g == Worried;
        Symbol{b,     {403, drop ? 126 + 17 * sinf(a) : 94.f, 0},           spin,
               pulse, drop ? 0x6ee0ffu : g == Love ? 0xff689du : 0xff604fu, drop ? 0x2c73bfu : 0xa63754u}
            .draw(g);
    } else if (g == Cry) {
        for (int side : (int[]){-1, 1}) {
            float t = fmodf(a * (1/pi) + (side < 0 ? .5f : 0.f), 1.f);
            auto eye = eyes[side > 0];
            Symbol{b, {eye.x, eye.y + 21 + 92 * t * t, 0}, spin, .62f * sinf(pi * t), 0x6ee0ff, 0x2c73bf}
                .draw(g);
        }
    } else if (g == Sleep) {
        for (int i = 0; i < 3; i++)
            Symbol{b,        {319.f + 40 * i, 148.f - 43 * i + 6 * sinf(a + i), 0},
                   spin,     .5f + i * .2f,
                   0xb8baff, 0x625bb3}
                .draw(g);
    }
}
inline bool musical(Gesture g){return g==DJ || g==Keys || g==Mic || g==Guitar || g==Bongo;}
inline void notes(const GestureState& m) {
    Brush b;
    Gesture g=m.gesture;
    float a=Rig(m.lastFrame-m.gestureStart,true).phase,spin=.55f*sinf(2*a);
        for (int i = 0; i < 3; i++) {
            float f = fmodf(a * (1/(2 * pi)) + i * (1.f/3.f), 1.f);
            Symbol{b,
                   {(i == 1 ? 48.f : 432.f) + 9 * sinf(a + i), 148 - 91 * f, 0},
                   spin,
                   .92f * sinf(pi * f),
                   i == 1 ? 0xffbf68u : 0x61e4dau,
                   0x37528b}
                .draw(g);
        }
}
} // namespace scene


namespace hands {
constexpr int size = 136;
struct Placement {
    int x = 0, y = 0;
    bool visible = false;
    float yaw = 0, pitch = 0, roll = 0;
    int from = 3, to = 3;
    float mix = 0;
};

inline float ease(float t) {
    t = clamp(t, 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// Coordinates refer to the centre of each hand. Durations come from hands.ts.
inline Placement sample(ui::Gesture gesture, uint32_t elapsed, int side, bool wideFace = false) {
    Placement p;
    if (gesture >= ui::Frown && gesture < ui::Mic)
        return p;

    if (!ui::usesHand(gesture, side))
        return p;
    if (gesture == ui::None || (gesture == ui::Think && !side))
        return p;
    p.visible = true;
    const int sign = side ? 1 : -1;
    float x = 240 + sign * 149, y = 401;
    if (gesture >= ui::Mic) {
        scene::Rig rig(elapsed, wideFace);
        auto wrist = rig.wrist(gesture, side);
        x = wrist.x;
        y = wrist.y;
        p.yaw = 2.83f;
        p.from = p.to = 0;
        if (gesture == ui::Book) {
            p.roll = side ? 1.24f : rig.pageRoll();
            if (!side)
                p.yaw = rig.pageYaw;
            p.from = p.to = side ? 4 : 7;
        } else if (gesture == ui::Keys) {
            p.roll = rig.keyRoll;
            p.yaw = scene::pi;
            p.from = p.to = 6;

        } else if (gesture == ui::DJ) {
            p.roll = side ? 2.82f : scene::pi - .25f * rig.scratch;
            if (side)
                p.yaw = scene::pi;
            p.from = p.to = side ? 6 : 4;
        } else if (gesture == ui::Lever)
            p.roll = scene::pi * .5f + sign * rig.shaftTilt(side);
        else if (gesture == ui::Bongo) {
            p.roll = scene::pi - .23f;
            p.pitch = .4f + .38f * rig.beat(side);
            p.from = p.to = 4;
        } else if (gesture == ui::Guitar) {
            p.roll = side ? 0.3018856181454772f : 1.76f + .35f * sinf(rig.phase * 4);
            if (!side)
                p.from = p.to = 7;
        } else if (gesture == ui::Wheel)
            p.roll = 1.57f - sign * rig.steer();
        else if (gesture == ui::Camera) {
            p.roll = side ? 1.48f : 1.24f;
            if (!side) {
                p.yaw = scene::pi;
                p.from = p.to = 6;
            }
        } else if (gesture == ui::Mic)
            p.roll = scene::pi * .5f + rig.micTilt();
        else if (gesture == ui::Mug) {
            p.roll = 1.35f + .17f * rig.sip();
            p.yaw = 2.82f - .58f * rig.sip();
            p.pitch = -.45f * rig.sip();
        } else if (gesture == ui::Whisk)
            p.roll = side ? 0.8906982929614965f : 1.18f;
        else if (gesture == ui::Paint) {
            p.roll = side ? 0.9594969679731156f : 1.4f;
            if (!side)
                p.from = p.to = 4;
        } else if (gesture == ui::Water)
            p.roll = scene::pi * .5f - .4f * rig.lift();
        else if (gesture == ui::Loupe)
            p.roll = scene::pi * .5f + 0.6078019961139605f;
        else
            p.roll = 1.36f;
    } else if (gesture == ui::Clap) {
        int t = elapsed % 410;
        float closed = t < 150 ? 1 - ease(t * (1.f/150.f)) : ease((t - 240) * (1.f/120.f));
        x = 240 + sign * (66 - 41 * closed);
        y = 376 - 5 * closed;
        p.roll = -.785398f * (1 - closed);
        p.yaw = -1.24f - .33f * closed;
        p.pitch = .1f * (1 - closed);
        p.from = p.to = 4;
    } else if (gesture == ui::Think) {
        int t = elapsed % 2780;
        float down = t < 620 ? 1 - ease(t * (1.f/620.f)) : ease((t - 1340) * (1.f/620.f));
        x = 299 - 6 * down;
        y = 339 + 6 * down;
        p.from = p.to = 5;
        // Rotate the whole hand so its longitudinal axis points left.
        p.roll = 1.57079633f;
        p.yaw = 3.14159265f - .32f + .24f * down;
        p.pitch = .14f;
    } else if (gesture == ui::Janken) {
        int t = elapsed % 2980;
        int i = t < 900 ? 0 : (t < 1940 ? 1 : 2);
        constexpr int order[] = {3, 0, 2, 3};
        constexpr int start[] = {0, 900, 1940};
        constexpr float heights[] = {141, 150, 142, 141};
        p.from = order[i];
        p.to = order[i + 1];
        p.mix = ease((t - start[i]) * (i ? 1/420.f : 1/380.f));
        float swing = 4 * p.mix * (1 - p.mix);
        x = 240 + sign * (168 - 9 * swing);
        y = 60 + 1.5f * (heights[i] + (heights[i + 1] - heights[i]) * p.mix) - 10 * swing;
        p.roll = .7f - .15f * swing;
        p.yaw = -.2f - .32f * swing;
        p.pitch = .25f * swing;
    } else if (gesture == ui::Demo) {
        int phase = (elapsed + side * 420) % 12000;
        float t = phase * .000523598776f;
        p.yaw = .96f * sinf(t * 2);
        p.pitch = .4f * sinf(t * 3);
        p.roll = .38f * sinf(t * 5);
        y = 406 + 6 * sinf(t * 4);
        constexpr int keys[] = {3, 0, 1, 2, 3, 0, 3};
        p.from = keys[phase / 2000];
        p.to = keys[phase / 2000 + 1];
        p.mix = (int(phase % 2000) - 380) * (1.f/930.f);
    } else {
        p.roll = .21f;
        p.yaw = -.22f;
    }
    p.x = int(roundf(x)) - size / 2;
    p.y = int(roundf(y)) - size / 2;
    return p;
}

struct Motion {
    Placement current[2]{};
    int dx[2]{}, dy[2]{}, front = 1, drag = -1, grabX = 0, grabY = 0;
    uint32_t start = 0;
    Placement source[2]{};
    ui::Gesture active = ui::Demo;
    bool handle(ui::GestureState& menu, int count, int x, int y) {
        if (menu.gesture >= ui::Mic)
            return false;
        if (drag < 0 && count == 1 && x < 452 && y >= 28) {
            for (int i : (int[]){front, 1 - front}) {
                auto& p = current[i];
                int u = x - p.x - 68, v = y - p.y - 68;
                if (p.visible && u * u + v * v < 52 * 52) {
                    drag = front = i;
                    grabX = x - p.x;
                    grabY = y - p.y;

                    break;
                }
            }
        }
        if (drag < 0)
            return false;
        if (count != 1) {
            drag = -1;
            return false;
        }
        auto base = sample(active, start, drag);
        dx[drag] = clamp(x - grabX, 0, 480 - size) - base.x;
        dy[drag] = clamp(y - grabY, 0, 480 - size) - base.y;
        return true;
    }
    uint32_t lastSelection = 0;
    void update(const ui::GestureState& menu, uint32_t now, int count = 2) {
        if (lastSelection != menu.gestureStart || menu.gesture != active) {
            source[0] = current[0];
            source[1] = current[1];
            lastSelection = menu.gestureStart;
            active = menu.gesture;
            drag = -1;
            front = 1;
            dx[0] = dx[1] = dy[0] = dy[1] = 0;
        }
        uint32_t t = now - menu.gestureStart;
        for (int i = 0; i < 2; i++) {
            Placement p = sample(active, t, i, menu.wideFace);
            if (active < ui::Mic && t < 180 && lastSelection && source[i].visible && p.visible && i != drag &&
                !dx[i] && !dy[i]) {
                const auto& old = source[i];
                float f = ease(t * (1.f/180.f));
                p.x = old.x + int(roundf((p.x - old.x) * f));
                p.y = old.y + int(roundf((p.y - old.y) * f));
                p.yaw = old.yaw + (p.yaw - old.yaw) * f;
                p.pitch = old.pitch + (p.pitch - old.pitch) * f;
                p.roll = old.roll + (p.roll - old.roll) * f;
            }
            if (i == drag) {
                auto previous = sample(active, start, i);
                dx[i] += previous.x - p.x;
                dy[i] += previous.y - p.y;
            }
            p.visible = p.visible && i < count;
            p.x = clamp(p.x + dx[i], 0, 480 - size);
            p.y = clamp(p.y + dy[i], 0, 480 - size);
            current[i] = p;
        }
        start = t;
    }
};
struct Pose {
    float curl[4], spread[4];
};
constexpr Pose poses[] = {
    {{.55f, .72f, .91f, 1}, {-.32f, .03f, .08f, .15f}},
    {{.28f, 0, .95f, 1}, {-.74f, .31f, 0, .15f}},
    {{.32f, 0, 0, 1}, {-.7f, -.21f, .22f, .23f}},
    {{0, 0, 0, 0}, {-.85f, -.24f, .05f, .41f}},
    {{.13f, 0, 0, 0}, {-.28f, -.05f, 0, .06f}},
    {{0, 0, .95f, 1}, {-1.53f, 0, 0, .15f}},        // Think: thumb up, index toward screen left
    {{.73f, 0, .93f, 1}, {-.46f, 0, 0, .1f}},       // Single key press
    {{.45f, 0, .54f, .77f}, {-.52f, 0, .12f, .18f}} // Page turn
};


using scene::V;
inline void draw(int side,const Placement& hand,const ui::GestureState& menu,const float* curls) {
    using namespace scene;
    int left=(hand.x+(hand.x>0))/2, top=(hand.y+(hand.y>0))/2;
    emit(SC_LAYER_TILE,menu.gesture==ui::Book && !side,{float(left+40),float(top)});
    float cy=cosf(hand.yaw),sy=sinf(hand.yaw),cx=cosf(hand.pitch),sx=sinf(hand.pitch);
    float cz=cosf(hand.roll),sz=sinf(hand.roll);
    auto rotate=[&](V v) {
        float x=cy*v.x+sy*v.z,z=-sy*v.x+cy*v.z;
        float y=cx*v.y-sx*z;
        return V{(side?1:-1)*(cz*x-sz*y),-sz*x-cz*y,sx*v.y+cx*z};
    };
    constexpr float scale=.655f;
    auto project=[&](V v){return rotate(v)*scale+V{34+hand.x*.5f-left,34+hand.y*.5f-top,0};};
    V a0=project({1,-11,0}),n=rotate({0,0,1});
    emit(SC_LAYER_ELLIPSOID,0,{a0.x,a0.y,a0.z,n.x,n.y,n.z,23*scale,23.f/17});
    auto capsule=[](V a,V b,float r){
        emit(SC_LAYER_CAPSULE,0,{a.x,a.y,a.z,b.x,b.y,b.z,r});
    };
        const auto& a = poses[hand.from];
        const auto& b = poses[hand.to];
        for (int i = 0; i < 4; i++) {
            float f = menu.gesture == ui::Demo ? ease(hand.mix - i * (110.f/930)) : hand.mix;
            float curl = curls ? curls[i] : a.curl[i] + f * (b.curl[i] - a.curl[i]);
            float spread = a.spread[i] + f * (b.spread[i] - a.spread[i]);
            bool thumb = i == 0;
            V p = thumb ? V{-15, -13, 3} : V{float((i - 2) * 14 + 1), i == 3 ? 0.f : 3.f, float((i - 2) * 2)};
            float total = thumb ? 20.f : (i == 3 ? 22.f : 25.f);
            for (int j = 0; j < 2; j++) {
                float bend = curl * (j ? 2.65f : .69f) * (thumb ? .61f : 1);
                V dir{sinf(spread) * cosf(bend), cosf(spread) * cosf(bend), sinf(bend)};
                V next = p + dir * (total * (j ? .46f : .54f));
                capsule(project(p), project(next), (thumb ? 8.f : 7.5f) * scale);
                p = next;
            }
        }

    emit(SC_LAYER_END);
}
}
}
