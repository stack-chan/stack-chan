#pragma once
#include "timeline.hpp"

namespace stackchan {
template<size_t N> struct MainCanvas {
    uint32_t session{};
    MiniAppCanvas<N> canvas;
};
template<size_t W,size_t H> struct MainSprite {
    uint32_t session{};
    MiniAppSprite<W,H> sprite;
};
// MainScene3D uses the same clear / build / present lifecycle as MainCanvas.
template<size_t N> struct Scene3D {
    static_assert(N>0 && N<=SC_SCENE3D_MAX_TRIANGLES);
    sc_scene3d header{1,0,0,0,{0,0,6},{0,0,0},55};
    sc_scene3d_triangle triangles[N]{};
    void clear(uint16_t background) { header.count=0; header.background=background; }
    void camera(sc_point eye,sc_point target,float fovDegrees=55) {
        header.eye=eye; header.target=target; header.fov_degrees=fovDegrees;
    }
    Status triangle(const sc_point& a,const sc_point& b,const sc_point& c,uint16_t color) {
        if(header.count>=N) return Status::err(SC_LIMIT);
        auto& t=triangles[header.count++];
        t.a.x=a.x; t.a.y=a.y; t.a.z=a.z;
        t.b.x=b.x; t.b.y=b.y; t.b.z=b.z;
        t.c.x=c.x; t.c.y=c.y; t.c.z=c.z;
        t.color=color; t.reserved=0;
        return Status::ok({});
    }
    Status quad(const sc_point& a,const sc_point& b,const sc_point& c,const sc_point& d,uint16_t color) {
        if(header.count>N || N-header.count<2) return Status::err(SC_LIMIT);
        triangle(a,b,c,color);
        return triangle(a,c,d,color);
    }
    template<size_t V,size_t I> Status mesh(const sc_point (&vertices)[V],
                                           const uint16_t (&indices)[I],uint16_t color) {
        static_assert(I%3==0 && I>0);
        if(header.count>N || I/3>N-header.count) return Status::err(SC_LIMIT);
        for (auto index:indices) if(index>=V) return Status::err(SC_INVALID);
        for(size_t i=0;i<I;i+=3) triangle(vertices[indices[i]],vertices[indices[i+1]],vertices[indices[i+2]],color);
        return Status::ok({});
    }
};
template<size_t N> struct MainScene3D {
    uint32_t session{};
    Scene3D<N> scene;
};
using WidgetRect = sc_widget_rect;
struct MainScreenHandle {
    uint32_t session{};
    Result<TimelineHandle> createTimeline(int32_t initial) const {
        return session ? detail::createTimeline(initial, session) : Result<TimelineHandle>::err(SC_INVALID);
    }
    Result<WidgetHandle> container(WidgetHandle parent, WidgetRect bounds,
                                   uint16_t background = 0xffff) const {
        return createNode(parent, bounds, SC_WIDGET_CONTAINER, background, {});
    }
    Result<WidgetHandle> scrollRegion(WidgetHandle parent, WidgetRect bounds,
                                      bool pixelScroll = false) const {
        return createNode(parent, bounds, SC_WIDGET_SCROLL_REGION, pixelScroll ? 1 : 0xffff, {});
    }
    Result<WidgetHandle> screenBackground(uint16_t color) const {
        return createNode({}, {0, 0, 320, 240}, SC_WIDGET_SCREEN_BACKGROUND, color, {});
    }
    Result<WidgetHandle> button(WidgetHandle parent, WidgetRect bounds, uint16_t background = 0xdefb) const {
        return createNode(parent, bounds, SC_WIDGET_BUTTON, background, {});
    }
    enum class ButtonAppearance : uint8_t {
        rounded = SC_WIDGET_ACTION_BUTTON,
        row = SC_WIDGET_ROW_BUTTON,
        plain = SC_WIDGET_PLAIN_BUTTON,
        flat = SC_WIDGET_FLAT_BUTTON
    };
    Result<WidgetHandle> actionButton(WidgetHandle parent, WidgetRect bounds,
                                      ButtonAppearance appearance = ButtonAppearance::rounded,
                                      uint16_t background = 0x2125, Text icon = {}) const {
        return createNode(parent, bounds, static_cast<uint16_t>(appearance), background, icon);
    }
    Result<WidgetHandle> label(WidgetHandle parent, WidgetRect bounds, Text text,
                               uint16_t foreground = 0x1082) const {
        return createNode(parent, bounds, SC_WIDGET_TEXT, foreground, text);
    }
    Status setButtonColor(WidgetHandle node, uint16_t background) const {
        if (!session || node.session != session || !node.id)
            return Status::err(SC_INVALID);
        return detail::write(SC_WIDGET_BUTTON_COLOR, sc_widget_button_color{session, node.id, background});
    }
    Status setScrollChildTop(WidgetHandle node, int16_t top) const {
        if (!session || node.session != session || !node.id)
            return Status::err(SC_INVALID);
        return detail::write(SC_WIDGET_SCROLL_CHILD_TOP, sc_widget_child_top{session, node.id, top});
    }
    Result<WidgetHandle> brandLabel(WidgetHandle parent, WidgetRect bounds, Text text) const {
        return createNode(parent, bounds, SC_WIDGET_BRAND_TEXT, 0xffff, text);
    }
    Result<WidgetHandle> styledBox(WidgetHandle parent, WidgetRect bounds, uint16_t background,
                                   sc_widget_box_style style, Text caption = {}, bool button = false) const {
        sc_widget_box_caption box{style, {}};
        if (caption.size >= sizeof(box.caption) || (caption.size && !caption.data))
            return Result<WidgetHandle>::err(SC_INVALID);
        detail::copy(box.caption, caption.data, caption.size);
        return createNode(parent, bounds, button ? SC_WIDGET_STYLED_BUTTON : SC_WIDGET_STYLED_BOX, background,
                          {reinterpret_cast<const char*>(&box), uint32_t(sizeof(style)) + caption.size});
    }
    Result<WidgetHandle> leftLabel(WidgetHandle parent, WidgetRect bounds, Text text,
                                   uint16_t foreground = 0xffff) const {
        return createNode(parent, bounds, SC_WIDGET_LEFT_TEXT, foreground, text);
    }
    Result<WidgetHandle> icon(WidgetHandle parent, WidgetRect bounds, Text name) const {
        return createNode(parent, bounds, SC_WIDGET_ICON, 0xffff, name);
    }
    Result<WidgetHandle> image64(WidgetHandle parent, int16_t x, int16_t y) const {
        return createNode(parent, {x, y, 64, 64}, SC_WIDGET_IMAGE64, 0, {});
    }
    Result<WidgetHandle> paragraph(WidgetHandle parent, WidgetRect bounds, Text text, uint16_t ink) const {
        return createNode(parent, bounds, SC_WIDGET_PARAGRAPH, ink, text);
    }
    template <size_t Count>
    Result<WidgetHandle> stencil(WidgetHandle parent, WidgetRect bounds, uint16_t ink,
                                 const sc_widget_span (&spans)[Count]) const {
        static_assert(Count > 0 && Count <= 15);
        return createNode(parent, bounds, SC_WIDGET_STENCIL, ink,
                          {reinterpret_cast<const char*>(spans), sizeof(spans)});
    }
    Result<WidgetHandle> levelRow(WidgetHandle parent, WidgetRect bounds) const {
        return createNode(parent, bounds, SC_WIDGET_LEVEL_ROW, 0, {});
    }
    Status setLevelRow(WidgetHandle row, int16_t top, uint16_t bars, Text caption) const {
        sc_widget item{};
        if (row.session != session || !row.id || bars > 4 || caption.size >= sizeof(item.text) ||
            (caption.size && !caption.data))
            return Status::err(SC_INVALID);
        item.session = session;
        item.id = row.id;
        item.kind = SC_WIDGET_LEVEL_ROW;
        item.color = bars;
        item.bounds.y = top;
        detail::copy(item.text, caption.data, caption.size);
        return detail::write(SC_WIDGET_LABEL, item);
    }
    Result<WidgetHandle> passwordKeyboard(WidgetHandle parent, WidgetRect bounds,
                                          WidgetHandle confirm = {}) const {
        if (confirm.id && confirm.session != session)
            return Result<WidgetHandle>::err(SC_INVALID);
        return createNode(parent, bounds, SC_WIDGET_PASSWORD, confirm.id, {});
    }
    Result<WidgetHandle> slider(WidgetHandle parent, WidgetRect bounds, uint16_t percent) const {
        return createNode(parent, bounds, SC_WIDGET_SLIDER, percent, {});
    }
    Result<WidgetHandle> seekSlider(WidgetHandle parent, WidgetRect bounds, uint16_t percent,
                                    bool enabled) const {
        return createNode(parent, bounds, enabled ? SC_WIDGET_SEEK : SC_WIDGET_SEEK_DISABLED, percent, {});
    }
    Status setSlider(WidgetHandle node, uint16_t percent) const {
        if (node.session != session || !node.id || percent > 100)
            return Status::err(SC_INVALID);
        sc_widget n{};
        n.session = session;
        n.id = node.id;
        n.color = percent;
        return detail::call(SC_WIDGET_SLIDER_VALUE, &n, sizeof(n));
    }
    Status setLabel(WidgetHandle node, Text text) const {
        sc_widget item{};
        if (node.session != session || !node.id || text.size >= sizeof(item.text) ||
            (text.size && !text.data))
            return Status::err(SC_INVALID);
        item.session = session;
        item.id = node.id;
        detail::copy(item.text, text.data, text.size);
        return detail::write(SC_WIDGET_LABEL, item);
    }
    Status schedule(uint32_t delayMs) const {
        return detail::write(SC_WIDGET_SCHEDULE, sc_widget_delay{session, delayMs});
    }

  private:
    Result<WidgetHandle> createNode(WidgetHandle parent, WidgetRect bounds, uint16_t kind, uint16_t color,
                                    Text text) const {
        sc_widget item{};
        if ((parent.id && parent.session != session) || (!parent.id && parent.session) ||
            text.size >= sizeof(item.text) || (text.size && !text.data))
            return Result<WidgetHandle>::err(SC_INVALID);
        item.session = session;
        item.parent = parent.id;
        item.kind = kind;
        item.color = color;
        item.bounds = bounds;
        detail::copy(item.text, text.data, text.size);
        auto result = detail::call(SC_WIDGET_CREATE, &item, sizeof(item));
        if (result.isErr())
            return Result<WidgetHandle>::err(result.error());
        return Result<WidgetHandle>::ok({session, item.id});
    }

  public:
    Status close() const;
    Status setText(Text text) const {
        sc_mini_app_view view{};
        if (text.size>=sizeof(view.text) || (text.size && !text.data)) return Status::err(SC_INVALID);
        view.handle=session;
        detail::copy(view.text,text.data,text.size);
        return detail::write(SC_MAIN_TEXT,view);
    }
    template<size_t N> Status present(MainCanvas<N>& content) const {
        auto& frame=content.canvas;
        if (frame.header.count>N) return Status::err(SC_LIMIT);
        content.session=session;
        frame.header.handle=1;
        return detail::call(SC_MAIN_CANVAS,&content,
            sizeof(content.session)+sizeof(frame.header)+frame.header.count*sizeof(sc_mini_draw));
    }
    template<size_t N> Status present(MainScene3D<N>& content) const {
        static_assert(sizeof(MainScene3D<N>)==sizeof(uint32_t)+sizeof(sc_scene3d)+N*sizeof(sc_scene3d_triangle));
        auto& scene=content.scene;
        if(!session) return Status::err(SC_INVALID);
        if(scene.header.count>N) return Status::err(SC_LIMIT);
        content.session=session;
        scene.header.handle=1;
        return detail::call(SC_MAIN_SCENE3D,&content,
            sizeof(content.session)+sizeof(scene.header)+scene.header.count*sizeof(sc_scene3d_triangle));
    }
    template<size_t W,size_t H> Status setSprite(MainSprite<W,H>& content) const {
        if (content.sprite.header.width!=W || content.sprite.header.height!=H) return Status::err(SC_INVALID);
        content.session=session;
        content.sprite.header.handle=1;
        return detail::call(SC_MAIN_SPRITE,&content,sizeof(content.session)+sizeof(content.sprite));
    }
};
struct MainScreen {
    Text text{};
    void* user{};
    void (*onShow)(void*,MainScreenHandle){};
    void (*onHide)(void*){};
    void (*onClose)(void*){};
    void (*onTouch)(void*,MainScreenHandle,uint16_t x,uint16_t y){};
    void (*onTap)(void*, MainScreenHandle, WidgetHandle){};
    void (*onTimeout)(void*, MainScreenHandle){};
    void (*onSlide)(void*, MainScreenHandle, WidgetHandle, unsigned percent, bool released){};
    void (*onScroll)(void*, MainScreenHandle, int rows){};
    void (*onPixelScroll)(void*, MainScreenHandle, int pixels){};
};
namespace detail {
struct ScreenBinding { MainScreen hooks; MainScreenHandle handle; };
inline ScreenBinding mainScreen{};
inline uint32_t closingMain{};
inline bool mainShuttingDown{};

inline void notifyMainClose(ScreenBinding binding) {
    if (!binding.handle.session) return;
    auto previous=closingMain;
    closingMain=binding.handle.session;
    if (binding.hooks.onHide) binding.hooks.onHide(binding.hooks.user);
    if (binding.hooks.onClose) binding.hooks.onClose(binding.hooks.user);
    closingMain=previous;
}
inline void reconcileMain() {
    if (!mainScreen.handle.session) return;
    auto current=read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isOk() && current.value()!=mainScreen.handle.session) {
        auto previous=mainScreen;
        mainScreen={};
        notifyMainClose(previous);
    }
}
inline Result<MainScreenHandle> openMain(MainScreen screen, uint16_t app = 0) {
    if (mainShuttingDown) return Result<MainScreenHandle>::err(SC_UNAVAILABLE);
    sc_mini_app_view view{};
    view.handle = app;
    if (screen.text.size>=sizeof(view.text) || (screen.text.size && !screen.text.data))
        return Result<MainScreenHandle>::err(SC_INVALID);
    copy(view.text,screen.text.data,screen.text.size);
    auto result = call(app ? SC_MINI_APP_OPEN_WIDGETS : SC_MAIN_OPEN, &view, sizeof(view));
    if (result.isErr()) return Result<MainScreenHandle>::err(result.error());
    MainScreenHandle handle{view.handle};
    auto previous=mainScreen;
    screen.text={};
    mainScreen={screen,handle};
    notifyMainClose(previous);
    if (mainScreen.handle.session==handle.session && screen.onShow) screen.onShow(screen.user,handle);
    return Result<MainScreenHandle>::ok(handle);
}
inline void shutdownMain() {
    mainShuttingDown=true;
    auto previous=mainScreen;
    mainScreen={};
    if (previous.handle.session) write(SC_MAIN_CLOSE,previous.handle.session);
    notifyMainClose(previous);
}
}
inline Status MainScreenHandle::close() const {
    auto result=detail::write(SC_MAIN_CLOSE,session);
    if (result.isOk()) detail::reconcileMain();
    return result;
}
}
