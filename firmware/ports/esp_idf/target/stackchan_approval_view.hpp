#pragma once
#include "../../../core/conversation/approval_queue.hpp"
#include "../../../core/conversation/approval_text.hpp"
#include "stackchan/drawer_model.hpp"
#include <cstring>

namespace stackchan::usb {
class ApprovalView {
    expression::DrawerModel* drawer_{};
    uint32_t session_{}, revision_{}, widgets_{};
    uint16_t decline_{}, detail_{}, approve_{};
    std::string id_;
    unsigned page_{}, pages_{};
    bool details_{}, dirty_{};

    uint16_t node(uint16_t kind, sc_widget_rect bounds, uint16_t color, uint16_t parent = 0,
                  const char* icon = "") {
        sc_widget n{};
        n.session = session_;
        n.parent = parent;
        n.kind = kind;
        n.bounds = bounds;
        n.color = color;
        std::strncpy(n.text, icon, sizeof(n.text) - 1);
        n.component = sc_component(kind);
        sui_request request{SUI_VERSION, SUI_CREATE, 0, n};
        return drawer_->applyUI(request) == SC_OK ? request.node.id : 0;
    }
    bool label(uint16_t kind, sc_widget_rect bounds, const std::string& text, uint16_t color = 0xffff,
               uint16_t parent = 0) {
        auto id = node(kind, bounds, color, parent);
        return id && drawer_->setWidgetText(session_, id, text, kind == SC_WIDGET_PARAGRAPH ? 12 : 0);
    }
    uint16_t button(int16_t x, int16_t width, uint16_t color, const char* icon, const char* caption,
                    bool enabled) {
        auto id = node(SC_WIDGET_ACTION_BUTTON, {x, 192, width, 44}, enabled ? color : 0x632d, 0, icon);
        return id && (enabled || drawer_->disableButton(session_, id)) &&
                       label(SC_WIDGET_LEFT_TEXT, {42, 0, int16_t(width - 50), 44}, caption, 0xffff, id)
                   ? id : 0;
    }
  public:
    explicit ApprovalView(expression::DrawerModel* drawer) : drawer_(drawer) {}
    uint32_t session() const { return session_; }
    uint32_t widgets() const { return widgets_; }
    uint32_t revision() const { return revision_; }
    void close() {
        if (session_)
            drawer_->closeMain(session_);
        session_ = revision_ = widgets_ = 0;
        id_.clear();
        dirty_ = details_ = false;
        page_ = 0;
    }
    void update(conversation::ApprovalQueue& queue) {
        const auto* entry = queue.active();
        if (!entry || !drawer_) {
            close();
            return;
        }
        if (!dirty_ && revision_ == queue.revision() && session_ && drawer_->currentMain() == session_)
            return;
        if (id_ != entry->request.id) {
            id_ = entry->request.id;
            details_ = false;
            page_ = 0;
        }
        sc_mini_app_view main{};
        drawer_->closeDrawer();
        if (!drawer_->setMain(main)) {
            close();
            return;
        }
        session_ = main.handle;
        revision_ = queue.revision();
        dirty_ = false;
        const auto& request = entry->request;
        constexpr std::string_view truncationNotice = "\n\n（末尾は省略されています）";
        auto page = conversation::approvalPage(request.detail, request.truncated, page_, truncationNotice);
        pages_ = page.count;
        if (page_ >= pages_) {
            page_ = pages_ - 1;
            page = conversation::approvalPage(request.detail, request.truncated, page_, truncationNotice);
        }
        using conversation::ApprovalDecision;
        bool enabled = !entry->suspended && entry->decision == ApprovalDecision::undecided;
        std::string status;
        if (entry->suspended)
            status = "再接続を待っています";
        else if (!enabled)
            status = entry->decision == ApprovalDecision::approve ? "OKを送信中…" : "NGを送信中…";
        else if (details_)
            status = "詳細 " + std::to_string(page_ + 1) + "/" + std::to_string(pages_);
        else
            status = request.fileChange ? "ファイル変更の承認要求" : "コマンド実行の承認要求";
        if (!node(SC_WIDGET_SCREEN_BACKGROUND, {0, 0, 320, 240}, 0x1082) ||
            !node(SC_WIDGET_CONTAINER, {0, 0, 320, 40}, 0x2125) ||
            !label(SC_WIDGET_LEFT_TEXT, {12, 0, 296, 40}, conversation::approvalTitle(request.title)) ||
            !label(SC_WIDGET_PARAGRAPH, {14, 52, 292, 116}, details_ ? page.text : request.summary) ||
            !label(SC_WIDGET_LEFT_TEXT, {12, 172, 296, 16}, status, entry->suspended ? 0xbe19 : 0xffff)) {
            close();
            return;
        }
        decline_ = button(8, 92, 0xeb0c, "close", "NG", enabled);
        detail_ = button(106, 108, details_ ? 0x45fd : 0x2125, "apps",
                         !details_ ? "詳細" : page_ + 1 < pages_ ? "次へ" : "要約", enabled);
        approve_ = button(220, 92, 0x464f, "play", "OK", enabled);
        if (!decline_ || !detail_ || !approve_)
            close();
        else
            widgets_ = drawer_->widgetRevision(session_);
    }
    bool tap(conversation::ApprovalQueue& queue, uint32_t session, uint32_t event) {
        if (!session || session != session_ || event <= SC_WIDGET_TAP_BASE || event > SC_WIDGET_TAP_END)
            return false;
        auto* entry = queue.active();
        if (!entry || revision_ != queue.revision() || session != drawer_->currentMain() ||
            entry->suspended || entry->decision != conversation::ApprovalDecision::undecided)
            return true;
        auto id = event - SC_WIDGET_TAP_BASE;
        if (id == detail_) {
            if (!details_)
                details_ = true;
            else if (++page_ >= pages_) {
                details_ = false;
                page_ = 0;
            }
            dirty_ = true;
        } else if (id == approve_ || id == decline_)
            dirty_ = queue.decide(revision_, id == approve_ ? conversation::ApprovalDecision::approve
                                                            : conversation::ApprovalDecision::decline);
        return true;
    }
};
} // namespace stackchan::usb
