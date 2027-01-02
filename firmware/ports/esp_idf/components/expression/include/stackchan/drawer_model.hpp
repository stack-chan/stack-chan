#pragma once
#include "stackchan/animation_timelines.hpp"
#include "stackchan/drawer_items.hpp"
#include "stackchan/expression.hpp"
#include "stackchan/face_frame_abi.h"
#include "stackchan/localization.hpp"
#include "stackchan/mini_canvas.hpp"
#include "stackchan/mod_abi.h"
#include "stackchan/scene3d_v2_abi.h"
#include "stackchan/thumbnail_image.hpp"
#include "stackchan/widget_abi.h"
#include <array>
#include <cstddef>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>

namespace stackchan::expression {
enum class ScreenKind { face, launcher, app, main };
enum class DrawerUpdate : uint8_t { full, panelFirst, faceOnly };
enum class FaceBarButton : uint8_t { none, apps, menu };
struct WidgetTree {
    std::array<sc_widget, SC_WIDGET_LIMIT> nodes{};
    std::array<std::shared_ptr<const std::string>, SC_WIDGET_LIMIT> extendedText{};
    std::array<uint8_t, SC_WIDGET_LIMIT> lineHeights{};
    const char* text(unsigned index) const {
        return extendedText[index] ? extendedText[index]->c_str() : nodes[index].text;
    }
    uint16_t count{};
    uint16_t disabledButtons{};
    uint16_t imageNode{};
    uint32_t imageRevision{};
};
inline constexpr std::string_view miniAppIcon(uint8_t icon) {
    constexpr std::string_view names[]{"play",    "play",  "apps",     "back",     "camera",     "check",
                                       "close",   "clock", "language", "menu",     "microphone", "offline",
                                       "palette", "retry", "scan",     "settings", "volume",     "wifi"};
    static_assert(std::size(names) == SC_MINI_ICON_COUNT);
    return icon < SC_MINI_ICON_COUNT ? names[icon] : names[0];
}
inline constexpr int drawerOpenX = 160;
inline constexpr int drawerHiddenX = 321;
struct DrawerSnapshot {
    int drawerEdge = drawerHiddenX;
    int drawerFrom = drawerHiddenX;
    uint64_t drawerStartedMs{};
    std::array<sc_drawer_button, 16> buttons{};
    std::array<DrawerItemState, 16> items{};
    int drawerPage = -1;
    bool avatarEnabled = false;
    int avatarScene = -1;
    uint32_t avatarRevision{};
    std::array<sc_mini_app, 8> apps{};
    sc_mini_app_view view{};
    MiniCanvas canvas;
    MiniCanvas faceSceneCanvas;
    uint32_t faceVisibilityEpoch{1};
    bool hasFaceFrame() const { return faceSceneToken && faceSceneCanvas.visible(); }
    uint32_t faceSceneToken{},retainedMainToken{},retainedMainSession{};
    bool faceSceneRecovery{},retainedMain{};
    unsigned count = 0;
    unsigned appCount = 0;
    uint32_t appRevision{};
    uint16_t activeHandle = 0;
    uint32_t mainSession = 0, widgetRevision = 0;
    Locale locale = Locale::ja;
    ScreenKind screen = ScreenKind::face;
    int scroll = 0, pressed = -1, listScroll = 0, listPressed = -1;
    int hour = -1, minute = -1, batteryPercent = -1;
    uint8_t chatState{}, chatMeter{}, chatSpinner{};
    bool opened = false;
    bool appBarVisible = true;
    FaceBarButton pressedBarButton{};
    sc_face_button faceButton{};
    bool faceButtonPressed{};
    bool fullScreen = false;
    bool sameDrawerContent(const DrawerSnapshot& other) const;
};
unsigned drawerRowCount(const DrawerSnapshot& state);
int drawerRowHeight(const DrawerSnapshot& state, unsigned row);
struct DrawerHit {
    bool consumed;
    uint16_t actionId;
    uint32_t event = 0, mainSession = 0;
};
class DrawerModel {
    mutable std::mutex lock_;
    std::mutex sceneWriter_;
    std::chrono::steady_clock::time_point nextScene_{};
    DrawerSnapshot state_;
    sc_face_frame faceInput_{};
    std::unique_ptr<WidgetTree> widgets_;
    std::unique_ptr<thumbnail::Image> thumbnail_;
    struct Password {
        char bytes[65]{};
        uint16_t node{};
        void clear() {
            volatile char* p = bytes;
            for (unsigned i = 0; i < sizeof(bytes); ++i)
                p[i] = 0;
        }
        ~Password() { clear(); }
    };
    std::unique_ptr<Password> password_;
    uint32_t canvasSession_ = 0, nextMain_ = 1;
    int downX_ = 0, downY_ = 0, scrollStart_ = 0;
    enum class Target : uint8_t { face, menu, apps, back, drawer, launcher, content, faceButton };
    Target downTarget_ = Target::face;
    uint32_t downId_ = 0;
    uint32_t nextDrawerToken_ = 1;
    uint32_t nextFaceButton_ = 1;
    int drawerRootScroll_ = 0;
    unsigned drawerSlot(const char* key) const;
    void replaceDrawerButton(unsigned row, const sc_drawer_button& button);
    void activateDrawerRow(unsigned row, DrawerHit& hit);
    bool touching_ = false, dragged_ = false, clockStarted_ = false;
    uint64_t chatConnectAt_{};
    uint64_t now_ = 0, hideAt_ = 0;
    Target target(int x, int y) const;
    int launcherRow(int x,int y) const;
    uint32_t drawerTimeline_{};
    void moveDrawer(bool open);
    void reveal();
    void returnToFace();
    void moved(int x, int y);

  public:
    animation::Timelines timelines;
    uint32_t createModTimeline(int32_t initial, uint32_t scope);
    bool bindAnimation(const sc_timeline_binding& target);
    void applyAnimation(const sc_timeline_binding& target, int32_t value);
    int32_t createWidget(sc_widget& node);
    bool setWidgetText(uint32_t session, uint16_t id, std::string text, uint8_t lineHeight = 0);
    bool setWidgetLabel(const sc_widget& node);
    bool setButtonColor(const sc_widget_button_color& change);
    int32_t addFaceButton(sc_face_button&);
    bool removeFaceButton(uint32_t token);
    bool ownsFaceButton(uint32_t token) const;
    void finishFaceRecovery();
    void publishFaceFrame(const sc_face_frame&, uint32_t visibility);
    int32_t readFaceFrame(sc_face_frame&, uint32_t* visibility = nullptr) const;
    bool setScrollChildTop(const sc_widget_child_top& change);
    bool copyWidgets(uint32_t session, uint32_t revision, WidgetTree& out, uint16_t* changed = nullptr) const;
    bool setThumbnail(uint32_t session, uint16_t id, const thumbnail::Image&);
    bool copyThumbnail(uint32_t session, uint32_t revision, thumbnail::Image&) const;
    bool setWidgetSlider(const sc_widget& node);
    bool trackingMain(uint32_t session) const;
    bool widgetSlider(uint32_t session, uint16_t id) const;
    bool updatePassword(uint32_t session, uint16_t id, const char* value);
    bool takePassword(uint32_t session, uint16_t id, char (&out)[65]);
    bool widgetButton(uint32_t session, uint16_t id) const;
    bool setDrawerButtons(const void *data, size_t size);
    bool addDrawerButton(const void *data, size_t size);
    int32_t addDrawerItem(const void* data, size_t size);
    bool setDrawerButtonState(const sc_drawer_toggle& update);
    bool readDrawerSelection(sc_drawer_selection& result) const;
    bool removeDrawerButton(std::string_view key);
    void enableAvatar3d();
    void openDrawer();
    void closeDrawer();
    void tick(uint64_t monotonicMs);
    Locale locale() const { std::lock_guard guard(lock_); return state_.locale; }
    void setLocale(Locale locale) { std::lock_guard guard(lock_); state_.locale=locale; }
    void setChatStatus(uint32_t state, uint32_t inputLevel);
    void setStatus(int hour, int minute, int batteryPercent);
    int batteryPercent() const;
    bool registerMiniApp(const void *data, size_t size);
    bool unregisterMiniApp(std::string_view id);
    bool setMiniAppView(const void *data, size_t size);
    bool setMiniAppCanvas(const void *data, size_t size);
    bool setMiniAppSprite(const void *data, size_t size);
    struct CanvasCallback { MiniCanvas canvas; uint32_t session{}; uint16_t handle{}; };
    bool beginCanvasCallback(uint16_t handle, CanvasCallback &callback) const;
    bool isCurrent(const CanvasCallback &callback) const;
    bool updateCallbackCanvas(CanvasCallback &callback, bool sprite, const void *data, size_t size);
    void openMiniAppLauncher();
    bool setMain(sc_mini_app_view& view);
    bool setMain(sc_mini_app_view& view, uint16_t app);
    bool setMainText(const sc_mini_app_view& view);
    void closeMain(uint32_t session);
    uint32_t currentMain() const;
    uint32_t widgetRevision(uint32_t session) const;
    bool disableButton(uint32_t session, uint16_t id);
    bool setMainCanvas(uint32_t session, bool sprite, const void* data, size_t size);
    int32_t setMainScene3D(uint32_t session,const void* data,size_t size);
    int32_t retainedCaps(sc_scene3d_caps&) const;
    int32_t openRetainedRole(sc_scene3d_scope&);
    bool ownsRetainedRole(uint32_t role,uint32_t token) const;
    int32_t closeRetainedRole(const sc_scene3d_scope&);
    int32_t setRetainedScene(const sc_scene3d_v2_frame&,const scene3d::RetainedMesh&,const sc_scene3d_pose* = nullptr, const uint8_t* = nullptr, unsigned = 0, uint32_t sampleEpoch = 0);
    uint16_t exitMiniApp();
    uint16_t activeMiniApp() const;
    void reset();
    DrawerSnapshot snapshot() const;
    // Compare with the displayed snapshot before replacing it.
    DrawerUpdate snapshot(DrawerSnapshot& shown) const;
    DrawerHit touchBegin(int x, int y);
    void touchMove(int x, int y);
    DrawerHit touchEnd(int x, int y);
};
void drawDrawerBase(Surface, const DrawerSnapshot&);
void drawDrawerOverlay(Surface, const DrawerSnapshot&, bool showHeading = true);
void drawDrawer(Surface surface, const DrawerSnapshot &state);
void drawDrawer(Surface surface, const DrawerSnapshot& state, uint16_t background);
} // namespace stackchan::expression
