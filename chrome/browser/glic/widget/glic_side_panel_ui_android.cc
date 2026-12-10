// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_side_panel_ui_android.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/android/jni_android.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/file_select_helper.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/common/panel_focus_dependent_hotkey_manager.h"
#include "chrome/browser/glic/common/panel_visibility_dependent_hotkey_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_drag_and_drop_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_android.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/widget/conversions.h"
#include "chrome/browser/glic/widget/glic_co_browse_views.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui_android.h"
#include "chrome/browser/glic/widget/web_contents_delegate_util.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/common/chrome_features.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/android/accelerator_manager_android.h"
#include "ui/android/window_android.h"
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
          base::android::AttachCurrentThread(),
          /*obj=*/nullptr),  // Null peer is safely handled and falls back to
                             // base behavior.
      tab_(tab),

      delegate_(delegate),

      instance_metrics_(instance_metrics),
      profile_(profile) {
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

  // In NoWebview mode, PrivilegedWebContents owns the WebContentsDelegate.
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
  if (IsShowingPermissionPrompt()) {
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
    if (base::FeatureList::IsEnabled(features::kGlicVoice)) {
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

// Returns whether a media capture request for this file chooser would open the
// camera rather than a sound recorder: it accepts images or videos (as MIME
// types or file extensions), or any type (Android's file chooser then captures
// a photo). Matches SelectFileDialog.java.
bool IsCameraCaptureRequest(const blink::mojom::FileChooserParams& params) {
  bool has_type = false;
  for (const std::u16string& accept_type : params.accept_types) {
    // Like SelectFileDialog.java, treat anything that isn't a MIME type as a
    // file extension, and ignore it if there's no extension.
    std::string type = base::UTF16ToUTF8(accept_type);
    std::string mime_type;
    size_t slash = type.find('/');
    if (slash != std::string::npos && slash > 0 && slash + 1 < type.size()) {
      mime_type = type;
    } else {
      size_t dot = type.rfind('.');
      if (dot == std::string::npos || dot + 1 == type.size()) {
        continue;
      }
      net::GetWellKnownMimeTypeFromExtension(type.substr(dot + 1), &mime_type);
    }
    has_type = true;
    if (mime_type == "*/*" ||
        base::StartsWith(mime_type, "image/",
                         base::CompareCase::INSENSITIVE_ASCII) ||
        base::StartsWith(mime_type, "video/",
                         base::CompareCase::INSENSITIVE_ASCII)) {
      return true;
    }
  }
  return !has_type;
}

// Returns the frame of `document` if it can still show a file chooser after an
// asynchronous permission prompt, or null.
content::RenderFrameHost* GetLiveFrame(
    const content::WeakDocumentPtr& document) {
  content::RenderFrameHost* render_frame_host =
      document.AsRenderFrameHostIfValid();
  if (!render_frame_host || !render_frame_host->IsRenderFrameLive() ||
      !render_frame_host->IsActive()) {
    return nullptr;
  }
  return render_frame_host;
}

// Wraps `callback`, which is bound to a WeakPtr, for a permission prompt that
// can outlive the GlicSidePanelUi. `listener` is cancelled if `callback` can't
// run.
template <typename Result>
base::OnceCallback<void(Result)> WrapCameraPermissionCallback(
    scoped_refptr<content::FileSelectListener> listener,
    base::OnceCallback<void(scoped_refptr<content::FileSelectListener>, Result)>
        callback) {
  return base::BindOnce(
      [](scoped_refptr<content::FileSelectListener> listener,
         base::OnceCallback<void(scoped_refptr<content::FileSelectListener>,
                                 Result)> callback,
         Result result) {
        if (callback.IsCancelled()) {
          listener->FileSelectionCanceled();
          return;
        }
        std::move(callback).Run(std::move(listener), result);
      },
      std::move(listener), std::move(callback));
}
}  // namespace

void GlicSidePanelUi::SidePanelStateChanged(
    GlicSidePanelCoordinator::State state) {
  if (state != GlicSidePanelCoordinator::State::kShown && tab_) {
    // The panel is no longer in front of the user, so it must not keep
    // listening.
    if (base::FeatureList::IsEnabled(features::kGlicVoice)) {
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
  // Keep the panel from being treated as backgrounded while a permission prompt
  // (Chrome's or the OS's) sits in front of the window. Activation is re-synced
  // once the request completes.
  is_requesting_media_permission_ = true;

  ui::WindowAndroid* window_android =
      web_contents ? web_contents->GetTopLevelNativeWindow() : nullptr;
  MicPermissionUi* mic_permission_ui = GetMicPermissionUi();
  if (window_android && mic_permission_ui &&
      blink::IsAudioInputMediaType(request.audio_type) &&
      (!IsMicSettingEnabled() ||
       !mic_permission_ui->HasMicOsPermission(window_android))) {
    // Explain why Gemini needs the microphone before asking for the OS
    // permission. Android limits how often its prompt can be shown, so get the
    // user's intent first. Chrome's dialog is dismissed before the OS prompt is
    // shown, so a user who accepts here can still deny the OS prompt.
    mic_permission_ui->ShowMicPermissionDialog(
        window_android,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindOnce(&GlicSidePanelUi::OnMicPermissionDialogResult,
                           weak_ptr_factory_.GetWeakPtr(),
                           web_contents->GetWeakPtr(), request,
                           std::move(callback)),
            false));
    return;
  }

  if (blink::IsAudioInputMediaType(request.audio_type) &&
      !IsMicSettingEnabled()) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED);
    return;
  }

  RequestSystemMediaAccessPermission(web_contents, request,
                                     std::move(callback));
}

void GlicSidePanelUi::OnMicPermissionDialogResult(
    base::WeakPtr<content::WebContents> web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    bool allowed) {
  if (!allowed) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED);
    return;
  }
  MicPermissionUi* mic_permission_ui = GetMicPermissionUi();
  if (!web_contents || !mic_permission_ui) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER);
    return;
  }

  content::WebContents* contents = web_contents.get();
  if (mic_permission_ui->HasMicOsPermission(
          contents->GetTopLevelNativeWindow())) {
    RequestSystemMediaAccessPermission(contents, request, std::move(callback));
    return;
  }

  // Request the OS permission directly rather than through
  // MediaCaptureDevicesDispatcher: with GlicNoWebview,
  // GlicPwcPermissionDelegate grants the mic, which skips Chrome's usual prompt
  // for missing Android permissions.
  mic_permission_ui->RequestMicOsPermission(
      contents->GetTopLevelNativeWindow(),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindOnce(&GlicSidePanelUi::OnMicOsPermissionResult,
                         weak_ptr_factory_.GetWeakPtr(),
                         std::move(web_contents), request, std::move(callback)),
          false));
}

void GlicSidePanelUi::OnMicOsPermissionResult(
    base::WeakPtr<content::WebContents> web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback,
    bool granted) {
  if (!web_contents) {
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::FAILED_DUE_TO_SHUTDOWN_OTHER);
    return;
  }
  if (!granted) {
    if (MicPermissionUi* mic_permission_ui = GetMicPermissionUi()) {
      mic_permission_ui->ShowMicDisabledSnackbar(
          web_contents->GetTopLevelNativeWindow());
    }
    RejectMediaAccessRequest(
        std::move(callback),
        blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
    return;
  }

  RequestSystemMediaAccessPermission(web_contents.get(), request,
                                     std::move(callback));
}

MicPermissionUi* GlicSidePanelUi::GetMicPermissionUi() {
  if (mic_permission_ui_for_testing_) {
    return mic_permission_ui_for_testing_;
  }
  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_);
  return service ? &service->GetMicPermissionUi() : nullptr;
}

bool GlicSidePanelUi::IsMicSettingEnabled() const {
  return !base::FeatureList::IsEnabled(features::kGlicVoice) ||
         (profile_ &&
          profile_->GetPrefs()->GetBoolean(prefs::kGlicMicrophoneEnabled));
}

void GlicSidePanelUi::RequestSystemMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (web_contents) {
    permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
        web_contents);
  }
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request,
      base::BindOnce(&GlicSidePanelUi::OnMediaAccessPermissionResult,
                     weak_ptr_factory_.GetWeakPtr(),
                     web_contents ? web_contents->GetWeakPtr() : nullptr,
                     request.audio_type, std::move(callback)),
      nullptr);
}

void GlicSidePanelUi::OnMediaAccessPermissionResult(
    base::WeakPtr<content::WebContents> web_contents,
    blink::mojom::MediaStreamType audio_type,
    content::MediaResponseCallback callback,
    const blink::mojom::StreamDevicesSet& stream_devices_set,
    blink::mojom::MediaStreamRequestResult result,
    std::unique_ptr<content::MediaStreamUI> ui) {
  is_requesting_media_permission_ = false;
  if (blink::IsAudioInputMediaType(audio_type)) {
    if (result == blink::mojom::MediaStreamRequestResult::OK) {
      if (!IsMicSettingEnabled() && profile_) {
        profile_->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, true);
        base::RecordAction(
            base::UserMetricsAction("GlicMicrophonePermissionEnabled"));
      }
    } else if (web_contents) {
      // Covers failures after the checks above, e.g. the OS permission was
      // revoked mid-request. The snackbar is only shown if the OS permission is
      // missing.
      if (MicPermissionUi* mic_permission_ui = GetMicPermissionUi()) {
        mic_permission_ui->ShowMicDisabledSnackbar(
            web_contents->GetTopLevelNativeWindow());
      }
    }
  }
  std::move(callback).Run(stream_devices_set, result, std::move(ui));
  SyncEmbedderWindowActivation();
}

void GlicSidePanelUi::RejectMediaAccessRequest(
    content::MediaResponseCallback callback,
    blink::mojom::MediaStreamRequestResult result) {
  is_requesting_media_permission_ = false;
  std::move(callback).Run(blink::mojom::StreamDevicesSet(), result, nullptr);
  SyncEmbedderWindowActivation();
}

void GlicSidePanelUi::SyncEmbedderWindowActivation() {
  // OnBrowserDeactivated() suppresses deactivation notifications while a
  // permission prompt is showing, so the delegate may now be out of date.
  if (!tab_ || IsShowingPermissionPrompt()) {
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

bool GlicSidePanelUi::IsShowingPermissionPrompt() const {
  return is_requesting_media_permission_ || camera_permission_prompts_ > 0;
}

void GlicSidePanelUi::OnNativeFreAccepted() {
  delegate_->AcceptNativeFre();
}

bool GlicSidePanelUi::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  if (blink::IsAudioInputMediaType(type) && !IsMicSettingEnabled()) {
    return false;
  }
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

void GlicSidePanelUi::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  // `use_media_capture` is set by <input capture>, which the "+" menu's camera
  // option uses to open the device camera. Before opening it, ask the user to
  // turn on camera access for Glic if it's off, then make sure Android's CAMERA
  // permission is granted.
  if (!params.use_media_capture || !IsCameraCaptureRequest(params) ||
      !profile_ ||
      !base::FeatureList::IsEnabled(features::kGlicCameraSetting)) {
    FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                     params);
    return;
  }
  if (profile_->GetPrefs()->GetBoolean(prefs::kGlicCameraEnabled)) {
    RunCameraFileChooserIfOsPermitted(render_frame_host->GetWeakDocumentPtr(),
                                      std::move(listener), params.Clone());
    return;
  }
  MicPermissionUi* permission_ui = GetMicPermissionUi();
  if (!permission_ui) {
    listener->FileSelectionCanceled();
    return;
  }
  ui::WindowAndroid* window_android =
      content::WebContents::FromRenderFrameHost(render_frame_host)
          ->GetTopLevelNativeWindow();
  if (profile_->GetPrefs()->GetBoolean(
          prefs::kGlicCameraPermissionDialogDeclined)) {
    // The user already said no in Chrome's dialog, so point them to the camera
    // setting instead of asking again.
    permission_ui->ShowCameraDisabledSnackbar(window_android,
                                              /*open_glic_settings=*/true);
    listener->FileSelectionCanceled();
    return;
  }
  // Keep the dialog from being treated as backgrounding the panel.
  ++camera_permission_prompts_;
  permission_ui->ShowCameraPermissionDialog(
      window_android,
      WrapCameraPermissionCallback(
          std::move(listener),
          base::BindOnce(&GlicSidePanelUi::OnCameraPermissionDialogResult,
                         weak_ptr_factory_.GetWeakPtr(),
                         render_frame_host->GetWeakDocumentPtr(),
                         params.Clone())));
}

void GlicSidePanelUi::OnCameraPermissionDialogResult(
    content::WeakDocumentPtr document,
    blink::mojom::FileChooserParamsPtr params,
    scoped_refptr<content::FileSelectListener> listener,
    CameraDialogResult result) {
  if (result != CameraDialogResult::kAllowed) {
    if (result == CameraDialogResult::kDeclined) {
      profile_->GetPrefs()->SetBoolean(
          prefs::kGlicCameraPermissionDialogDeclined, true);
    }
    listener->FileSelectionCanceled();
  } else {
    PrefService* pref_service = profile_->GetPrefs();
    pref_service->SetBoolean(prefs::kGlicCameraEnabled, true);
    pref_service->ClearPref(prefs::kGlicCameraPermissionDialogDeclined);
    RunCameraFileChooserIfOsPermitted(std::move(document), std::move(listener),
                                      std::move(params));
  }
  // Last, so that a prompt started above keeps the panel from being treated
  // as backgrounded in between.
  --camera_permission_prompts_;
  SyncEmbedderWindowActivation();
}

void GlicSidePanelUi::RunCameraFileChooserIfOsPermitted(
    content::WeakDocumentPtr document,
    scoped_refptr<content::FileSelectListener> listener,
    blink::mojom::FileChooserParamsPtr params) {
  content::RenderFrameHost* render_frame_host = GetLiveFrame(document);
  MicPermissionUi* permission_ui = GetMicPermissionUi();
  if (!render_frame_host || !permission_ui) {
    listener->FileSelectionCanceled();
    return;
  }
  ui::WindowAndroid* window_android =
      content::WebContents::FromRenderFrameHost(render_frame_host)
          ->GetTopLevelNativeWindow();
  if (permission_ui->HasCameraOsPermission(window_android)) {
    FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                     *params);
    return;
  }
  if (!permission_ui->CanRequestCameraOsPermission(window_android)) {
    // Android won't show its prompt anymore (e.g. the user denied it twice),
    // so point the user to Android settings instead.
    permission_ui->ShowCameraDisabledSnackbar(window_android,
                                              /*open_glic_settings=*/false);
    listener->FileSelectionCanceled();
    return;
  }
  ++camera_permission_prompts_;
  permission_ui->RequestCameraOsPermission(
      window_android,
      WrapCameraPermissionCallback(
          std::move(listener),
          base::BindOnce(&GlicSidePanelUi::OnCameraOsPermissionResult,
                         weak_ptr_factory_.GetWeakPtr(), std::move(document),
                         std::move(params))));
}

void GlicSidePanelUi::OnCameraOsPermissionResult(
    content::WeakDocumentPtr document,
    blink::mojom::FileChooserParamsPtr params,
    scoped_refptr<content::FileSelectListener> listener,
    bool granted) {
  --camera_permission_prompts_;
  SyncEmbedderWindowActivation();
  content::RenderFrameHost* render_frame_host = GetLiveFrame(document);
  if (!granted || !render_frame_host) {
    listener->FileSelectionCanceled();
    return;
  }
  FileSelectHelper::RunFileChooser(render_frame_host, std::move(listener),
                                   *params);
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
