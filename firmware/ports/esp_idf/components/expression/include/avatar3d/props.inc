// Included in namespace scene. Palettes follow hand_props at 7657000ec.
inline void drawProp(Brush b,const Rig& r,Gesture g,uint16_t background) {
    const float a=r.phase;
    auto line=[&](V p,V q,float width,unsigned color) {
        b.rod(p,q,width,color);
        b.disc(p,width*.5f,color);
        b.disc(q,width*.5f,color);
    };
    auto ring=[&](V c,float radius,float w,unsigned color) {
        V prev=c+V{radius,0,0};
        for(int i=1;i<=32;i++) {
            float t=pi*(i+.12f)/16;
            V p=c+V{radius*cosf(t),radius*sinf(t),0};
            b.rod(prev,p,w,color);
            float end=pi*i/16;
            prev=c+V{radius*cosf(end),radius*sinf(end),0};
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
        for(int i=0;i<3;i++) for(int s:{-1,1})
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
            V v[32];
            for(int j=0;j<32;j++) {
                float t=pi*j/16;
                v[j]=center+V{radius*cosf(t),radius*fabsf(tilt)*sinf(t),0};
            }
            b.poly(v,32,ink);
        };
        V rim=r.rim(),base=r.cup(0,90);
        V prev=r.cup(48,15);
        for(int i=1;i<=16;i++) {
            float t=i*pi/16;
            V p=r.cup(48+53*sinf(t),45-30*cosf(t));
            line(prev,p,12,0x227f82);
            prev=p;
        }
        cap(base,52,0x227f82);
        cap(rim,60,0x53c6ae);
        b.quad(r.cup(-60,0),r.cup(60,0),r.cup(52,90),r.cup(-52,90),0x53c6ae);
        cap(base,48,0x53c6ae);
        for(int i=0;i<24;i++) {
            float t0=pi*i/24,t1=pi*(i+1)/24;
            auto edge=[&](float t,float h,float radius) {
                return r.cup(radius*cosf(t),h,radius*sinf(t));
            };
            // Project the visible half of the tapered wall between both rims.
            unsigned shade=i<3?0x28948e:i<6?0x40b4a2:i<16?0x53c6ae:i<20?0x64d4b9:0x42b5a1;
            b.quad(edge(t0,0,60),edge(t1,0,60),edge(t1,90,52),edge(t0,90,52),shade);
            b.rod(edge(t0,0,60),edge(t1,0,60),5,0xcff9e7);
            b.rod(edge(t0,90,52),edge(t1,90,52),4,0x227f82);
        }
        if(tilt<0) {
            cap(rim,59,0xcff9e7);
            cap(rim,53,0x613f38);
            cap(rim,45,0xa56a45);
            if(r.sip()<.14f) for(int j:{-1,1}) for(int k=0;k<6;k++) {
                float t=a*3+k*.72f;
                V p=rim+V{j*15.f+4*sinf(t),-26.f-k*5,0};
                b.rod(p,p+V{4*(sinf(t+.72f)-sinf(t)),-5,0},3,0xcff9e7);
            }
        }
        for(int j:{-1,1}) {
            V p=r.cup(10.f*j,39,55),q=r.cup(0,52,55);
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
        for(int i:{0,1}) {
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
        for(float angle:{0.f,pi,pi*.5f}) b.rod(hub,r.wheel(angle),25,0x797d98);
        for(int j=1;j>=0;j--) for(int i=0;i<48;i++) {
            V d{0,7.f*j,0};
            b.rod(r.wheel(i*pi/24)+d,r.wheel((i+1.18f)*pi/24)+d,23,j?0x292f48:0x596889);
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
            float t=i/32.f;
            if(t>=r.lift()) break;
            line(r.tip(t),r.tip(std::min(t+.03125f,r.lift())),14,0xd8517c);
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
        for(int s:{-1,1}) {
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
            float t=(ms-start)/600.f;
            if(t<0 || t>=1) continue;
            V source=Rig(start).can(-157,-58);
            V pos=Rig::drop(source,t);
            b.rod(Rig::drop(source,std::max(0.f,t-.045f)),pos,4,0x59bdf8);
            b.disc(pos,3+(start/160)%2,0x95e8ff);
        }
        break;
    }
    case Loupe: {
        V c=r.lens();
        line(c+V{30,44,0},c+V{78,113,0},23,0xebdabb);
        // Sample the face before writing the lens. Row order runs away from
        // its centre so the magnification never samples an overwritten row.
        int cx=int(c.x),cy=int(c.y);
        const int step=480/b.extent;
        uint16_t row[105];
        for(int s:{-1,1}) for(int dy=52;dy>=(s<0?1:0);--dy) {
            if ((cy+s*dy)%step) continue;
            int span=int(sqrtf(52*52-dy*dy));
            int first=-span+(cx-span)%step;
            int count=0;
            for(int x=first;x<=span;x+=step) {
                auto v=b.pixels[((cy+s*dy*2/3)/step)*b.stride+(cx+x*2/3)/step];
                row[count++]=v!=background?v:color(background?0xb9e8ed:0x123546);
            }
            const int y=(cy+s*dy)/step,left=(cx+first)/step;
            std::copy_n(row,count,b.pixels+y*b.stride+left);
            if (b.ink) b.ink[y].include(left,left+count);
        }
        ring(c,57,11,0x62839d); ring(c,52,4,0x63c78c);
        b.rod(c+V{-39,-13,0},c+V{-19,-36,0},6,0xb5faff);
        break;
    }
    default: break;
    }
}
