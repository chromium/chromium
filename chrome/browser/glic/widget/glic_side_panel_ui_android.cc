// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_side_panel_ui_android.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/glic/common/panel_focus_dependent_hotkey_manager.h"
#include "chrome/browser/glic/common/panel_visibility_dependent_hotkey_manager.h"
#include "chrome/browser/glic/host/glic_drag_and_drop_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_android.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/widget/conversions.h"
#include "chrome/browser/glic/widget/glic_co_browse_views.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui_android.h"
#include "chrome/browser/glic/widget/glic_media_permission_helper_android.h"
#include "chrome/browser/glic/widget/web_contents_delegate_util.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/common/chrome_features.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/accelerator_manager_android.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace glic {

GlicSidePanelUi::GlicSidePanelUi(Profile* profile,
                                 base::WeakPtr<tabs::TabInterface> tab,
                                 GlicUiEmbedder::Delegate& delegate,
                                 GlicInstanceMetrics& instance_metrics)
    : web_contents_delegate_android::WebContentsDelegateAndroid(
          jni_zero::AttachCurrentThread(),
          /*obj=*/nullptr),  // Null peer is safely handled and falls back to
                             // base behavior.
      tab_(tab),

      delegate_(delegate),

      instance_metrics_(instance_metrics),
      profile_(profile) {
  media_permission_helper_ = std::make_unique<GlicMediaPermissionHelper>(
      profile_,
      base::BindRepeating(&GlicSidePanelUi::SyncEmbedderWindowActivation,
                          weak_ptr_factory_.GetWeakPtr()));

  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }

  panel_visibility_dependent_hotkey_manager_ =
      std::make_unique<PanelVisibilityDependentHotkeyManager>(
          profile_, weak_ptr_factory_.GetWeakPtr());
  panel_focus_dependent_hotkey_manager_ =
      std::make_unique<PanelFocusDependentHotkeyManager>(
          weak_ptr_factory_.GetWeakPtr());

  panel_visibility_subscription_ =
      glic_side_panel_coordinator->AddStateCallback(
          base::BindRepeating(&GlicSidePanelUi::SidePanelStateChanged,
                              weak_ptr_factory_.GetWeakPtr()));

  browser_observation_.Observe(GlobalBrowserCollection::GetInstance());
  if (auto* browser_window = tab_->GetBrowserWindowInterface()) {
    delegate_->OnEmbedderWindowActivationChanged(
        browser_window->GetWindow()->IsActive());
  }

  // PrivilegedWebContents owns the WebContentsDelegate.
  // We attach as its EmbedderDelegate to receive non-security callbacks
  // (such as zoom changes and keyboard events).
  // TODO(crbug.com/534807813): Plumb remaining required delegate callbacks via
  // PrivilegedWebContents APIs instead of setting the delegate directly.
  content::WebContents* web_contents = delegate_->host().active_web_contents();
  SetWebContentsDelegate(web_contents, /*delegate=*/this);
  ConfigureGlicDragAndDropForWebContents(web_contents);

  if (!glic_side_panel_coordinator->GetCoBrowseViews()) {
    glic_side_panel_coordinator->SetCoBrowseViews(
        std::make_unique<GlicCoBrowseViews>(
            tab_, profile_, glic_side_panel_coordinator->SupportsPeek()));
  }
  co_browse_views_ =
      glic_side_panel_coordinator->GetCoBrowseViews()->GetWeakPtr();
  co_browse_views_resetter_ = co_browse_views_->Configure({
      .web_contents = web_contents,
      .is_loading = delegate_->host().IsShowingNativeLoading(),
      .close_callback =
          base::BindRepeating(&GlicSidePanelUi::Close,
                              weak_ptr_factory_.GetWeakPtr(), CloseOptions()),
      .native_fre_accepted_callback =
          base::BindRepeating(&GlicSidePanelUi::OnNativeFreAccepted,
                              weak_ptr_factory_.GetWeakPtr()),
  });

  host_observation_.Observe(&delegate_->host());
  panel_state_.kind = mojom::PanelStateKind::kAttached;
}

GlicSidePanelUi::~GlicSidePanelUi() {
  // Explicitly reset the hotkey managers to destroy their registrations and
  // unregister from the WindowAndroid while `weak_ptr_factory_` (and any
  // `panel_` weak pointers) is still valid.
  panel_focus_dependent_hotkey_manager_.reset();
  panel_visibility_dependent_hotkey_manager_.reset();
  co_browse_views_resetter_.RunAndReset();
  content::WebContents* web_contents = delegate_->host().active_web_contents();
  SetWebContentsDelegate(web_contents, /*delegate=*/nullptr,
                         /*expected_delegate=*/this);
}

void GlicSidePanelUi::DidChangeCloseSignalInterceptStatus() {
  if (co_browse_views_) {
    co_browse_views_->DidChangeCloseSignalInterceptStatus();
  }
}

Host::EmbedderDelegate* GlicSidePanelUi::GetHostEmbedderDelegate() {
  return this;
}

void GlicSidePanelUi::Show(const ShowOptions& options) {
  instance_metrics_->OnShowInSidePanel(tab_.get());
  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }
  panel_state_.kind = mojom::PanelStateKind::kAttached;
  delegate_->UpdatePanelState();
  delegate_->host().FloatingPanelCanAttachChanged(false);
  panel_visibility_dependent_hotkey_manager_->InitializeAccelerators();
  panel_focus_dependent_hotkey_manager_->InitializeAccelerators();

  if (co_browse_views_) {
    co_browse_views_->PrepareForShow(options.fre_override ==
                                     mojom::FreOverride::kNativeFre);
  }
  glic_side_panel_coordinator->Show(ConvertToCoordinatorShowOptions(
      options, glic_side_panel_coordinator->SupportsPeek()));
}

void GlicSidePanelUi::ShowNativeFre() {
  if (co_browse_views_) {
    co_browse_views_->PrepareForShow(/*show_native_fre=*/true);
  }
}

void GlicSidePanelUi::Close(const CloseOptions& options) {
  auto* glic_side_panel_coordinator = GetGlicSidePanelCoordinator();
  if (!glic_side_panel_coordinator) {
    return;
  }
  // NOTE: `this` will be destroyed after this call.
  glic_side_panel_coordinator->Close(options);
}

void GlicSidePanelUi::Focus() {
  if (co_browse_views_) {
    co_browse_views_->RequestFocus();
    return;
  }
  if (auto* web_contents = delegate_->host().active_web_contents()) {
    web_contents->Focus();
  }
}

bool GlicSidePanelUi::HasFocus() {
  if (co_browse_views_) {
    return co_browse_views_->HasFocus();
  }
  if (auto* web_contents = delegate_->host().active_web_contents()) {
    if (auto* view = web_contents->GetRenderWidgetHostView()) {
      return view->HasFocus();
    }
  }
  return false;
}

mojom::PanelState GlicSidePanelUi::GetPanelState() const {
  return panel_state_;
}

gfx::Size GlicSidePanelUi::GetPanelSize() {
  if (auto* web_contents = delegate_->host().active_web_contents()) {
    return web_contents->GetContainerBounds().size();
  }
  return gfx::Size();
}

std::string GlicSidePanelUi::DescribeForTesting() {
  return base::StrCat({"SidePanelUi for tab ",
                       base::NumberToString(tab_->GetHandle().raw_value())});
}

std::unique_ptr<GlicUiEmbedder> GlicSidePanelUi::CreateInactiveEmbedder()
    const {
  return GlicInactiveSidePanelUi::CreateForVisibleTab(tab_, *delegate_);
}

void GlicSidePanelUi::Attach() {
  // The Side Panel Ui is already attached, do nothing.
}

void GlicSidePanelUi::Detach() {
  if (!tab_) {
    return;
  }
  // NOTE: `this` will be destroyed after this call.
  delegate_->Detach(*tab_);
}

void GlicSidePanelUi::SwitchConversation(
    glic::mojom::ConversationInfoPtr info,
    mojom::WebClientHandler::SwitchConversationCallback callback) {
  // NOTE: `this` may be destroyed after this call.
  delegate_->SwitchConversation(ShowOptions::ForSidePanel(*tab_),
                                std::move(info), std::move(callback));
}

bool GlicSidePanelUi::IsShowing() const {
  return GlicSidePanelCoordinator::IsShowing(tab_.get());
}

bool GlicSidePanelUi::IsShowingOrBackgrounded() const {
  return GlicSidePanelCoordinator::IsShowingOrBackgrounded(tab_.get());
}

void GlicSidePanelUi::ClosePanel() {
  Close(CloseOptions());
}

bool GlicSidePanelUi::ShouldRestoreFocusAfterReload() {
  return HasFocus();
}

void GlicSidePanelUi::RestoreFocusAfterReload() {
  Focus();
}

void GlicSidePanelUi::ContentsCreated() {
  content::WebContents* web_contents = delegate_->host().active_web_contents();
  SetWebContentsDelegate(web_contents, /*delegate=*/this);
  ConfigureGlicDragAndDropForWebContents(web_contents);
  if (co_browse_views_) {
    co_browse_views_->SetIsLoading(delegate_->host().IsShowingNativeLoading(),
                                   /*preserve_focus=*/false);
    co_browse_views_->SetWebContents(web_contents, /*preserve_focus=*/false);
  }
}

void GlicSidePanelUi::ActiveWebContentsChanged(
    content::WebContents* new_contents) {
  content::WebContents* old_contents = delegate_->host().active_web_contents();
  if (old_contents && old_contents != new_contents) {
    SetWebContentsDelegate(old_contents, /*delegate=*/nullptr,
                           /*expected_delegate=*/this);
  }
  SetWebContentsDelegate(new_contents, /*delegate=*/this);
  ConfigureGlicDragAndDropForWebContents(new_contents);
  if (co_browse_views_) {
    co_browse_views_->SetWebContents(new_contents, /*preserve_focus=*/true);
  }
}

void GlicSidePanelUi::NativeLoadingStateChanged(bool is_showing) {
  if (co_browse_views_) {
    co_browse_views_->SetIsLoading(is_showing, /*preserve_focus=*/true);
  }
}

void GlicSidePanelUi::OnBrowserActivated(BrowserWindowInterface* browser) {
  if (tab_ && tab_->GetBrowserWindowInterface() == browser) {
    delegate_->OnEmbedderWindowActivationChanged(true);
  }
}

void GlicSidePanelUi::OnBrowserDeactivated(BrowserWindowInterface* browser) {
  // A permission prompt takes window focus away from the browser, but the panel
  // is still in the foreground from the user's perspective. Deactivation is
  // re-evaluated in SyncEmbedderWindowActivation() once the prompt is gone.
  if (media_permission_helper_->IsShowingPermissionPrompt()) {
    return;
  }
  if (tab_ && tab_->GetBrowserWindowInterface() == browser) {
    if (co_browse_views_) {
      // Match TabBottomSheetWebUi clearing ContentView focus on window focus
      // loss so parked container focus is never retained across deactivation.
      co_browse_views_->ClearContainerFocus();
    }
    delegate_->OnEmbedderWindowActivationChanged(false);
    // Voice input is a foreground-only interaction on Android. When another
    // app or system UI (e.g. an incoming call screen) takes over, the web
    // client does not get a reliable signal to stop listening, so ask it
    // explicitly.
    if (GlicGlobalEnabling::IsGlicVoiceEnabled()) {
      delegate_->host().StopMicrophone(base::DoNothing());
    }
  }
}

namespace {

BASE_FEATURE(kGlicEscapeHandling, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsUnmodifiedEscapeKeyDown(const input::NativeWebKeyboardEvent& event) {
  return event.windows_key_code == ui::VKEY_ESCAPE &&
         (event.GetType() == input::NativeWebKeyboardEvent::Type::kRawKeyDown ||
          event.GetType() == input::NativeWebKeyboardEvent::Type::kKeyDown) &&
         !(event.GetModifiers() & blink::WebInputEvent::kKeyModifiers);
}

EmbedderCloseReason MapStateToCloseReason(
    GlicSidePanelCoordinator::State state) {
  switch (state) {
    case GlicSidePanelCoordinator::State::kBackgrounded:
      return EmbedderCloseReason::kBackgrounded;
    case GlicSidePanelCoordinator::State::kPeek:
      return EmbedderCloseReason::kPeek;
    case GlicSidePanelCoordinator::State::kClosed:
      return EmbedderCloseReason::kExplicitlyClosed;
    case GlicSidePanelCoordinator::State::kShown:
      NOTREACHED()
          << "This mapping is only called when the state is not kShown";
  }
}

}  // namespace

void GlicSidePanelUi::SidePanelStateChanged(
    GlicSidePanelCoordinator::State state) {
  if (state != GlicSidePanelCoordinator::State::kShown && tab_) {
    // The panel is no longer in front of the user, so it must not keep
    // listening.
    if (GlicGlobalEnabling::IsGlicVoiceEnabled()) {
      delegate_->host().StopMicrophone(base::DoNothing());
    }

    GlicInstanceMetrics::CloseReason reason =
        state == GlicSidePanelCoordinator::State::kBackgrounded
            ? GlicInstanceMetrics::CloseReason::kTabSwitched
            : GlicInstanceMetrics::CloseReason::kExplicitlyClosed;
    instance_metrics_->OnSidePanelClosed(tab_.get(), reason);
    panel_state_.kind = mojom::PanelStateKind::kHidden;
    delegate_->UpdatePanelState();

    // NOTE: `this` will be destroyed after this call.
    delegate_->DidCloseFor(SidePanelEmbedderKey{*tab_},
                           MapStateToCloseReason(state));
  }
}

GlicSidePanelCoordinator* GlicSidePanelUi::GetGlicSidePanelCoordinator() const {
  return GlicSidePanelCoordinator::GetForTab(tab_.get());
}

bool GlicSidePanelUi::CanDragEnter(
    content::WebContents* source,
    const content::DropData& data,
    blink::DragOperationsMask operations_allowed) {
  if (!base::FeatureList::IsEnabled(features::kGlicDragAndDropFileUpload) ||
      !base::FeatureList::IsEnabled(
          features::kGlicDragAndDropFileUploadAndroid)) {
    return false;
  }
  // File upload is unavailable until the user completes the FRE; mirror the
  // disabled "+" upload menu by rejecting drags too.
  if (!GlicEnabling::HasConsentedForProfile(profile_)) {
    return false;
  }
  // Page context eligibility for web drags is decided once, at drop, in
  // `StartDragAndDropInvoke`.
  return IsValidDragPayload(data);
}

void GlicSidePanelUi::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  media_permission_helper_->RequestMediaAccessPermission(web_contents, request,
                                                         std::move(callback));
}

void GlicSidePanelUi::SyncEmbedderWindowActivation() {
  // OnBrowserDeactivated() suppresses deactivation notifications while a
  // permission prompt is showing, so the delegate may now be out of date.
  if (!tab_ || media_permission_helper_->IsShowingPermissionPrompt()) {
    return;
  }
  BrowserWindowInterface* browser_window = tab_->GetBrowserWindowInterface();
  if (browser_window && !browser_window->GetWindow()->IsActive()) {
    if (co_browse_views_) {
      // Match TabBottomSheetWebUi clearing ContentView focus on window focus
      // loss.
      co_browse_views_->ClearContainerFocus();
    }
    delegate_->OnEmbedderWindowActivationChanged(false);
  }
}

void GlicSidePanelUi::OnNativeFreAccepted() {
  delegate_->AcceptNativeFre();
}

bool GlicSidePanelUi::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  return media_permission_helper_->CheckMediaAccessPermission(
      render_frame_host, security_origin, type);
}

void GlicSidePanelUi::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  media_permission_helper_->RunFileChooser(render_frame_host,
                                           std::move(listener), params);
}

bool GlicSidePanelUi::HandleWindowCreation(
    content::RenderFrameHost* opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  return MaybeHandleGlicWindowCreation(opener, target_url, disposition,
                                       features, user_gesture,
                                       initiator_origin);
}

void GlicSidePanelUi::FocusIfOpen() {
  if (IsShowing()) {
    Focus();
  }
}

bool GlicSidePanelUi::ActivateBrowser() {
  if (!tab_) {
    return false;
  }
  tab_->GetContents()->Focus();
  return true;
}

void GlicSidePanelUi::Zoom(mojom::ZoomAction zoom_action, ZoomSource source) {
  delegate_->host().Zoom(zoom_action, source);
}

BrowserWindowInterface* GlicSidePanelUi::GetBrowserWindowInterface() {
  return tab_ ? tab_->GetBrowserWindowInterface() : nullptr;
}

// TODO(crbug.com/542609750): Remove once unified keyboard handling is
// supported on Android.
content::KeyboardEventProcessingResult GlicSidePanelUi::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (!base::FeatureList::IsEnabled(kGlicEscapeHandling)) {
    return web_contents_delegate_android::WebContentsDelegateAndroid::
        PreHandleKeyboardEvent(source, event);
  }

  if (IsUnmodifiedEscapeKeyDown(event)) {
    if (tab_ && tab_->GetContents()) {
      if (auto* delegate = tab_->GetContents()->GetDelegate()) {
        auto result =
            delegate->PreHandleKeyboardEvent(tab_->GetContents(), event);
        if (result == content::KeyboardEventProcessingResult::HANDLED) {
          // If the primary tab handled Escape (e.g. exiting fullscreen mode or
          // pointer lock), also close the side panel.
          Close(CloseOptions());
          return result;
        }
      }
    }
  }
  return web_contents_delegate_android::WebContentsDelegateAndroid::
      PreHandleKeyboardEvent(source, event);
}

// TODO(crbug.com/542609750): Remove once unified keyboard handling is
// supported on Android.
bool GlicSidePanelUi::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (!base::FeatureList::IsEnabled(kGlicEscapeHandling)) {
    return web_contents_delegate_android::WebContentsDelegateAndroid::
        HandleKeyboardEvent(source, event);
  }

  if (IsUnmodifiedEscapeKeyDown(event)) {
    Close(CloseOptions());
    return true;
  }
  return web_contents_delegate_android::WebContentsDelegateAndroid::
      HandleKeyboardEvent(source, event);
}

void GlicSidePanelUi::ContentsZoomChange(bool zoom_in) {
  delegate_->host().Zoom(
      zoom_in ? mojom::ZoomAction::kZoomIn : mojom::ZoomAction::kZoomOut,
      ZoomSource::kScroll);
}

}  // namespace glic
