// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/android/contextual_tasks_panel_host_desktop_android.h"

#include <optional>
#include <string>
#include <utility>

#include "base/android/jni_string.h"  // For @JniType("std::u16string").
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_container_type.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/tab_bottom_sheet_client_type.h"
#include "chrome/browser/contextual_tasks/android/contextual_tasks_toast.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/jni_headers/ContextualTasksSidePanelComponentProvider_jni.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "components/contextual_tasks/public/features.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {
constexpr int kSidePanelMinWidth = 440;
}  // namespace

namespace contextual_tasks {

class ContextualTasksPanelHostDesktopAndroid::ToolbarWebContentsObserver
    : public content::WebContentsObserver {
 public:
  // `host` must be non-null and outlive this observer.
  ToolbarWebContentsObserver(ContextualTasksPanelHostDesktopAndroid* host,
                             content::WebContents* toolbar_web_contents)
      : content::WebContentsObserver(toolbar_web_contents),
        host_(raw_ref<ContextualTasksPanelHostDesktopAndroid>::from_ptr(host)) {
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle->IsInPrimaryMainFrame() ||
        !navigation_handle->HasCommitted() ||
        navigation_handle->IsErrorPage()) {
      return;
    }
    host_->UpdateToolbarStateFromWebContents(host_->web_contents_);
  }

 private:
  const raw_ref<ContextualTasksPanelHostDesktopAndroid> host_;
};

ContextualTasksPanelHostDesktopAndroid::ContextualTasksPanelHostDesktopAndroid(
    BrowserWindowInterface* browser_window)
    : browser_window_(browser_window) {
  CHECK(browser_window_);
  MaybeRegisterEntry();
  MaybeCreateBridge();
}

ContextualTasksPanelHostDesktopAndroid::
    ~ContextualTasksPanelHostDesktopAndroid() {
  thread_title_changed_subscription_ = {};
  Observe(nullptr);
  toolbar_web_contents_observer_.reset();
  co_browse_views_bridge_.reset();
  component_provider_.Reset();
  if (toolbar_web_contents_) {
    webui::SetBrowserWindowInterface(toolbar_web_contents_.get(), nullptr);
    toolbar_web_contents_.reset();
  }
  if (web_contents_) {
    web_contents_->SetDelegate(nullptr);
    web_contents_ = nullptr;
  }
}

void ContextualTasksPanelHostDesktopAndroid::AddObserver(
    ContextualTasksPanelHost::Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextualTasksPanelHostDesktopAndroid::RemoveObserver(
    ContextualTasksPanelHost::Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ContextualTasksPanelHostDesktopAndroid::Show(AnimationStyle animation) {
  MaybeRegisterEntry();

  auto* side_panel_ui = GetSidePanelUI();
  if (!side_panel_ui) {
    return;
  }
  // TODO(crbug.com/526821301): Consider plumbing trigger from call site.
  SidePanelOpenTrigger trigger = (animation == AnimationStyle::kNoAnimation)
                                     ? SidePanelOpenTrigger::kTabChanged
                                     : SidePanelOpenTrigger::kContextualTasks;
  side_panel_ui->Show(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks), trigger,
      /*suppress_animations=*/animation == AnimationStyle::kNoAnimation);
}

void ContextualTasksPanelHostDesktopAndroid::Close(AnimationStyle animation) {
  resize_toast_.reset();
  auto* side_panel_ui = GetSidePanelUI();
  if (!side_panel_ui || !side_panel_ui->IsSidePanelShowing()) {
    return;
  }
  side_panel_ui->Close(
      SidePanelEntryHideReason::kSidePanelClosed,
      /*suppress_animations=*/animation == AnimationStyle::kNoAnimation);
}

bool ContextualTasksPanelHostDesktopAndroid::IsPanelInitialized() {
  // Bypasses the initialization check to allow SetWebContents to propagate
  // correctly during the initial setup flow.
  return true;
}

bool ContextualTasksPanelHostDesktopAndroid::IsPanelOpenForContextualTask()
    const {
  auto* side_panel_ui = GetSidePanelUI();
  if (!side_panel_ui) {
    return false;
  }
  return side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
}

bool ContextualTasksPanelHostDesktopAndroid::IsPanelSuppressed() const {
  if (suppressed_for_testing_) {
    return true;
  }
  auto* side_panel_ui = GetSidePanelUI();
  if (!side_panel_ui) {
    return false;
  }
  // Contextual Tasks should be suppressed if Glic is currently showing in the
  // side panel. See `contextual_tasks_panel_host_desktop.cc` for the
  // corresponding logic.
  return side_panel_ui->IsSidePanelEntryShowing(
      SidePanelEntry::Key(SidePanelEntry::Id::kGlic));
}

void ContextualTasksPanelHostDesktopAndroid::SetPanelSuppressedForTesting(
    bool suppressed) {
  suppressed_for_testing_ = suppressed;
}

content::WebContents* ContextualTasksPanelHostDesktopAndroid::GetWebContents() {
  return web_contents_;
}

content::WebContents*
ContextualTasksPanelHostDesktopAndroid::GetToolbarWebContents() {
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    return toolbar_web_contents_.get();
  }
  return GetWebContents();
}

void ContextualTasksPanelHostDesktopAndroid::EnsureToolbarWebContentsCreated() {
  if (!IsContextualTasksSidePanelRearchitectureEnabled() || !browser_window_ ||
      !browser_window_->GetProfile()) {
    return;
  }
  Profile* profile = browser_window_->GetProfile();
  if (!toolbar_web_contents_) {
    content::WebContents::CreateParams toolbar_params(profile);
    toolbar_web_contents_ = content::WebContents::Create(toolbar_params);
    toolbar_web_contents_observer_ =
        std::make_unique<ToolbarWebContentsObserver>(
            this, toolbar_web_contents_.get());
    webui::SetBrowserWindowInterface(toolbar_web_contents_.get(),
                                     browser_window_);
    toolbar_web_contents_->GetController().LoadURL(
        GURL(chrome::kChromeUIContextualTasksToolbarURL), content::Referrer(),
        ui::PAGE_TRANSITION_AUTO_TOPLEVEL, std::string());
    if (co_browse_views_bridge_ && tab_ref_) {
      co_browse_views_bridge_->SetToolbarWebContents(
          toolbar_web_contents_.get());
    }
  }
}

bool ContextualTasksPanelHostDesktopAndroid::MaybeCreateBridge() {
  // Reuse the bridge if it exists and the tab we created it with is still
  // alive.
  if (co_browse_views_bridge_ && tab_ref_) {
    return true;
  }

  tabs::TabInterface* active_tab =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (!active_tab) {
    return false;
  }

  // Destroy any previous bridge before creating a new provider so the old
  // bridge's destructor only tears down its own provider instance.
  co_browse_views_bridge_.reset();
  component_provider_.Reset();
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    component_provider_.Reset(
        ContextualTasksSidePanelComponentProviderJni::createProvider(
            env,
            l10n_util::GetStringUTF16(
                IDS_SIDE_PANEL_LENS_OVERLAY_PROTECTED_PAGE_ERROR_FIRST_LINE),
            l10n_util::GetStringUTF16(
                IDS_SIDE_PANEL_LENS_OVERLAY_PROTECTED_PAGE_ERROR_SECOND_LINE)));
  }

  tab_ref_ = active_tab->GetWeakPtr();
  co_browse_views_bridge_ =
      std::make_unique<context_sharing::CoBrowseViewsBridge>(
          *active_tab,
          context_sharing::TabBottomSheetClientType::kContextualTasks,
          context_sharing::CoBrowseContainerType::kSidePanel,
          // `ContextualTasksSidePanelComponentProvider` implements
          // `CoBrowseComponentProvider`; JNI mirror types have a flat
          // hierarchy.
          component_provider_.As<JCoBrowseComponentProvider>(),
          /*enable_pinch_to_zoom=*/true, kColorSidePanelContentBackground,
          ui::kColorSysSurface1);
  if (co_browse_views_bridge_ &&
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (toolbar_web_contents_) {
      co_browse_views_bridge_->SetToolbarWebContents(
          toolbar_web_contents_.get());
    }
    UpdateScrimVisibility();
  }
  return co_browse_views_bridge_ != nullptr;
}

void ContextualTasksPanelHostDesktopAndroid::SetWebContents(
    content::WebContents* web_contents) {
  if (web_contents_ == web_contents) {
    return;
  }

  if (content::WebContents* prev = std::exchange(web_contents_, web_contents)) {
    thread_title_changed_subscription_ = {};
    Observe(nullptr);
    prev->SetDelegate(nullptr);
  }

  if (web_contents_) {
    web_contents_->SetDelegate(this);
    EnsureToolbarWebContentsCreated();
  }

  // Update scrim / ghost-loader state before attaching `web_contents` to
  // `CoBrowseViewsBridge` so `CoBrowseViews::setWebContents()` sees the
  // up-to-date scrim visibility when deciding whether to request focus.
  if (IsContextualTasksSidePanelRearchitectureEnabled()) {
    ignore_next_stop_loading_for_about_blank_ = false;
    if (web_contents_) {
      thread_title_changed_subscription_ =
          ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
              web_contents_)
              ->RegisterThreadTitleChangedCallback(base::BindRepeating(
                  &ContextualTasksPanelHostDesktopAndroid::OnThreadTitleChanged,
                  base::Unretained(this)));
    }
    Observe(web_contents_);
    UpdateToolbarStateFromWebContents(web_contents_);
    bool should_show_ghost_loader = false;
    if (web_contents_ && browser_window_ && browser_window_->GetProfile()) {
      auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
          browser_window_->GetProfile());
      if (ui_service) {
        bool is_waiting = IsTaskWaitingForUrl();
        bool is_loading = web_contents_->IsLoading();
        const GURL& url = web_contents_->GetVisibleURL();
        bool is_ai = ui_service->IsAiUrl(url);
        if (is_waiting) {
          should_show_ghost_loader = true;
        } else if (is_loading && !url.is_empty() && !url.IsAboutBlank() &&
                   !is_ai && ui_service->CanUrlCommitInSidePanel(url)) {
          should_show_ghost_loader = true;
        }
      }
    }
    SetGhostLoaderVisible(should_show_ghost_loader);
  }

  if (MaybeCreateBridge()) {
    co_browse_views_bridge_->SetWebContents(web_contents,
                                            /*request_focus=*/true);
  }
}

void ContextualTasksPanelHostDesktopAndroid::SetErrorPageVisible(bool visible) {
  if (visible && (!IsContextualTasksSidePanelRearchitectureEnabled() ||
                  !GetIsProtectedPageErrorEnabled())) {
    return;
  }
  is_error_page_visible_ = visible;
  UpdateScrimVisibility();
}

bool ContextualTasksPanelHostDesktopAndroid::IsErrorPageVisible() const {
  return is_error_page_visible_;
}

void ContextualTasksPanelHostDesktopAndroid::SetGhostLoaderVisible(
    bool visible) {
  if (visible && (!IsContextualTasksSidePanelRearchitectureEnabled() ||
                  !GetIsGhostLoaderEnabled())) {
    return;
  }
  is_ghost_loader_visible_ = visible;
  UpdateScrimVisibility();
}

bool ContextualTasksPanelHostDesktopAndroid::IsGhostLoaderVisible() const {
  return !is_error_page_visible_ && is_ghost_loader_visible_;
}

void ContextualTasksPanelHostDesktopAndroid::OnEntryHidden(
    SidePanelEntry* entry,
    SidePanelEntryHideReason reason) {
  CHECK_EQ(entry->key().id(), SidePanelEntry::Id::kContextualTasks);
  is_open_ = false;
  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kClosed,
      reason == SidePanelEntryHideReason::kReplaced
          ? ContextualTasksPanelHost::StateChangeReason::kSystemAction
          : ContextualTasksPanelHost::StateChangeReason::kUserAction);

  if (reason == SidePanelEntryHideReason::kWindowResized) {
    tabs::TabInterface* active_tab =
        TabListInterface::From(browser_window_)->GetActiveTab();
    if (active_tab && active_tab->GetContents()) {
      resize_toast_ = ContextualTasksToast::Show(
          active_tab->GetContents(), IDS_CONTEXTUAL_TASKS_CHAT_HIDDEN_TITLE,
          IDS_CONTEXTUAL_TASKS_CHAT_HIDDEN_DESCRIPTION);
    }
  }
}

void ContextualTasksPanelHostDesktopAndroid::OnEntryShown(
    SidePanelEntry* entry) {
  CHECK_EQ(entry->key().id(), SidePanelEntry::Id::kContextualTasks);
  is_open_ = true;
  resize_toast_.reset();
  NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState::kVisible,
      ContextualTasksPanelHost::StateChangeReason::kUserAction);
}

void ContextualTasksPanelHostDesktopAndroid::MaybeRegisterEntry() {
  auto* registry = SidePanelRegistry::From(browser_window_);
  if (!registry) {
    return;
  }

  if (registry->GetEntryForKey(
          SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks))) {
    return;
  }

  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelType::kToolbar,
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
      base::BindRepeating(&ContextualTasksPanelHostDesktopAndroid::CreateView,
                          base::Unretained(this)),
      base::BindRepeating([]() { return kSidePanelMinWidth; }));
  entry->set_should_show_header(false);
  entry->set_should_show_ephemerally_in_toolbar(false);
  entry->SetProperty(
      kSidePanelTitleKey,
      l10n_util::GetStringUTF16(IDS_CONTEXTUAL_TASKS_AI_MODE_TITLE));
  side_panel_entry_observation_.Observe(entry.get());
  registry->Register(std::move(entry));
}

SidePanelUI* ContextualTasksPanelHostDesktopAndroid::GetSidePanelUI() const {
  return SidePanelUI::From(browser_window_);
}

SidePanelNativeView ContextualTasksPanelHostDesktopAndroid::CreateView(
    SidePanelEntryScope& scope) {
  EnsureToolbarWebContentsCreated();
  if (!MaybeCreateBridge()) {
    return nullptr;
  }
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> co_browse_views =
      co_browse_views_bridge_->GetCoBrowseViews();
  if (!co_browse_views) {
    if (!co_browse_views_bridge_->CreateCoBrowseViews(
            web_contents_, /*request_focus=*/true)) {
      return nullptr;
    }
    co_browse_views = co_browse_views_bridge_->GetCoBrowseViews();
  }

  auto view = context_sharing::CoBrowseViewsBridge::GetViewFromCoBrowseViews(
      co_browse_views);
  if (!view) {
    return nullptr;
  }
  return std::make_unique<SidePanelNativeViewAndroid>(view);
}

void ContextualTasksPanelHostDesktopAndroid::NotifySurfaceStateChanged(
    ContextualTasksPanelHost::SurfaceState state,
    ContextualTasksPanelHost::StateChangeReason reason) {
  observers_.Notify(&ContextualTasksPanelHost::Observer::OnSurfaceStateChanged,
                    state, reason);
}

content::WebContents* ContextualTasksPanelHostDesktopAndroid::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  return OpenURLFromSidePanel(browser_window_, web_contents_, source, params,
                              std::move(navigation_handle_callback));
}

void ContextualTasksPanelHostDesktopAndroid::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  // ThinWebView keeps `web_contents_` visible even when the side panel is
  // closed or replaced, so gate file-chooser prompts on the panel being open.
  if (!IsPanelOpenForContextualTask()) {
    if (listener) {
      listener->FileSelectionCanceled();
    }
    return;
  }
  // Show the native file picker for `<input type="file">` in the hosted page.
  // The default `WebContentsDelegate` implementation cancels the request.
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   params);
}

bool ContextualTasksPanelHostDesktopAndroid::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  tabs::TabInterface* active_tab =
      TabListInterface::From(browser_window_)->GetActiveTab();
  if (active_tab && active_tab->GetContents() &&
      active_tab->GetContents()->GetDelegate()) {
    return active_tab->GetContents()->GetDelegate()->HandleKeyboardEvent(source,
                                                                         event);
  }
  return false;
}

void ContextualTasksPanelHostDesktopAndroid::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  // Reject media capture requests immediately while the side panel is hidden or
  // inactive, using a non-permission-denied error so
  // `PageSpecificContentSettings` does not mark the origin as user-blocked.
  if (!IsMediaAccessAllowed(web_contents)) {
    std::move(callback).Run(
        blink::mojom::StreamDevicesSet(),
        blink::mojom::MediaStreamRequestResult::INVALID_STATE,
        /*ui=*/nullptr);
    return;
  }
  // Handle the media access requests for voice search by routing them through
  // `MediaCaptureDevicesDispatcher`.
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), /*extension=*/nullptr);
}

bool ContextualTasksPanelHostDesktopAndroid::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  if (!IsMediaAccessAllowed(
          content::WebContents::FromRenderFrameHost(render_frame_host))) {
    return false;
  }
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

bool ContextualTasksPanelHostDesktopAndroid::IsMediaAccessAllowed(
    content::WebContents* web_contents) const {
  return IsPanelOpenForContextualTask() &&
         ContextualTasksPermissionController::IsMediaAccessAllowed(
             browser_window_, web_contents);
}

void ContextualTasksPanelHostDesktopAndroid::UpdatePendingNavigationState(
    const GURL& url) {
  if (!browser_window_ || !browser_window_->GetProfile()) {
    return;
  }
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window_->GetProfile());
  if (!ui_service) {
    return;
  }

  if (ui_service->IsAiUrl(url)) {
    SetGhostLoaderVisible(false);
  } else if (ui_service->CanUrlCommitInSidePanel(url)) {
    SetGhostLoaderVisible(true);
    if (auto* toolbar_ui = GetToolbarUI()) {
      toolbar_ui->SetIsAiPage(false);
      toolbar_ui->SetThreadTitle(std::nullopt);
    }
  }
}

void ContextualTasksPanelHostDesktopAndroid::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    ignore_next_stop_loading_for_about_blank_ = true;
    return;
  }
  ignore_next_stop_loading_for_about_blank_ = false;
  UpdatePendingNavigationState(url);
}

void ContextualTasksPanelHostDesktopAndroid::DidRedirectNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    return;
  }
  UpdatePendingNavigationState(url);
}

void ContextualTasksPanelHostDesktopAndroid::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  HandleSidePanelDidFinishNavigation(
      navigation_handle, browser_window_, web_contents_, GetToolbarUI(),
      ignore_next_stop_loading_for_about_blank_,
      [this]() { SetGhostLoaderVisible(false); });
}

void ContextualTasksPanelHostDesktopAndroid::DidFirstVisuallyNonEmptyPaint() {
  if (IsTaskWaitingForUrl()) {
    return;
  }
  if (web_contents_) {
    const GURL& visible_url = web_contents_->GetVisibleURL();
    const GURL& committed_url = web_contents_->GetLastCommittedURL();
    if (visible_url.is_empty() || visible_url.IsAboutBlank() ||
        committed_url.IsAboutBlank()) {
      return;
    }
  }
  SetGhostLoaderVisible(false);
}

void ContextualTasksPanelHostDesktopAndroid::DidStopLoading() {
  if (ignore_next_stop_loading_for_about_blank_) {
    ignore_next_stop_loading_for_about_blank_ = false;
    return;
  }
  if (IsTaskWaitingForUrl()) {
    return;
  }
  if (web_contents_ &&
      (web_contents_->IsLoading() ||
       web_contents_->GetLastCommittedURL().IsAboutBlank())) {
    return;
  }
  SetGhostLoaderVisible(false);
}

void ContextualTasksPanelHostDesktopAndroid::WebContentsDestroyed() {
  thread_title_changed_subscription_ = {};
  web_contents_ = nullptr;
  UpdateToolbarStateFromWebContents(nullptr);
  SetGhostLoaderVisible(false);
}

bool ContextualTasksPanelHostDesktopAndroid::IsTaskWaitingForUrl() const {
  return contextual_tasks::IsTaskWaitingForUrl(browser_window_, web_contents_);
}

ContextualTasksUIBase* ContextualTasksPanelHostDesktopAndroid::GetToolbarUI() {
  return ContextualTasksUIBase::FromWebContents(toolbar_web_contents_.get());
}

void ContextualTasksPanelHostDesktopAndroid::UpdateToolbarStateFromWebContents(
    content::WebContents* wc,
    bool use_last_committed_url) {
  contextual_tasks::UpdateToolbarStateFromWebContents(
      browser_window_, wc, GetToolbarUI(), use_last_committed_url);
}

void ContextualTasksPanelHostDesktopAndroid::OnThreadTitleChanged() {
  UpdateToolbarThreadTitleFromWebContents(browser_window_, web_contents_,
                                          GetToolbarUI());
}

void ContextualTasksPanelHostDesktopAndroid::UpdateScrimVisibility() {
  if (!IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }
  if (component_provider_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    component_provider_->setShowErrorPage(env, is_error_page_visible_);
  }
  if (co_browse_views_bridge_) {
    co_browse_views_bridge_->SetScrimVisible(is_error_page_visible_ ||
                                             is_ghost_loader_visible_);
  }
}

}  // namespace contextual_tasks
