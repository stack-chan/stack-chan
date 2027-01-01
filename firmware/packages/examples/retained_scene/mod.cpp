#include <stackchan/mod.hpp>
#include <stackchan/scene3d_v2.hpp>

using namespace stackchan;
namespace {
RetainedScene face{},app{};
MainScreenHandle screen{};
sc_scene3d_mesh_ref faceMesh{},appMesh{};
unsigned phase{};
struct Mesh {
    sc_scene3d_v2_vertex vertices[100];
    sc_scene3d_v2_triangle triangles[162];
} mesh;
static_assert(sizeof(Mesh)==100*12+162*8);
Status update(RetainedScene role,sc_scene3d_mesh_ref& ref,bool shifted) {
    for(unsigned y=0;y<10;++y)for(unsigned x=0;x<10;++x){
        const auto i=y*10+x;
        mesh.vertices[i]={float(int(x)-4)*.45f+float(shifted?.20f:0.f),float(int(y)-4)*.45f,0.0f};
    }
    unsigned i=0;
    for(uint16_t y=0;y<9;++y)for(uint16_t x=0;x<9;++x) {
        const uint16_t a=y*10+x,b=a+1,c=a+10,d=c+1;
        const bool eyes=(y==5 || y==6) && (x==2 || x==6);
        const bool mouth=y==2 && (x==3 || x==4 || x==5);
        const uint16_t color=eyes||mouth?0xffff:shifted?0x239f:0x04b0;
        mesh.triangles[i++]={a,b,d,color};mesh.triangles[i++]={a,d,c,color};
    }
    auto opened=role.begin(100,162);
    if(opened.isErr())return Status::err(opened.error());
    const auto candidate=opened.value();
    const auto *bytes=reinterpret_cast<const uint8_t*>(&mesh);
    for(unsigned p=0;p<sizeof(mesh);){
        const unsigned n=sizeof(mesh)-p>1024?1024:sizeof(mesh)-p;
        const auto wrote=role.write(candidate,p,bytes+p,n);
        if(wrote.isErr()){role.discard(candidate);return wrote;}
        p+=n;
    }
    auto committed=role.commit(candidate);
    if(committed.isErr())return committed;
    ref=candidate;return Status::ok({});
}
Status present(RetainedScene role,sc_scene3d_mesh_ref meshRef) {
    return role.present({meshRef,0x18c3,0,{0,0,6},{0,0,0},55});
}
Status setup(StackchanContext& ctx) {
    if (ctx.face.setEmotion(Emotion::happy).isErr() ||
        ctx.face.setGaze(Eye::left,.25f,-.5f).isErr() ||
        ctx.face.setEyeOpen(Eye::right,.75f).isErr() ||
        ctx.face.setMouthOpen(.5f).isErr() ||
        ctx.face.setColor(Theme::primary,12,34,56).isErr()) return Status::err(SC_INVALID);
    const auto caps=RetainedScene::capabilities(SC_SCENE3D_FACE);
    if(caps.isErr()||caps.value().width!=320||caps.value().height!=240||caps.value().max_triangles<162)return Status::err(SC_UNAVAILABLE);
    const auto opened=RetainedScene::open(SC_SCENE3D_FACE);
    if(opened.isErr())return Status::err(opened.error());
    face=opened.value();
    const auto loaded=update(face,faceMesh,false);
    if(loaded.isErr())return loaded;
    return present(face,faceMesh);
}
Status timer(StackchanContext& ctx) {
    if(phase++==0){
        const auto loaded=update(face,faceMesh,true);
        return loaded.isErr()?loaded:present(face,faceMesh);
    }
    if(phase==2){
        MainScreen main{};main.text="Retained scene";
        auto opened=ctx.ui.setMain(main);if(opened.isErr())return Status::err(opened.error());
        screen=opened.value();
        auto caps=RetainedScene::capabilities(SC_SCENE3D_FOREGROUND);
        if(caps.isErr()||caps.value().height!=196)return Status::err(SC_UNAVAILABLE);
        auto scope=RetainedScene::open(SC_SCENE3D_FOREGROUND,screen);
        if(scope.isErr())return Status::err(scope.error());app=scope.value();
        auto loaded=update(app,appMesh,false);
        return loaded.isErr()?loaded:present(app,appMesh);
    }
    if(phase==3){
        auto done=app.close();if(done.isErr())return done;
        done=screen.close();if(done.isErr())return done;
        return present(face,faceMesh);
    }
    return Status::ok({});
}
Status close(StackchanContext&){
    return face.close();
}
constexpr Mod mod{.onContextCreated=setup,.onClose=close,.onTimer=timer};
}
STACKCHAN_MOD(mod)