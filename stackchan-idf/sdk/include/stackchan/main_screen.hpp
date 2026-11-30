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
    Result<WidgetHandle> scrollRegion(WidgetHandle parent, WidgetRect bounds) const {
        return createNode(parent, bounds, SC_WIDGET_SCROLL_REGION, 0xffff, {});
    }
    Result<WidgetHandle> button(WidgetHandle parent, WidgetRect bounds, uint16_t background = 0xdefb) const {
        return createNode(parent, bounds, SC_WIDGET_BUTTON, background, {});
    }
    Result<WidgetHandle> label(WidgetHandle parent, WidgetRect bounds, Text text,
                               uint16_t foreground = 0x1082) const {
        return createNode(parent, bounds, SC_WIDGET_TEXT, foreground, text);
    }
    Result<WidgetHandle> passwordKeyboard(WidgetHandle parent, WidgetRect bounds) const {
        return createNode(parent, bounds, SC_WIDGET_PASSWORD, 0, {});
    }
    Result<WidgetHandle> slider(WidgetHandle parent, WidgetRect bounds, uint16_t percent) const {
        return createNode(parent, bounds, SC_WIDGET_SLIDER, percent, {});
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
inline Result<MainScreenHandle> openMain(MainScreen screen) {
    if (mainShuttingDown) return Result<MainScreenHandle>::err(SC_UNAVAILABLE);
    sc_mini_app_view view{};
    if (screen.text.size>=sizeof(view.text) || (screen.text.size && !screen.text.data))
        return Result<MainScreenHandle>::err(SC_INVALID);
    copy(view.text,screen.text.data,screen.text.size);
    auto result=call(SC_MAIN_OPEN,&view,sizeof(view));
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
