// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_side_panel_coordinator.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/agents/agent_buttons_container_interface.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_controller.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/tabs/public/tab_interface.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/style/typography.h"
#include "ui/views/vector_icons.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {

namespace {

constexpr int kHeaderIconSizeDip = 16;
constexpr int kHeaderButtonIconSizeDip = 16;
constexpr int kHeaderButtonMinSizeDip = 28;
constexpr int kHeaderPaddingHorizontalDip = 12;
constexpr int kHeaderPaddingVerticalDip = 6;
constexpr int kHeaderItemSpacingDip = 8;

std::unique_ptr<views::ImageButton> CreateHeaderButton(
    base::RepeatingClosure callback,
    const gfx::VectorIcon& icon,
    int tooltip_id) {
  auto button = views::CreateVectorImageButtonWithNativeTheme(
      std::move(callback), icon, kHeaderButtonIconSizeDip,
      kColorSidePanelHeaderButtonIcon, kColorSidePanelHeaderButtonIconDisabled);
  button->SetImageHorizontalAlignment(views::ImageButton::ALIGN_CENTER);
  views::InstallCircleHighlightPathGenerator(button.get());
  button->SetMinimumImageSize(
      gfx::Size(kHeaderButtonMinSizeDip, kHeaderButtonMinSizeDip));
  const std::u16string label = l10n_util::GetStringUTF16(tooltip_id);
  button->SetTooltipText(label);
  button->SetAccessibleName(label);
  return button;
}

}  // namespace

// `views::WebView` subclass that serves as `content::WebContentsDelegate` for a
// docked `AgentPaneManager` pane. Routes external links and `window.open()`
// popups to the hosting browser window while keeping the pane docked, supports
// file pickers, media access, and keyboard shortcuts, and explicitly clears its
// delegate and hides the `WebContents` on detach or swap.
//
// A pane hosted in a `pwc::PrivilegedWebContents` keeps that object as its
// `content::WebContentsDelegate`, since it enforces the pane's isolation there.
// This view is its embedder delegate instead, and doesn't support media access.
class AgentPaneWebView : public views::WebView,
                         public pwc::PrivilegedWebContents::EmbedderDelegate {
  METADATA_HEADER(AgentPaneWebView, views::WebView)

 public:
  AgentPaneWebView(BrowserWindowInterface& browser, AgentService& agent_service)
      : views::WebView(browser.GetProfile()),
        browser_(browser),
        agent_service_(agent_service) {}
  AgentPaneWebView(const AgentPaneWebView&) = delete;
  AgentPaneWebView& operator=(const AgentPaneWebView&) = delete;

  ~AgentPaneWebView() override { ClearPaneWebContents(); }

  void SetPaneWebContents(content::WebContents* wc,
                          const extensions::ExtensionId& agent_id) {
    if (web_contents() != wc) {
      if (content::WebContents* old_wc = web_contents()) {
        DetachDelegate(old_wc);
        old_wc->WasHidden();
      }
      const bool was_hidden =
          wc && wc->GetVisibility() == content::Visibility::HIDDEN;
      agent_id_ = agent_id;
      SetWebContents(wc);
      if (wc) {
        AttachDelegate(wc);
        if (GetWidget()) {
          wc->WasShown();
          if (was_hidden && HasFocus() && web_contents() == wc) {
            // `SetWebContents()` runs `OnFocus()` before `WasShown()`, and
            // `FocusManager` ignores a repeat `RequestFocus()` on this view.
            OnFocus();
          }
        }
      }
    } else {
      agent_id_ = agent_id;
    }
  }

  void ClearPaneWebContents() {
    if (content::WebContents* old_wc = web_contents()) {
      DetachDelegate(old_wc);
      old_wc->WasHidden();
      // Clear focus before `SetWebContents(nullptr)` switches focus behavior to
      // `NEVER` and runs `AdvanceFocus(false)`, which would push focus out of
      // `SidePanel` before `SidePanelCoordinator::Close()` checks whether the
      // panel held focus. `ClearFocus()` preserves the stored focus view.
      if (HasFocus()) {
        if (views::Widget* widget = GetWidget();
            widget && !widget->IsClosed()) {
          if (views::FocusManager* focus_manager = GetFocusManager()) {
            if (widget->IsActive()) {
              focus_manager->ClearFocus();
            } else {
              // Avoid `ClearNativeFocus()` (which calls `::SetFocus()` on
              // Windows) when clearing a view focused without activation.
              focus_manager->SetFocusedView(nullptr);
            }
          }
        }
      }
      SetWebContents(nullptr);
    }
    agent_id_.clear();
  }

  // views::View:
  void AddedToWidget() override {
    views::WebView::AddedToWidget();
    if (web_contents() && !web_contents()->IsBeingDestroyed()) {
      web_contents()->WasShown();
    }
  }

  void RemovedFromWidget() override {
    if (web_contents() && !web_contents()->IsBeingDestroyed()) {
      web_contents()->WasHidden();
    }
    views::WebView::RemovedFromWidget();
  }

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    if (!source || source != web_contents()) {
      return nullptr;
    }

    const Agent* agent = agent_service_->GetAgent(agent_id_);
    const bool is_allowed_agent_url =
        agent && AgentPaneManager::IsUrlAllowedForAgent(*agent, params.url);
    if (params.disposition == ui::mojom::WindowOpenDisposition::kCurrentTab &&
        is_allowed_agent_url) {
      content::NavigationController::LoadURLParams load_params(params);
      base::WeakPtr<content::NavigationHandle> handle =
          source->GetController().LoadURLWithParams(load_params);
      if (navigation_handle_callback && handle) {
        std::move(navigation_handle_callback).Run(*handle);
      }
      return source;
    }

    if (!params.url.is_valid() ||
        (!params.url.SchemeIsHTTPOrHTTPS() && !is_allowed_agent_url)) {
      return nullptr;
    }

    return OpenOutsidePane(params, std::move(navigation_handle_callback));
  }

  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override {
    auto reject = [&]() -> content::WebContents* {
      if (was_blocked) {
        *was_blocked = true;
      }
      return nullptr;
    };

    if (!user_gesture || !source || source != web_contents() || !new_contents ||
        source->GetVisibility() == content::Visibility::HIDDEN ||
        disposition == ui::mojom::WindowOpenDisposition::kNewPictureInPicture) {
      return reject();
    }

    const Agent* agent = agent_service_->GetAgent(agent_id_);
    const bool url_allowed =
        target_url.is_empty() || target_url.IsAboutBlank() ||
        target_url.SchemeIsHTTPOrHTTPS() ||
        (agent && AgentPaneManager::IsUrlAllowedForAgent(*agent, target_url));
    if (!url_allowed) {
      return reject();
    }

    content::WebContents* active_contents = GetActiveTabWebContents();
    if (!active_contents || !active_contents->GetDelegate()) {
      return reject();
    }
    return active_contents->GetDelegate()->AddNewContents(
        active_contents, std::move(new_contents), target_url, disposition,
        window_features, user_gesture, was_blocked);
  }

  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                     params);
  }

  void EnumerateDirectory(content::WebContents* web_contents,
                          scoped_refptr<content::FileSelectListener> listener,
                          const base::FilePath& path) override {
    FileSelectHelper::EnumerateDirectory(web_contents, std::move(listener),
                                         path);
  }

  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override {
    if (IsShowingPrivilegedWebContents()) {
      EmbedderDelegate::RequestMediaAccessPermission(web_contents, request,
                                                     std::move(callback));
      return;
    }
    MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
        web_contents, request, std::move(callback), /*extension=*/nullptr);
  }

  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override {
    if (IsShowingPrivilegedWebContents()) {
      return EmbedderDelegate::CheckMediaAccessPermission(
          render_frame_host, security_origin, type);
    }
    return MediaCaptureDevicesDispatcher::GetInstance()
        ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
  }

  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override {
    if (content::WebContents* active_contents = GetActiveTabWebContents()) {
      if (content::WebContentsDelegate* tab_delegate =
              active_contents->GetDelegate()) {
        return tab_delegate->PreHandleKeyboardEvent(source, event);
      }
    }
    return views::WebView::PreHandleKeyboardEvent(source, event);
  }

  bool HandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override {
    if (content::WebContents* active_contents = GetActiveTabWebContents()) {
      if (content::WebContentsDelegate* tab_delegate =
              active_contents->GetDelegate()) {
        return tab_delegate->HandleKeyboardEvent(source, event);
      }
    }
    return views::WebView::HandleKeyboardEvent(source, event);
  }

  bool TakeFocus(content::WebContents* source, bool reverse) override {
    if (views::FocusManager* focus_manager = GetFocusManager()) {
      focus_manager->AdvanceFocus(reverse);
      return true;
    }
    return false;
  }

  // pwc::PrivilegedWebContents::EmbedderDelegate:
  // TODO(crbug.com/593046030): Override CanDragEnter() to allow dropping files,
  // which a `PrivilegedWebContents` refuses by default.
  //
  // Unlike other panes, a `PrivilegedWebContents` never creates related
  // windows, so its popups and new-tab links arrive here instead of at
  // `AddNewContents()`. They open without an opener.
  bool HandleWindowCreation(content::RenderFrameHost* opener,
                            const GURL& target_url,
                            ui::mojom::WindowOpenDisposition disposition,
                            const blink::mojom::WindowFeatures& features,
                            bool user_gesture,
                            const url::Origin& initiator_origin) override {
    if (!opener || !user_gesture || !target_url.is_valid() ||
        !target_url.SchemeIsHTTPOrHTTPS() || !web_contents() ||
        web_contents()->GetVisibility() == content::Visibility::HIDDEN) {
      return false;
    }
    OpenOutsidePane(
        pwc::PrivilegedWebContents::CreateUnrelatedWindowParams(
            *opener, target_url, disposition, user_gesture, initiator_origin),
        /*navigation_handle_callback=*/{});
    return true;
  }

 private:
  bool IsShowingPrivilegedWebContents() const {
    return pwc::PrivilegedWebContents::FromWebContents(web_contents()) !=
           nullptr;
  }

  void AttachDelegate(content::WebContents* wc) {
    if (auto* pwc = pwc::PrivilegedWebContents::FromWebContents(wc)) {
      pwc->SetEmbedderDelegate(this);
    } else {
      wc->SetDelegate(this);
    }
  }

  void DetachDelegate(content::WebContents* wc) {
    if (auto* pwc = pwc::PrivilegedWebContents::FromWebContents(wc)) {
      if (pwc->embedder_delegate() == this) {
        pwc->SetEmbedderDelegate(nullptr);
      }
    } else if (wc->GetDelegate() == this) {
      wc->SetDelegate(nullptr);
    }
  }

  // Opens `params` in a new tab or window of `browser_`, never in the pane.
  content::WebContents* OpenOutsidePane(
      content::OpenURLParams params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) {
    params.frame_tree_node_id = content::FrameTreeNodeId();
    switch (params.disposition) {
      case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      case ui::mojom::WindowOpenDisposition::kNewPopup:
      case ui::mojom::WindowOpenDisposition::kNewWindow:
        break;
      default:
        params.disposition =
            ui::mojom::WindowOpenDisposition::kNewForegroundTab;
        break;
    }

    if (content::WebContents* active_contents = GetActiveTabWebContents()) {
      if (content::WebContentsDelegate* tab_delegate =
              active_contents->GetDelegate()) {
        return tab_delegate->OpenURLFromTab(
            active_contents, params, std::move(navigation_handle_callback));
      }
    }
    return browser_->OpenURL(params, std::move(navigation_handle_callback));
  }

  content::WebContents* GetActiveTabWebContents() const {
    if (browser_->IsDeleteScheduled()) {
      return nullptr;
    }
    tabs::TabInterface* active_tab = browser_->GetActiveTabInterface();
    return active_tab ? active_tab->GetContents() : nullptr;
  }

  const raw_ref<BrowserWindowInterface> browser_;
  const raw_ref<AgentService> agent_service_;
  extensions::ExtensionId agent_id_;
};

BEGIN_METADATA(AgentPaneWebView)
END_METADATA

// View hosted inside `SidePanelEntryId::kAgentPane`. Renders a lightweight
// header (agent icon, agent title, pop-out PiP button, open-in-tab button,
// close button) above an `AgentPaneWebView` displaying the active tab's bound
// pane `WebContents`.
class AgentSidePanelView : public views::View {
  METADATA_HEADER(AgentSidePanelView, views::View)

 public:
  AgentSidePanelView(BrowserWindowInterface& browser,
                     AgentService& agent_service,
                     base::RepeatingClosure on_open_in_pip,
                     base::RepeatingClosure on_open_in_tab,
                     base::RepeatingClosure on_close,
                     base::OnceClosure on_destroyed)
      : on_open_in_pip_(std::move(on_open_in_pip)),
        on_open_in_tab_(std::move(on_open_in_tab)),
        on_close_(std::move(on_close)),
        on_destroyed_(std::move(on_destroyed)) {
    SetLayoutManager(std::make_unique<views::FlexLayout>())
        ->SetOrientation(views::LayoutOrientation::kVertical);

    auto* header = AddChildView(std::make_unique<views::View>());
    auto* header_layout =
        header->SetLayoutManager(std::make_unique<views::FlexLayout>());
    header_layout->SetOrientation(views::LayoutOrientation::kHorizontal);
    header_layout->SetCrossAxisAlignment(views::LayoutAlignment::kCenter);
    header_layout->SetInteriorMargin(gfx::Insets::VH(
        kHeaderPaddingVerticalDip, kHeaderPaddingHorizontalDip));
    header_layout->SetDefault(
        views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, kHeaderItemSpacingDip));

    icon_view_ = header->AddChildView(std::make_unique<views::ImageView>());
    icon_view_->SetImageSize(gfx::Size(kHeaderIconSizeDip, kHeaderIconSizeDip));

    title_label_ = header->AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENTS_SIDE_PANEL_TITLE),
        views::style::CONTEXT_DIALOG_TITLE, views::style::STYLE_HEADLINE_5));
    title_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_label_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::LayoutOrientation::kHorizontal,
                                 views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded));

    if (base::FeatureList::IsEnabled(features::kAgentsSharedTabsIndicator)) {
      shared_tabs_chip_ =
          header->AddChildView(std::make_unique<AgentSharedTabsChip>());
    }

    open_in_pip_button_ = header->AddChildView(CreateHeaderButton(
        base::BindRepeating(&AgentSidePanelView::HandleOpenInPip,
                            base::Unretained(this)),
        vector_icons::kPictureInPictureIcon,
        IDS_AGENTS_SIDE_PANEL_OPEN_IN_PIP));
    open_in_pip_button_->SetProperty(
        views::kElementIdentifierKey,
        AgentSidePanelCoordinator::kOpenInPipButtonElementId);
    open_in_tab_button_ = header->AddChildView(CreateHeaderButton(
        base::BindRepeating(&AgentSidePanelView::HandleOpenInTab,
                            base::Unretained(this)),
        kOpenInNewIcon, IDS_AGENTS_SIDE_PANEL_OPEN_IN_TAB));

    close_button_ = header->AddChildView(
        CreateHeaderButton(base::BindRepeating(&AgentSidePanelView::HandleClose,
                                               base::Unretained(this)),
                           views::kCloseIcon, IDS_AGENTS_SIDE_PANEL_CLOSE));
    close_button_->SetProperty(views::kMarginsKey, gfx::Insets());

    web_view_ = AddChildView(
        std::make_unique<AgentPaneWebView>(browser, agent_service));
    web_view_->SetProperty(
        views::kFlexBehaviorKey,
        views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToZero,
                                 views::MaximumFlexSizeRule::kUnbounded)
            .WithWeight(1));
  }

  AgentSidePanelView(const AgentSidePanelView&) = delete;
  AgentSidePanelView& operator=(const AgentSidePanelView&) = delete;

  ~AgentSidePanelView() override {
    ClearWebContents();
    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

  void SetWebContents(content::WebContents* web_contents,
                      const extensions::ExtensionId& agent_id) {
    web_view_->SetPaneWebContents(web_contents, agent_id);
  }

  void ClearWebContents() {
    if (web_view_) {
      web_view_->ClearPaneWebContents();
    }
  }

  content::WebContents* GetWebContents() const {
    return web_view_ ? web_view_->web_contents() : nullptr;
  }

  void UpdateHeader(const ui::ImageModel& icon, const std::u16string& title) {
    icon_view_->SetImage(icon);
    title_label_->SetText(
        title.empty() ? l10n_util::GetStringUTF16(IDS_AGENTS_SIDE_PANEL_TITLE)
                      : title);
  }

  AgentSharedTabsChip* shared_tabs_chip() { return shared_tabs_chip_; }
  views::View* web_view() { return web_view_.get(); }

  void RequestFocus() override {
    if (web_view_) {
      web_view_->RequestFocus();
    }
  }

  void StoreFocus() {
    if (views::FocusManager* focus_manager = GetFocusManager();
        focus_manager && web_view_) {
      focus_manager->SetStoredFocusView(web_view_);
    }
  }

  void ClearCallbacks() {
    on_open_in_pip_.Reset();
    on_open_in_tab_.Reset();
    on_close_.Reset();
    on_destroyed_.Reset();
  }

 private:
  void HandleOpenInPip() {
    if (on_open_in_pip_) {
      on_open_in_pip_.Run();
    }
  }

  void HandleOpenInTab() {
    if (on_open_in_tab_) {
      on_open_in_tab_.Run();
    }
  }

  void HandleClose() {
    if (on_close_) {
      on_close_.Run();
    }
  }

  base::RepeatingClosure on_open_in_pip_;
  base::RepeatingClosure on_open_in_tab_;
  base::RepeatingClosure on_close_;
  base::OnceClosure on_destroyed_;

  raw_ptr<views::ImageView> icon_view_ = nullptr;
  raw_ptr<views::Label> title_label_ = nullptr;
  raw_ptr<AgentSharedTabsChip> shared_tabs_chip_ = nullptr;
  raw_ptr<views::ImageButton> open_in_pip_button_ = nullptr;
  raw_ptr<views::ImageButton> open_in_tab_button_ = nullptr;
  raw_ptr<views::ImageButton> close_button_ = nullptr;
  raw_ptr<AgentPaneWebView> web_view_ = nullptr;
};

BEGIN_METADATA(AgentSidePanelView)
END_METADATA

DEFINE_USER_DATA(AgentSidePanelCoordinator);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(AgentSidePanelCoordinator,
                                      kOpenInPipButtonElementId);

// Separate `AgentPaneHost` object owned by `AgentSidePanelCoordinator` so both
// `AgentPaneHost` and `AgentSidePanelCoordinator` can register in the window's
// `UnownedUserDataHost` without violating `SingleUnownedUserDataInHierarchy`.
class AgentSidePanelCoordinator::PaneHost final : public AgentPaneHost {
 public:
  PaneHost(ui::UnownedUserDataHost& host,
           AgentSidePanelCoordinator& coordinator)
      : AgentPaneHost(host), coordinator_(coordinator) {}
  PaneHost(const PaneHost&) = delete;
  PaneHost& operator=(const PaneHost&) = delete;
  ~PaneHost() override = default;

  // AgentPaneHost:
  void DetachPaneWebContents(content::WebContents* web_contents) override {
    coordinator_->DetachPaneWebContents(web_contents);
  }
  void SyncSidePanelToActiveTab(
      AgentPaneFocusBehavior focus_behavior) override {
    coordinator_->SyncSidePanelToActiveTab(focus_behavior);
  }
  bool IsDisplayingPane(std::string_view pane_id) const override {
    return coordinator_->IsDisplayingPane(pane_id);
  }
  bool IsPaneShadowed(std::string_view pane_id) const override {
    return coordinator_->IsPaneShadowed(pane_id);
  }

 private:
  const raw_ref<AgentSidePanelCoordinator> coordinator_;
};

// static
AgentSidePanelCoordinator* AgentSidePanelCoordinator::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

AgentSidePanelCoordinator::AgentSidePanelCoordinator(
    BrowserWindowInterface& browser,
    AgentService& agent_service)
    : browser_(browser),
      agent_service_(agent_service),
      pane_manager_(agent_service.GetPaneManager()),
      scoped_unowned_user_data_(browser.GetUnownedUserDataHost(), *this),
      pane_host_(
          std::make_unique<PaneHost>(browser.GetUnownedUserDataHost(), *this)) {
  CHECK(pane_manager_);

  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntryId::kAgentPane),
      base::BindRepeating(&AgentSidePanelCoordinator::CreateSidePanelView,
                          base::Unretained(this)),
      /*default_content_width_callback=*/base::NullCallback());
  entry->set_should_show_ephemerally_in_toolbar(false);
  entry->set_should_show_header(false);
  SidePanelEntry* raw_entry = entry.get();
  if (SidePanelRegistry* registry = SidePanelRegistry::From(&browser_.get())) {
    if (registry->Register(std::move(entry))) {
      side_panel_entry_observation_.Observe(raw_entry);
    }
  }

  agent_service_observation_.Observe(&agent_service_.get());
  browser_->GetTabStripModel()->AddObserver(this);
}

AgentSidePanelCoordinator::~AgentSidePanelCoordinator() {
  pane_host_.reset();
  browser_->GetTabStripModel()->RemoveObserver(this);
  agent_service_observation_.Reset();
  ClearToolbarActiveAgent();
  is_hiding_ = false;
  pending_user_close_pane_id_.reset();
  shadowed_pane_ids_.clear();
  displayed_web_contents_ = nullptr;
  displayed_pane_.reset();
  shared_tabs_controller_.reset();
  ClearPendingTabStoredFocus();

  if (view_) {
    view_->ClearWebContents();
    view_->ClearCallbacks();
    view_ = nullptr;
  }

  if (side_panel_entry_observation_.IsObserving()) {
    SidePanelEntry* entry = side_panel_entry_observation_.GetSource();
    side_panel_entry_observation_.Reset();
    entry->ClearCachedView();
  }
}

content::WebContents*
AgentSidePanelCoordinator::GetDisplayedWebContentsForTesting() const {
  return view_ ? view_->GetWebContents() : nullptr;
}

AgentSharedTabsChip* AgentSidePanelCoordinator::GetSharedTabsChipForTesting()
    const {
  return view_ ? view_->shared_tabs_chip() : nullptr;
}

AgentSharedTabsController*
AgentSidePanelCoordinator::GetSharedTabsControllerForTesting() const {
  return shared_tabs_controller_.get();
}

void AgentSidePanelCoordinator::TriggerOpenInTabForTesting() {
  OnOpenInTabClicked();
}

void AgentSidePanelCoordinator::TriggerCloseForTesting() {
  OnCloseClicked();
}

void AgentSidePanelCoordinator::DetachPaneWebContents(
    content::WebContents* web_contents) {
  if (view_ && view_->GetWebContents() == web_contents) {
    ClearDisplayedPaneView();
  }
  if (displayed_web_contents_ == web_contents) {
    if (displayed_pane_.has_value()) {
      shadowed_pane_ids_.erase(displayed_pane_->pane_id);
      if (pending_user_close_pane_id_ == displayed_pane_->pane_id) {
        pending_user_close_pane_id_.reset();
      }
    }
    displayed_web_contents_ = nullptr;
    displayed_pane_.reset();
    ClearToolbarActiveAgent();
  }
}

void AgentSidePanelCoordinator::ClearDisplayedPaneView() {
  ClearPendingTabStoredFocus();
  if (shared_tabs_controller_) {
    shared_tabs_controller_->SetPane({}, std::nullopt);
    shared_tabs_controller_->CloseBubble();
  }
  if (view_) {
    view_->ClearWebContents();
  }
}

void AgentSidePanelCoordinator::StoreFocusForActiveTab() {
  ClearPendingTabStoredFocus();
  CHECK(view_);
  view_->StoreFocus();

  tabs::TabInterface* active_tab = browser_->GetActiveTabInterface();
  content::WebContents* active_tab_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  views::Widget* widget = view_->GetWidget();
  views::Widget* top_level_widget =
      widget ? widget->GetTopLevelWidget() : nullptr;
  if (!active_tab_contents || !top_level_widget ||
      top_level_widget->IsActive()) {
    return;
  }
  // Mirror deferred focus onto the active tab's focus helper so
  // `BrowserView::OnWidgetActivationChanged()` does not override `web_view()`
  // with the tab or omnibox when `restore_focus_on_activation_` is armed.
  if (auto* focus_helper = ChromeWebContentsViewFocusHelper::FromWebContents(
          active_tab_contents)) {
    focus_helper->SetStoredFocusView(view_->web_view());
    pending_tab_focus_contents_ = active_tab_contents->GetWeakPtr();
    pending_tab_focus_widget_observation_.Observe(top_level_widget);
  }
}

void AgentSidePanelCoordinator::ClearPendingTabStoredFocus() {
  pending_tab_focus_widget_observation_.Reset();
  base::WeakPtr<content::WebContents> contents =
      std::exchange(pending_tab_focus_contents_, nullptr);
  if (!contents || !view_) {
    return;
  }
  if (auto* focus_helper =
          ChromeWebContentsViewFocusHelper::FromWebContents(contents.get())) {
    focus_helper->ResetStoredFocusIfMatching(view_->web_view());
  }
}

void AgentSidePanelCoordinator::SyncSidePanelToActiveTab(
    AgentPaneFocusBehavior focus_behavior) {
  if (browser_->IsDeleteScheduled() ||
      browser_->GetTabStripModel()->closing_all()) {
    is_hiding_ = false;
    pending_user_close_pane_id_.reset();
    shadowed_pane_ids_.clear();
    displayed_web_contents_ = nullptr;
    displayed_pane_.reset();
    ClearDisplayedPaneView();
    return;
  }

  base::EraseIf(shadowed_pane_ids_, [&](const std::string& pane_id) {
    std::optional<AgentPaneInfo> info = pane_manager_->GetPane(pane_id);
    return !info || info->mode != AgentPaneMode::kCobrowse;
  });

  SidePanelUI* side_panel_ui = SidePanelUI::From(&browser_.get());
  if (!side_panel_ui) {
    return;
  }

  tabs::TabInterface* active_tab = browser_->GetActiveTabInterface();
  std::optional<AgentPaneInfo> bound_pane;
  if (active_tab) {
    bound_pane = pane_manager_->GetBoundPaneForTab(active_tab->GetHandle());
  }

  // If a user-initiated animated close is in progress:
  // - Switching away (to another bound pane or an unbound tab) or replacing the
  //   active tab's binding must still close the pane the user closed, then sync
  //   to the current active tab.
  // - Re-syncing while the same closing pane is still active lets the close
  //   animation complete rather than resurrecting it.
  if (pending_user_close_pane_id_.has_value()) {
    if (bound_pane && bound_pane->pane_id == *pending_user_close_pane_id_) {
      return;
    }
    std::string closing_pane_id = std::move(*pending_user_close_pane_id_);
    pending_user_close_pane_id_.reset();
    if (pane_manager_->ClosePaneFromUserAction(closing_pane_id)) {
      // `ClosePaneInternal()` re-syncs with `kPreserve` (and skips syncing if
      // the closing pane already left this window), so re-run to apply the
      // caller's `focus_behavior` and handle any teardown that happened during
      // the close.
      SyncSidePanelToActiveTab(focus_behavior);
      return;
    }
  }

  content::WebContents* desired_wc = nullptr;
  if (bound_pane && bound_pane->mode == AgentPaneMode::kCobrowse &&
      bound_pane->window_id == browser_->GetSessionID()) {
    desired_wc = pane_manager_->GetWebContents(bound_pane->pane_id);
  }

  const SidePanelEntryKey key(SidePanelEntryId::kAgentPane);
  if (desired_wc) {
    const bool was_showing = side_panel_ui->IsSidePanelEntryShowing(key);
    const bool was_hiding = is_hiding_;
    const bool should_focus = focus_behavior == AgentPaneFocusBehavior::kFocus;
    ui::BaseWindow* base_window = browser_->GetWindow();
    const bool is_window_active = base_window && base_window->IsActive();
    displayed_pane_ = std::move(bound_pane);
    displayed_web_contents_ = desired_wc;
    shadowed_pane_ids_.erase(displayed_pane_->pane_id);
    if (view_) {
      UpdateHeaderForPane(*displayed_pane_);
      view_->SetWebContents(desired_wc, displayed_pane_->agent_id);
    }
    if (!was_showing || was_hiding) {
      SidePanelUI::ShowOptions show_options(SidePanelOpenTrigger::kExtension);
      // Avoid calling `RequestFocus()` on an inactive window, which calls
      // `Widget::Activate()` (including on macOS when the app is active) and
      // raises background windows without a user gesture.
      show_options.focus_on_show = should_focus && is_window_active;
      side_panel_ui->Show(SidePanelEntryId::kAgentPane, show_options);
    }
    if (should_focus && view_ && side_panel_ui->IsSidePanelEntryShowing(key) &&
        !is_hiding_) {
      if (!is_window_active) {
        StoreFocusForActiveTab();
      } else if (was_showing && !was_hiding) {
        // `Show()` is not called when `kAgentPane` stays active in place.
        view_->RequestFocus();
      }
    }
    UpdateToolbarActiveAgent(displayed_pane_->agent_id);
    return;
  }

  displayed_pane_.reset();
  displayed_web_contents_ = nullptr;
  ClearDisplayedPaneView();
  ClearToolbarActiveAgent();

  if (side_panel_ui->IsSidePanelEntryShowing(key)) {
    base::AutoReset<bool> closing_guard(&is_closing_programmatically_, true);
    side_panel_ui->Close(SidePanelEntryHideReason::kBackgrounded,
                         /*suppress_animations=*/true);
  } else {
    side_panel_ui->ResetLoadingEntry(key);
  }
}

void AgentSidePanelCoordinator::OnAgentsChanged() {
  if (displayed_pane_.has_value()) {
    UpdateHeaderForPane(*displayed_pane_);
  }
}

bool AgentSidePanelCoordinator::IsDisplayingPane(
    std::string_view pane_id) const {
  if (is_hiding_ || !displayed_pane_.has_value() ||
      displayed_pane_->pane_id != pane_id) {
    return false;
  }
  const SidePanelUI* side_panel_ui = SidePanelUI::From(&browser_.get());
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kAgentPane));
}

bool AgentSidePanelCoordinator::IsPaneShadowed(std::string_view pane_id) const {
  return shadowed_pane_ids_.contains(pane_id);
}

void AgentSidePanelCoordinator::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (tab_strip_model->closing_all()) {
    ClearPendingTabStoredFocus();
    return;
  }
  if (selection.active_tab_changed()) {
    ClearPendingTabStoredFocus();
    SyncSidePanelToActiveTab(AgentPaneFocusBehavior::kPreserve);
  }
}

void AgentSidePanelCoordinator::OnEntryWillHide(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  is_hiding_ = true;
  ClearPendingTabStoredFocus();
  if (shared_tabs_controller_) {
    shared_tabs_controller_->CloseBubble();
  }
  // Clear the toolbar highlight before `SidePanelCoordinator` activates an
  // incoming entry (e.g., the same agent's `kExtension` side panel), and as
  // soon as a close animation starts.
  ClearToolbarActiveAgent();
  if (!is_closing_programmatically_ && displayed_pane_.has_value()) {
    if (reason == SidePanelEntryHideReason::kSidePanelClosed) {
      pending_user_close_pane_id_ = displayed_pane_->pane_id;
    } else if (reason == SidePanelEntryHideReason::kReplaced) {
      shadowed_pane_ids_.insert(displayed_pane_->pane_id);
    }
  }
}

void AgentSidePanelCoordinator::OnEntryHideCancelled(SidePanelEntry* entry) {
  is_hiding_ = false;
  pending_user_close_pane_id_.reset();
  if (displayed_pane_.has_value()) {
    shadowed_pane_ids_.erase(displayed_pane_->pane_id);
    UpdateToolbarActiveAgent(displayed_pane_->agent_id);
  }
}

void AgentSidePanelCoordinator::OnEntryHidden(SidePanelEntry* entry,
                                              SidePanelEntryHideReason reason) {
  is_hiding_ = false;
  ClearDisplayedPaneView();

  std::optional<std::string> closing_pane_id =
      std::move(pending_user_close_pane_id_);
  pending_user_close_pane_id_.reset();
  displayed_pane_.reset();
  displayed_web_contents_ = nullptr;

  if (closing_pane_id.has_value()) {
    pane_manager_->ClosePaneFromUserAction(*closing_pane_id);
  }
}

void AgentSidePanelCoordinator::OnWidgetTreeActivated(
    views::Widget* root_widget,
    views::Widget* active_widget) {
  // Runs after all `OnWidgetActivationChanged()` observers, so `BrowserView`
  // has already consumed the stored view when `restore_focus_on_activation_`
  // was armed; clear any unconsumed entry from ordinary activations.
  if (active_widget == pending_tab_focus_widget_observation_.GetSource()) {
    ClearPendingTabStoredFocus();
  }
}

void AgentSidePanelCoordinator::OnWidgetDestroying(views::Widget* widget) {
  ClearPendingTabStoredFocus();
}

std::unique_ptr<views::View> AgentSidePanelCoordinator::CreateSidePanelView(
    SidePanelEntryScope& scope) {
  auto panel_view = std::make_unique<AgentSidePanelView>(
      *browser_, *agent_service_,
      base::BindRepeating(&AgentSidePanelCoordinator::OnOpenInPipClicked,
                          base::Unretained(this)),
      base::BindRepeating(&AgentSidePanelCoordinator::OnOpenInTabClicked,
                          base::Unretained(this)),
      base::BindRepeating(&AgentSidePanelCoordinator::OnCloseClicked,
                          base::Unretained(this)),
      base::BindOnce(&AgentSidePanelCoordinator::OnViewDestroyed,
                     base::Unretained(this)));
  view_ = panel_view.get();
  if (AgentSharedTabsChip* chip = view_->shared_tabs_chip()) {
    shared_tabs_controller_ =
        std::make_unique<AgentSharedTabsController>(*agent_service_, *chip);
  } else {
    shared_tabs_controller_.reset();
  }

  if (displayed_pane_.has_value()) {
    UpdateHeaderForPane(*displayed_pane_);
    if (content::WebContents* wc =
            pane_manager_->GetWebContents(displayed_pane_->pane_id)) {
      displayed_web_contents_ = wc;
      view_->SetWebContents(wc, displayed_pane_->agent_id);
    }
  }
  return panel_view;
}

void AgentSidePanelCoordinator::UpdateHeaderForPane(const AgentPaneInfo& pane) {
  if (!view_) {
    return;
  }
  const Agent* agent = agent_service_->GetAgent(pane.agent_id);
  if (agent) {
    view_->UpdateHeader(agent->icon, agent->title);
  } else {
    view_->UpdateHeader(Agent::GetPlaceholderIcon(), std::u16string());
  }
  if (shared_tabs_controller_) {
    shared_tabs_controller_->SetPane(pane.agent_id, pane.conversation_id);
  }
}

void AgentSidePanelCoordinator::UpdateToolbarActiveAgent(
    const extensions::ExtensionId& agent_id) {
  ToolbarButtonProvider* provider =
      ToolbarButtonProvider::From(&browser_.get());
  AgentButtonsContainerInterface* container =
      provider ? provider->GetAgentToolbarButtonsContainer() : nullptr;
  if (!container) {
    return;
  }
  if (agent_service_->GetAgent(agent_id) != nullptr) {
    container->SetActiveSidePanelExtensionId(agent_id);
    highlighted_toolbar_agent_id_ = agent_id;
  } else if (!highlighted_toolbar_agent_id_.empty()) {
    container->ClearActiveSidePanelExtensionId(highlighted_toolbar_agent_id_);
    highlighted_toolbar_agent_id_.clear();
  }
}

void AgentSidePanelCoordinator::ClearToolbarActiveAgent() {
  if (highlighted_toolbar_agent_id_.empty()) {
    return;
  }
  ToolbarButtonProvider* provider =
      ToolbarButtonProvider::From(&browser_.get());
  AgentButtonsContainerInterface* container =
      provider ? provider->GetAgentToolbarButtonsContainer() : nullptr;
  if (container) {
    container->ClearActiveSidePanelExtensionId(highlighted_toolbar_agent_id_);
  }
  highlighted_toolbar_agent_id_.clear();
}

void AgentSidePanelCoordinator::OnViewDestroyed() {
  ClearPendingTabStoredFocus();
  shared_tabs_controller_.reset();
  view_ = nullptr;
}

void AgentSidePanelCoordinator::OnOpenInPipClicked() {
  if (!displayed_pane_.has_value()) {
    return;
  }
  const std::string pane_id = displayed_pane_->pane_id;
  const extensions::ExtensionId agent_id = displayed_pane_->agent_id;
  std::ignore = pane_manager_->ShowAsPipFromUserAction(agent_id, pane_id);
}

void AgentSidePanelCoordinator::OnOpenInTabClicked() {
  if (!displayed_pane_.has_value()) {
    return;
  }
  const std::string pane_id = displayed_pane_->pane_id;
  const extensions::ExtensionId agent_id = displayed_pane_->agent_id;
  ShowAsTabOptions options;
  options.window = &browser_.get();
  options.active = true;
  std::ignore =
      pane_manager_->ShowAsTabFromUserAction(agent_id, pane_id, options);
}

void AgentSidePanelCoordinator::OnCloseClicked() {
  if (!displayed_pane_.has_value()) {
    return;
  }
  const std::string pane_id = displayed_pane_->pane_id;
  pane_manager_->ClosePaneFromUserAction(pane_id);
}

}  // namespace agents
