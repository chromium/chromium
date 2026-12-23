// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/pwc/privileged_web_contents.h"

#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/pwc/pwc_api_binder.h"
#include "chrome/browser/pwc/pwc_content_settings_policy.h"
#include "chrome/common/chrome_features.h"
#include "components/back_forward_cache/back_forward_cache_disable.h"
#include "components/back_forward_cache/disabled_reason_id.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/referrer.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace pwc {

namespace {

void PostMediaAccessRejection(content::MediaResponseCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](content::MediaResponseCallback cb) {
            std::move(cb).Run(
                blink::mojom::StreamDevicesSet(),
                blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED,
                /*ui=*/nullptr);
          },
          std::move(callback)));
}

// Wraps a FileSelectListener to ensure FileSelectionCanceled() is invoked if
// the embedder delegate drops the listener without calling either
// FileSelected() or FileSelectionCanceled(), preventing renderer-side IPC
// hangs.
class ScopedFileSelectListener : public content::FileSelectListener {
 public:
  explicit ScopedFileSelectListener(
      scoped_refptr<content::FileSelectListener> listener)
      : listener_(std::move(listener)) {}

  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    if (!called_ && listener_) {
      called_ = true;
      listener_->FileSelected(std::move(files), base_dir, mode);
    }
  }

  void FileSelectionCanceled() override {
    if (!called_ && listener_) {
      called_ = true;
      listener_->FileSelectionCanceled();
    }
  }

 protected:
  ~ScopedFileSelectListener() override {
    if (!called_ && listener_) {
      listener_->FileSelectionCanceled();
    }
  }

 private:
  scoped_refptr<content::FileSelectListener> listener_;
  bool called_ = false;
};
// Marks a WebContents as belonging to a PrivilegedWebContents and links back to
// it. Attached for the whole lifetime of the WebContents. The
// PrivilegedWebContents either owns the WebContents or, in a tab strip, is
// owned by this object, so the back-pointer never dangles.
class PrivilegedWebContentsHolder
    : public content::WebContentsUserData<PrivilegedWebContentsHolder> {
 public:
  ~PrivilegedWebContentsHolder() override = default;

  PrivilegedWebContents* privileged_web_contents() { return pwc_; }

  void SetOwnedPwc(std::unique_ptr<PrivilegedWebContents> pwc) {
    CHECK_EQ(pwc.get(), pwc_.get());
    owned_pwc_ = std::move(pwc);
  }
  std::unique_ptr<PrivilegedWebContents> TakeOwnedPwc() {
    return std::move(owned_pwc_);
  }

 private:
  friend class content::WebContentsUserData<PrivilegedWebContentsHolder>;

  PrivilegedWebContentsHolder(content::WebContents* web_contents,
                              PrivilegedWebContents* pwc)
      : content::WebContentsUserData<PrivilegedWebContentsHolder>(
            *web_contents),
        pwc_(pwc) {}

  // Set only while the WebContents is in a tab strip. Declared before `pwc_`,
  // so that it is destroyed after it.
  std::unique_ptr<PrivilegedWebContents> owned_pwc_;
  const raw_ptr<PrivilegedWebContents> pwc_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(PrivilegedWebContentsHolder);

}  // namespace

// static
std::unique_ptr<PrivilegedWebContents> PrivilegedWebContents::Create(
    PrivilegedComponent component,
    content::BrowserContext* browser_context,
    std::unique_ptr<PwcPolicyDelegate> policy_delegate,
    const PwcCreateOptions& options) {
  CHECK(browser_context);
  CHECK(policy_delegate);
  // Not std::make_unique: the constructor is private.
  return base::WrapUnique(new PrivilegedWebContents(
      component, browser_context, std::move(policy_delegate), options));
}

// static
PrivilegedWebContents* PrivilegedWebContents::FromWebContents(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  auto* holder = PrivilegedWebContentsHolder::FromWebContents(web_contents);
  return holder ? holder->privileged_web_contents() : nullptr;
}

// static
std::unique_ptr<content::WebContents> PrivilegedWebContents::ReleaseToTab(
    std::unique_ptr<PrivilegedWebContents> pwc) {
  CHECK(base::FeatureList::IsEnabled(features::kAgentsPwcPanes));
  CHECK(pwc);
  CHECK(pwc->component() == PrivilegedComponent::kAgent);
  CHECK(!pwc->embedder_delegate_);
  std::unique_ptr<content::WebContents> web_contents =
      std::move(pwc->owned_web_contents_);
  CHECK(web_contents);
  web_contents->SetDelegate(nullptr);
  PrivilegedWebContentsHolder::FromWebContents(web_contents.get())
      ->SetOwnedPwc(std::move(pwc));
  return web_contents;
}

// static
std::unique_ptr<PrivilegedWebContents> PrivilegedWebContents::TakeFromTab(
    std::unique_ptr<content::WebContents> web_contents) {
  auto* holder =
      PrivilegedWebContentsHolder::FromWebContents(web_contents.get());
  CHECK(holder);
  std::unique_ptr<PrivilegedWebContents> pwc = holder->TakeOwnedPwc();
  CHECK(pwc);
  web_contents->SetDelegate(pwc.get());
  pwc->owned_web_contents_ = std::move(web_contents);
  return pwc;
}

// static
bool PrivilegedWebContents::IsReleasedToTab(
    content::WebContents* web_contents) {
  PrivilegedWebContents* pwc = FromWebContents(web_contents);
  return pwc && !pwc->owned_web_contents_;
}

// static
content::OpenURLParams PrivilegedWebContents::CreateUnrelatedWindowParams(
    content::RenderFrameHost& opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewPopup:
    case ui::mojom::WindowOpenDisposition::kNewWindow:
      break;
    default:
      disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
      break;
  }
  content::OpenURLParams params(target_url, content::Referrer(), disposition,
                                ui::PAGE_TRANSITION_LINK,
                                /*is_renderer_initiated=*/true);
  params.initiator_origin = initiator_origin;
  // Some commands, such as opening selected text as a URL, use another origin
  // because the page didn't choose the URL. Don't attribute those to it.
  if (initiator_origin == opener.GetLastCommittedOrigin()) {
    params.initiator_frame_token = opener.GetFrameToken();
    params.initiator_process_id = opener.GetProcess()->GetDeprecatedID();
    params.initiator_navigation_state =
        opener.GetCurrentInitiatorNavigationState();
  }
  params.user_gesture = user_gesture;
  return params;
}

// static
std::optional<content::PermissionResult>
PrivilegedWebContents::GetPermissionStatus(
    content::RenderFrameHost* render_frame_host,
    ContentSettingsType type) {
  if (!render_frame_host) {
    return std::nullopt;
  }
  auto* web_contents =
      content::WebContents::FromRenderFrameHost(render_frame_host);
  auto* pwc = FromWebContents(web_contents);
  if (!pwc) {
    return std::nullopt;
  }
  // PWC only grants elevated permissions to its primary main frame.
  if (!pwc->IsPrimaryMainFrame(render_frame_host)) {
    return content::PermissionResult(
        blink::mojom::PermissionStatus::DENIED,
        content::PermissionStatusSource::FEATURE_POLICY);
  }
  // Must be an allowed capability origin under PwcComponentPolicy.
  if (!pwc->policy().IsCapabilityOrigin(
          render_frame_host->GetLastCommittedOrigin())) {
    return content::PermissionResult(
        blink::mojom::PermissionStatus::DENIED,
        content::PermissionStatusSource::FEATURE_POLICY);
  }
  PwcContentSettingPolicy policy = GetPwcContentSettingPolicy(type);
  switch (policy) {
    case PwcContentSettingPolicy::kDelegated:
      if (pwc->permission_delegate_) {
        auto result = pwc->permission_delegate_->GetPermissionStatus(
            render_frame_host, type);
        if (result.has_value()) {
          return result;
        }
      }
      // Unhandled permission types default to DENIED to prevent ambient
      // HostContentSettingsMap tab permissions from leaking into the PWC.
      return content::PermissionResult(
          blink::mojom::PermissionStatus::DENIED,
          content::PermissionStatusSource::FEATURE_POLICY);

    case PwcContentSettingPolicy::kBlocked:
      return content::PermissionResult(
          blink::mojom::PermissionStatus::DENIED,
          content::PermissionStatusSource::FEATURE_POLICY);
  }
}

PrivilegedWebContents::PrivilegedWebContents(
    PrivilegedComponent component,
    content::BrowserContext* browser_context,
    std::unique_ptr<PwcPolicyDelegate> policy_delegate,
    const PwcCreateOptions& options)
    : policy_(component, std::move(policy_delegate), options.isolation_key),
      bridge_(std::make_unique<PwcApiBinder>()) {
  // No StoragePartitionConfig override: the WebContents lives in the
  // profile's default partition so the component shares the live cookie jar.
  content::WebContents::CreateParams params(browser_context);
  params.initially_hidden = options.initially_hidden;
  params.desired_renderer_state =
      content::WebContents::CreateParams::kNoRendererProcess;
  content::WebContents::PrivilegedParams privileged_params;
  privileged_params.feature_id = policy_.content_feature_id();
  privileged_params.disallow_service_worker_control =
      policy_.disallow_service_worker_control();
  privileged_params.disallow_shared_workers = policy_.disallow_shared_workers();
  params.privileged_params = privileged_params;

  owned_web_contents_ = content::WebContents::Create(params);
  web_contents_ = owned_web_contents_.get();
  PrivilegedWebContentsHolder::CreateForWebContents(web_contents_.get(), this);
  web_contents_->SetDelegate(this);
  Observe(web_contents_.get());
}

PrivilegedWebContents::~PrivilegedWebContents() {
  if (!owned_web_contents_) {
    // The WebContents was in a tab. It owns `this`, and is already mostly
    // destroyed.
    return;
  }
  owned_web_contents_->SetDelegate(nullptr);
  web_contents_ = nullptr;
  owned_web_contents_.reset();
}

content::KeyboardEventProcessingResult
PrivilegedWebContents::EmbedderDelegate::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  return content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool PrivilegedWebContents::EmbedderDelegate::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  return false;
}

void PrivilegedWebContents::EmbedderDelegate::ContentsZoomChange(bool zoom_in) {
}

void PrivilegedWebContents::EmbedderDelegate::
    DidChangeCloseSignalInterceptStatus() {}

void PrivilegedWebContents::EmbedderDelegate::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  PostMediaAccessRejection(std::move(callback));
}

bool PrivilegedWebContents::EmbedderDelegate::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  return false;
}

void PrivilegedWebContents::EmbedderDelegate::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  if (listener) {
    listener->FileSelectionCanceled();
  }
}

bool PrivilegedWebContents::EmbedderDelegate::CanDragEnter(
    content::WebContents* source,
    const content::DropData& data,
    blink::DragOperationsMask operations_allowed) {
  return false;
}

void PrivilegedWebContents::EmbedderDelegate::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    content::WebContents* contents) {}

void PrivilegedWebContents::EmbedderDelegate::ResizeDueToAutoResize(
    content::WebContents* source,
    const gfx::Size& new_size) {}

bool PrivilegedWebContents::EmbedderDelegate::HandleWindowCreation(
    content::RenderFrameHost* opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  return false;
}

content::PreloadingEligibility PrivilegedWebContents::IsPrerender2Supported(
    content::WebContents& web_contents,
    content::PreloadingTriggerType trigger_type) {
  // Never prerender inside a PrivilegedWebContents. See the header for why.
  // Note this also matches the WebContentsDelegate default, but is stated
  // explicitly so the security property does not depend on the default.
  return content::PreloadingEligibility::kPreloadingUnsupportedByWebContents;
}

content::WebContents* PrivilegedWebContents::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (source != web_contents_.get() || !embedder_delegate_) {
    return nullptr;
  }
  content::RenderFrameHost* rfh = nullptr;
  if (params.initiator_frame_token.has_value()) {
    rfh = content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            params.initiator_process_id, params.initiator_frame_token.value()));
  } else {
    rfh = content::RenderFrameHost::FromID(params.source_render_process_id,
                                           params.source_render_frame_id);
  }
  if (!rfh ||
      content::WebContents::FromRenderFrameHost(rfh) != web_contents_.get()) {
    return nullptr;
  }

  // Sanitize `user_gesture` unless the navigation was created by the browser
  // for a context menu command (`FrameHost::OpenURL` does not validate or
  // consume renderer-supplied `user_gesture`).
  const bool requires_activation_check =
      params.is_renderer_initiated || !params.started_from_context_menu;
  bool user_gesture = params.user_gesture;
  if (requires_activation_check && user_gesture &&
      !HasUnconsumedUserActivation(rfh)) {
    user_gesture = false;
  }

  const url::Origin initiator_origin =
      params.initiator_origin.value_or(rfh->GetLastCommittedOrigin());
  const content::GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();
  base::WeakPtr<PrivilegedWebContents> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  blink::mojom::WindowFeatures features;
  if (embedder_delegate_->HandleWindowCreation(
          rfh, params.url, params.disposition, features, user_gesture,
          initiator_origin) &&
      weak_this && requires_activation_check && user_gesture) {
    if (auto* live_rfh = content::RenderFrameHost::FromID(rfh_id)) {
      ConsumeUserActivation(live_rfh);
    }
  }
  return nullptr;
}

content::WebContents* PrivilegedWebContents::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // Related-window creation is denied for privileged content
  // (ChromeContentBrowserClient::CanCreateWindow), so a new WebContents should
  // never be handed to this delegate. Drop it loudly if it ever is.
  NOTREACHED();
}

content::KeyboardEventProcessingResult
PrivilegedWebContents::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (source != web_contents_.get()) {
    return content::KeyboardEventProcessingResult::NOT_HANDLED;
  }

  if (embedder_delegate_) {
    return embedder_delegate_->PreHandleKeyboardEvent(source, event);
  }

  return content::KeyboardEventProcessingResult::NOT_HANDLED;
}

bool PrivilegedWebContents::HandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (embedder_delegate_) {
    return embedder_delegate_->HandleKeyboardEvent(source, event);
  }
  return false;
}

void PrivilegedWebContents::ContentsZoomChange(bool zoom_in) {
  if (embedder_delegate_) {
    embedder_delegate_->ContentsZoomChange(zoom_in);
  }
}

void PrivilegedWebContents::SetOverrideZoomLevel(
    std::optional<double> zoom_level) {
  if (override_zoom_level_ == zoom_level) {
    return;
  }
  override_zoom_level_ = zoom_level;
  if (content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame()) {
    if (content::RenderWidgetHost* rwh = rfh->GetRenderWidgetHost();
        rwh && rwh->GetView()) {
      rwh->SynchronizeVisualProperties();
    }
  }
}

std::optional<double> PrivilegedWebContents::GetOverrideZoomLevel(
    content::WebContents* source) {
  if (source != web_contents_.get()) {
    return std::nullopt;
  }
  return override_zoom_level_;
}

void PrivilegedWebContents::DidChangeCloseSignalInterceptStatus() {
  if (embedder_delegate_) {
    embedder_delegate_->DidChangeCloseSignalInterceptStatus();
  }
}

void PrivilegedWebContents::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (!IsPrimaryMainFrame(request.render_process_id, request.render_frame_id)) {
    PostMediaAccessRejection(std::move(callback));
    return;
  }

  if (!embedder_delegate_) {
    PostMediaAccessRejection(std::move(callback));
    return;
  }

  // Wrap the callback to ensure it is always invoked even if an embedder
  // delegate drops it, preventing renderer-side IPC hangs.
  auto safe_callback = mojo::WrapCallbackWithDefaultInvokeCallbackIfNotRun(
      std::move(callback), base::BindOnce(&PostMediaAccessRejection));
  embedder_delegate_->RequestMediaAccessPermission(web_contents, request,
                                                   std::move(safe_callback));
}

bool PrivilegedWebContents::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  // PrivilegedWebContents only permits media access on the primary main frame
  // belonging to this WebContents.
  if (!IsPrimaryMainFrame(render_frame_host)) {
    return false;
  }
  if (embedder_delegate_) {
    return embedder_delegate_->CheckMediaAccessPermission(
        render_frame_host, security_origin, type);
  }
  return false;
}

void PrivilegedWebContents::RunFileChooser(
    content::RenderFrameHost* render_frame_host,
    scoped_refptr<content::FileSelectListener> listener,
    const blink::mojom::FileChooserParams& params) {
  if (!IsPrimaryMainFrame(render_frame_host)) {
    if (listener) {
      listener->FileSelectionCanceled();
    }
    return;
  }

  if (!embedder_delegate_) {
    if (listener) {
      listener->FileSelectionCanceled();
    }
    return;
  }

  // Wrap the listener to ensure FileSelectionCanceled() is always invoked if an
  // embedder delegate drops it, preventing renderer-side IPC hangs.
  scoped_refptr<content::FileSelectListener> scoped_listener =
      base::MakeRefCounted<ScopedFileSelectListener>(std::move(listener));
  embedder_delegate_->RunFileChooser(render_frame_host,
                                     std::move(scoped_listener), params);
}

bool PrivilegedWebContents::CanDragEnter(
    content::WebContents* source,
    const content::DropData& data,
    blink::DragOperationsMask operations_allowed) {
  if (source != web_contents_.get()) {
    return false;
  }

  if (embedder_delegate_) {
    return embedder_delegate_->CanDragEnter(source, data, operations_allowed);
  }

  return false;
}

void PrivilegedWebContents::DraggableRegionsChanged(
    const std::vector<blink::mojom::DraggableRegionPtr>& regions,
    content::WebContents* contents) {
  if (contents != web_contents_.get()) {
    return;
  }

  if (embedder_delegate_) {
    embedder_delegate_->DraggableRegionsChanged(regions, contents);
  }
}

void PrivilegedWebContents::ResizeDueToAutoResize(content::WebContents* source,
                                                  const gfx::Size& new_size) {
  if (source != web_contents_.get()) {
    return;
  }

  if (embedder_delegate_) {
    embedder_delegate_->ResizeDueToAutoResize(source, new_size);
  }
}

bool PrivilegedWebContents::HandleWindowCreation(
    content::RenderFrameHost* opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  const bool in_tab = !owned_web_contents_;
  if ((!embedder_delegate_ && !in_tab) || !opener ||
      content::WebContents::FromRenderFrameHost(opener) !=
          web_contents_.get()) {
    return false;
  }
  // Require real transient user activation on the `CanCreateWindow` path so
  // repeat opens cannot slip through when `user_gesture` was granted via
  // `transient_allow_popup_` or `popup_delegation_token_` (which
  // `ConsumeTransientUserActivation()` does not clear). Consume activation
  // only if the embedder handles the request so rejected calls (e.g. invalid
  // or non-HTTP(S) URLs) do not burn activation.
  const bool verified_user_gesture =
      user_gesture && opener->HasTransientUserActivation();
  const content::GlobalRenderFrameHostId opener_id = opener->GetGlobalId();
  base::WeakPtr<PrivilegedWebContents> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  const bool handled = in_tab ? OpenUnrelatedWindowFromTab(
                                    *opener, target_url, disposition,
                                    verified_user_gesture, initiator_origin)
                              : embedder_delegate_->HandleWindowCreation(
                                    opener, target_url, disposition, features,
                                    verified_user_gesture, initiator_origin);
  if (!handled) {
    return false;
  }
  if (weak_this && verified_user_gesture) {
    if (auto* live_opener = content::RenderFrameHost::FromID(opener_id)) {
      ConsumeUserActivation(live_opener);
    }
  }
  return true;
}

bool PrivilegedWebContents::OpenUnrelatedWindowFromTab(
    content::RenderFrameHost& opener,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    bool user_gesture,
    const url::Origin& initiator_origin) {
  if (policy_.new_window_policy() !=
          PwcComponentPolicy::NewWindowPolicy::kOpenAsUnrelatedTab ||
      !user_gesture || !target_url.is_valid() ||
      !target_url.SchemeIsHTTPOrHTTPS() || !web_contents_->GetDelegate()) {
    return false;
  }
  web_contents_->GetDelegate()->OpenURLFromTab(
      web_contents_,
      CreateUnrelatedWindowParams(opener, target_url, disposition, user_gesture,
                                  initiator_origin),
      /*navigation_handle_callback=*/{});
  return true;
}

bool PrivilegedWebContents::HasUnconsumedUserActivation(
    content::RenderFrameHost* rfh) const {
  if (!rfh) {
    return false;
  }
  if (rfh->HasTransientUserActivation()) {
    return true;
  }
  // Only fall back to WebContents-level recent interaction for the primary main
  // frame, where Blink's `FrameLoader::StartNavigation()` can consume transient
  // activation before sending `FrameHost::OpenURL`. Restricting this to the
  // primary main frame prevents a cross-origin subframe from reusing a
  // main-frame user click without its own transient activation.
  if (!IsPrimaryMainFrame(rfh) || !web_contents_->HasRecentInteraction()) {
    return false;
  }
  return web_contents_->GetLastInteractionTimeTicks() >
         last_consumed_interaction_time_;
}

void PrivilegedWebContents::ConsumeUserActivation(
    content::RenderFrameHost* rfh) {
  if (!rfh) {
    return;
  }
  const base::TimeTicks interaction_time =
      web_contents_->HasRecentInteraction()
          ? web_contents_->GetLastInteractionTimeTicks()
          : base::TimeTicks();
  // `ConsumeTransientUserActivation()` returns `[[nodiscard]] bool`, which may
  // already be false on the `OpenURLFromTab()` primary-main-frame fallback
  // path after Blink's `FrameLoader::StartNavigation()` consumes activation.
  std::ignore = rfh->ConsumeTransientUserActivation();
  if (interaction_time > last_consumed_interaction_time_) {
    last_consumed_interaction_time_ = interaction_time;
  }
}

bool PrivilegedWebContents::IsPrimaryMainFrame(
    content::RenderFrameHost* render_frame_host) const {
  return render_frame_host && render_frame_host->IsInPrimaryMainFrame() &&
         content::WebContents::FromRenderFrameHost(render_frame_host) ==
             web_contents_.get();
}

bool PrivilegedWebContents::IsPrimaryMainFrame(int render_process_id,
                                               int render_frame_id) const {
  return IsPrimaryMainFrame(
      content::RenderFrameHost::FromID(render_process_id, render_frame_id));
}

void PrivilegedWebContents::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // Keep every committed document out of the back-forward cache. Disabling the
  // primary main frame is sufficient: a page can only be cached if its main
  // frame and all subframes can. See the header for why. A same-document
  // navigation stays in the same RenderFrameHost, which is already disabled, so
  // there is nothing to re-disable.
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  content::BackForwardCache::DisableForRenderFrameHost(
      navigation_handle->GetRenderFrameHost(),
      back_forward_cache::DisabledReason(
          back_forward_cache::DisabledReasonId::kPrivilegedWebContents));
}

}  // namespace pwc
