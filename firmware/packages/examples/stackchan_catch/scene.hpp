#pragma once
#include "game.hpp"
#include "assets.hpp"
namespace catching {
inline constexpr int xs[]{52,160,268},ys[]{31,50,69,88,107};
struct Layout {
    stackchan::MiniAppCanvas<128> canvas{};
    unsigned digits{},miss{},drop{},player{};
    constexpr void put(unsigned kind,unsigned slot,int x,int y,unsigned w,unsigned h,uint16_t color=0) {
        canvas.commands[canvas.header.count++]={uint8_t(kind),uint8_t(slot),int16_t(x),int16_t(y),uint16_t(w),uint16_t(h),color};
    }
    constexpr void rect(int x,int y,unsigned w,unsigned h,uint16_t color) {put(SC_MINI_RECT,255,x,y,w,h,color);}
    constexpr void text(int x,int y,stackchan::Text label,uint16_t color,unsigned scale=1) {
        for(unsigned i=0;i<label.size;++i,x+=8*scale) if(label.data[i]!=' ') {
            put(SC_MINI_GLYPH,label.data[i],x,y,14*scale,14*scale,color);
        }
    }
    constexpr void border(int x,int y,int w,int h,int stroke,uint16_t color) {
        rect(x,y,w,stroke,color);rect(x,y+h-stroke,w,stroke,color);
        rect(x,y+stroke,stroke,h-2*stroke,color);rect(x+w-stroke,y+stroke,stroke,h-2*stroke,color);
    }
    constexpr Layout(Phase phase) {
        canvas.header={handle,0,background,0};
        rect(4,3,312,2,ink);rect(4,191,312,2,ink);rect(4,5,2,186,ghost);rect(314,5,2,186,ghost);
        for(int x:xs){rect(x-1,31,2,94,ghost);rect(x-18,174,36,2,ghost);}
        text(10,9,"SCORE",ink);digits=canvas.header.count;text(58,9,"000",ink);
        text(125,9,"CATCH",ink);text(211,9,"MISS",ink);
        miss=canvas.header.count;
        for(int i=0;i<3;++i) put(SC_MINI_SPRITE,8,260+i*16,8,12,12);
        drop=canvas.header.count;
        for(int i=0;i<2;++i) {
            for(int y:ys) rect(-100,y+11,12,2,ghost);
            put(SC_MINI_SPRITE,3,-100,31,24,24);text(-100,35,"!",ink);
        }
        player=canvas.header.count;
        put(SC_MINI_SPRITE,1,136,125,48,48);rect(142,174,36,2,ink);
        stackchan::Text labels[]{"LEFT","START","RIGHT"};
        for(unsigned i=0;i<3;++i) {
            auto color=((i==1)!=(phase==Phase::playing)) ? ink : ghost;
            int x=8+104*i;border(x,178,96,15,1,color);text(x+48-int(labels[i].size)*4,179,labels[i],color);
        }
        if(phase!=Phase::playing) {
            bool over=phase==Phase::gameOver;
            int x=over ? 66 : 82,y=over ? 54 : 61,w=320-x*2,h=over ? 78 : 60;
            rect(x,y,w,h,background);border(x,y,w,h,3,ink);
            stackchan::Text title=over ? stackchan::Text("GAME OVER") : stackchan::Text("CATCH");
            text(160-title.size*8,y+5,title,ink,2);text(120,over ? 106 : 95,"TAP CENTER",ink);
        }
    }
};
inline constexpr Layout layouts[]{Phase::title,Phase::playing,Phase::gameOver};
class Scene {
    int phase_=-1;
public:
    stackchan::MiniAppCanvas<128> canvas{};
    void update(const Game& game) {
        const Layout& layout=layouts[int(game.phase)];
        if(phase_!=int(game.phase)) {
            stackchan::detail::copy(&canvas,&layout.canvas,sizeof(canvas));
            phase_=int(game.phase);
        }
        for(int i=2,n=game.score;i>=0;--i,n/=10) canvas.commands[layout.digits+i].sprite=uint8_t('0'+n%10);
        for(int i=0;i<3;++i) canvas.commands[layout.miss+i].sprite=i<game.misses ? 7 : 8;
        for(unsigned i=0;i<2;++i) {
            const auto& d=game.drops[i];
            auto* ops=canvas.commands+layout.drop+i*7;
            int x=d.active ? xs[d.spec.lane] : -100;
            for(int k=0;k<5;++k) ops[k].x=x-6;
            ops[5].sprite=3+d.spec.kind;ops[5].x=x-12;ops[5].y=ys[d.step];
            ops[6].x=d.active && d.spec.kind==bomb ? x-21 : -100;
            ops[6].y=ys[d.step]+4;
        }
        auto* player=canvas.commands+layout.player;
        player[0].sprite=game.player;player[0].x=xs[game.player]-24;
        player[1].x=xs[game.player]-18;
    }
};
}
