// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_guest_contents_manager.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/string_escape.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_sign_in_controller.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_net_log.h"
#include "chrome/browser/glic/host/glic_guest_presentation_tracker.h"
#include "chrome/browser/glic/host/glic_panel_interaction_util.h"
#include "chrome/browser/glic/host/glic_pwc_permission_delegate.h"
#include "chrome/browser/glic/host/glic_pwc_policy_delegate.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/glic/host/glic_zoom_controller.h"
#include "chrome/browser/glic/host/guest_source.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"
#include "ui/android/view_android.h"
#include "ui/gfx/geometry/size_conversions.h"
#endif

namespace glic {

// Default-enabled platforms: all (security interstitial handling for the Glic
// guest).
BASE_FEATURE(kGlicShowSecurityInterstitials, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

std::u16string GetBootstrapScript() {
  static constexpr char kBootstrapScriptTemplate[] = R"js(
(function() {
window.__glic_bootstrap_active = true;
const source = $1;
const ping = () => {
  if (!window.__glic_bootstrap_active) return;
  try {
    window.dispatchEvent(new MessageEvent('message', {
      data: { type: 'glic-bootstrap', glicApiSource: source },
      origin: 'chrome://glic',
      source: window
    }));
  } catch (e) {
    console.error('[Glic Bootstrap Error]', e);
  }
  if (!window.__glic_bootstrap_active) return;
  setTimeout(ping, 50);
};

document.addEventListener('DOMContentLoaded', ping, { once: true });
document.addEventListener('readystatechange', ping);

ping();
})();
)js";

  std::string guest_source = GetGuestAPISource();
  std::string escaped_source = base::GetQuotedJSONString(guest_source);
  std::string js = base::ReplaceStringPlaceholders(
      kBootstrapScriptTemplate, {std::move(escaped_source)}, nullptr);
  return base::UTF8ToUTF16(js);
}

// Classifies URLs into GuestPageType.
// Reverse proxy authentication paths (e.g. `/_up` or `/_up/...`) and SSO
// login endpoints are classified as kLogin so the guest WebContents is
// displayed directly to the user to authenticate rather than triggering
// an error overlay or treating them as a broken web client.
mojom::GuestPageType GetGuestPageType(const GURL& url) {
  if (IsAdminBlockedUrl(url)) {
    return mojom::GuestPageType::kDisabledByAdmin;
  }
  const std::string_view path = url.path();
  if (url.DomainIs("login.corp.google.com") ||
      url.DomainIs("accounts.google.com") ||
      url.DomainIs("accounts.googlers.com") ||
      url.DomainIs("gaiastaging.corp.google.com") || path == "/_up" ||
      path.starts_with("/_up/")) {
    return mojom::GuestPageType::kLogin;
  }
  if (path.starts_with("/sorry/")) {
    return mojom::GuestPageType::kGuestError;
  }
  return mojom::GuestPageType::kRegular;
}

// LINT.IfChange(GlicWebviewExitReason)
enum class GlicWebviewExitReason {
  kNormal = 0,
  kAbnormal = 1,
  kCrashed = 2,
  kKilled = 3,
  kOomKilled = 4,
  kOom = 5,
  kFailedToLaunch = 6,
  kIntegrityFailure = 7,
  kUnknown = 8,
  kMaxValue = kUnknown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWebviewExitReason)

GlicWebviewExitReason TerminationStatusToExitReason(
    base::TerminationStatus status) {
  switch (status) {
    case base::TERMINATION_STATUS_NORMAL_TERMINATION:
      return GlicWebviewExitReason::kNormal;
    case base::TERMINATION_STATUS_ABNORMAL_TERMINATION:
      return GlicWebviewExitReason::kAbnormal;
    case base::TERMINATION_STATUS_PROCESS_CRASHED:
      return GlicWebviewExitReason::kCrashed;
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED:
      return GlicWebviewExitReason::kKilled;
    case base::TERMINATION_STATUS_OOM:
      return GlicWebviewExitReason::kOom;
    case base::TERMINATION_STATUS_LAUNCH_FAILED:
      return GlicWebviewExitReason::kFailedToLaunch;
#if BUILDFLAG(IS_WIN)
    case base::TERMINATION_STATUS_INTEGRITY_FAILURE:
      return GlicWebviewExitReason::kIntegrityFailure;
#endif
    default:
      return GlicWebviewExitReason::kUnknown;
  }
}

}  // namespace

bool GuestError::is_transient() const {
  switch (panel_type) {
    case mojom::ErrorPanelType::kOffline:
    case mojom::ErrorPanelType::kError:
    case mojom::ErrorPanelType::kUnavailable:
      return true;
    case mojom::ErrorPanelType::kIneligibleAccount:
    case mojom::ErrorPanelType::kDisabledByAdmin:
    case mojom::ErrorPanelType::kDisabledByAdminWithLink:
    case mojom::ErrorPanelType::kSignIn:
    case mojom::ErrorPanelType::kLocationMismatch:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeic:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicPriorUser:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGemini:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToOtherGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeminiToGeic:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToGemini:
    case mojom::ErrorPanelType::kProviderSwitchNoticeGeicToOtherGeic:
    case mojom::ErrorPanelType::kAssistantChoice:
    case mojom::ErrorPanelType::kPendingProviderChangeGeminiToGeicUserInitiated:
    case mojom::ErrorPanelType::kPendingProviderChangeGeicToGeminiUserInitiated:
      return false;
  }
}

class GlicGuestContentsManager::Metrics {
 public:
  Metrics() = default;
  ~Metrics() = default;

  void OnWebClientInitialized() {
    if (guest_client_type_.has_value()) {
      // Justification: GEiC-only metric recording which GE web client
      // initialized in the side panel; consumer Glic does not emit it, so
      // provider splitting via GlicMetricReporter does not apply.
      base::UmaHistogramEnumeration("Geic.GuestClient", *guest_client_type_);
      guest_client_type_.reset();
    }
  }

  void OnGuestContentsAttached() {
    guest_client_type_.reset();
    latched_guest_client_type_.reset();
  }

  void OnGuestNavigation(mojom::GuestPageType page_type,
                         bool is_api_allowed,
                         Profile* profile = nullptr,
                         const GURL& committed_url = GURL()) {
    if (page_type != mojom::GuestPageType::kRegular || !is_api_allowed) {
      has_error_or_crash_ = true;
      // Pre-connect `kOriginBlocked` cancels only the blocked navigation and
      // leaves the regular GE document live to recover and initialize later.
      if (page_type != mojom::GuestPageType::kOriginBlocked) {
        guest_client_type_.reset();
      }
      return;
    }
    guest_client_type_ = ResolveAndLatchGuestClientType(profile, committed_url);
  }

  void OnProcessGone(base::TerminationStatus status) {
    has_error_or_crash_ = true;
    // Justification: Glic.Contents.WebClientCrash.ExitReason is an existing
    // unsplit histogram (not split by provider).
    base::UmaHistogramEnumeration("Glic.Contents.WebClientCrash.ExitReason",
                                  TerminationStatusToExitReason(status));
    if (status != base::TERMINATION_STATUS_NORMAL_TERMINATION) {
      base::RecordAction(base::UserMetricsAction("GlicSessionWebClientCrash"));
    }
  }

  void MaybeRecordTimeToWarmed() {
    if (has_recorded_time_to_warmed_ || has_error_or_crash_) {
      return;
    }
    has_recorded_time_to_warmed_ = true;
    base::TimeDelta duration = base::TimeTicks::Now() - creation_time_;
    // Justification: Glic.Contents.TimeToWarmed is an existing unsplit
    // histogram (not split by provider).
    base::UmaHistogramCustomTimes("Glic.Contents.TimeToWarmed", duration,
                                  base::Milliseconds(1), base::Seconds(60), 50);
  }

 private:
  std::optional<geic::GeicGuestClientType> ResolveAndLatchGuestClientType(
      Profile* profile,
      const GURL& committed_url) {
    if (!profile) {
      return std::nullopt;
    }
    const GeicSpec* geic = GetGlicProviderSpec(profile).GetGeicSpec();
    if (!geic) {
      return std::nullopt;
    }
    const geic::GeicGuestUrl* guest_url = geic->GetGeicGuestUrl();
    if (!guest_url) {
      return std::nullopt;
    }
    geic::GeicGuestClientType client_type =
        guest_url->GetClientTypeForNavigation(committed_url);
    if (guest_url->IsBareRoot()) {
      if (client_type == geic::GeicGuestClientType::kClassic ||
          client_type == geic::GeicGuestClientType::kGeminiAgent) {
        latched_guest_client_type_ = client_type;
      } else if (latched_guest_client_type_.has_value()) {
        client_type = *latched_guest_client_type_;
      }
    }
    return client_type;
  }

  const base::TimeTicks creation_time_ = base::TimeTicks::Now();
  bool has_recorded_time_to_warmed_ = false;
  bool has_error_or_crash_ = false;
  // Resolved client type from the last regular, API-allowed cross-document
  // primary navigation; emitted once when the web client initializes.
  std::optional<geic::GeicGuestClientType> guest_client_type_;
  // Latches the most recent recognized value (Classic or GeminiAgent) for a
  // bare-root GEiC config across reloads in the same guest whose committed URL
  // no longer carries `/side-panel`.
  std::optional<geic::GeicGuestClientType> latched_guest_client_type_;
};

GlicGuestContentsManager::GlicGuestContentsManager(
    Profile* profile,
    bool initially_hidden,
    GlicWebContentsManager& owner)
    : metrics_(std::make_unique<Metrics>()),
      guest_presentation_tracker_(
          std::make_unique<GlicGuestPresentationTracker>()),
      profile_(profile),
      privileged_guest_contents_(pwc::PrivilegedWebContents::Create(
          pwc::PrivilegedComponent::kGlic,
          profile,
          std::make_unique<GlicPwcPolicyDelegate>(profile),
          {.initially_hidden = initially_hidden})),
      zoom_controller_(std::make_unique<GlicZoomController>(
          privileged_guest_contents_.get(),
          profile ? profile->GetPrefs() : nullptr,
          base::BindRepeating(&GlicGuestContentsManager::OnZoomLevelChange,
                              base::Unretained(this)))) {
  CHECK(privileged_guest_contents_);
  privileged_guest_contents_->SetPermissionDelegate(
      std::make_unique<GlicPwcPermissionDelegate>(profile));
  content::WebContents* guest = privileged_guest_contents_->web_contents();
  CHECK(guest);

  SetProfileColorProviderSource(profile, guest);

  SkColor glic_bg_color =
      GetGlicBackgroundColor(profile, guest->GetColorProvider());
  guest->SetPageBaseBackgroundColor(glic_bg_color);
#if !BUILDFLAG(IS_ANDROID)
  views::WebContentsSetBackgroundColor::CreateForWebContentsWithColor(
      guest, glic_bg_color);
#endif
  if (guest->GetRenderWidgetHostView()) {
    guest->GetRenderWidgetHostView()->SetBackgroundColor(glic_bg_color);
  }

  PrepareGlicGuestWebContents(*guest, owner);
  AttachGuestContents(guest);
}

GlicGuestContentsManager::GlicGuestContentsManager()
    : metrics_(std::make_unique<Metrics>()),
      guest_presentation_tracker_(
          std::make_unique<GlicGuestPresentationTracker>()) {}

GlicGuestContentsManager::~GlicGuestContentsManager() {
  // Stop timers and stop observing the guest WebContents before tearing down
  // the connection and owned `PrivilegedWebContents`, since destroying
  // `privileged_guest_contents_` aborts any in-flight navigation and
  // synchronously fires `DidFinishNavigation()`.
  loading_timer_.Stop();
  ObservePrimaryContents(nullptr);
  // Tear down the connection before `privileged_guest_contents_` and before
  // member destructors run, since `~GlicWebClientHandler()` notifies
  // `OnWebClientStateChanged(kUninitialized)`.
  actuation_state_subscription_ = {};
  awaiting_response_subscription_ = {};
  connection_.ShutDown();
  guest_capture_runner_.RunAndReset();
  awaiting_response_capture_runner_.RunAndReset();
#if BUILDFLAG(IS_ANDROID)
  if (privileged_guest_contents_ &&
      privileged_guest_contents_->web_contents() &&
      base::FeatureList::IsEnabled(features::kGlicAndroidOffscreenRendering)) {
    offscreen_rendering::StopOffscreenRenderingForWebContents(
        privileged_guest_contents_->web_contents());
  }
#endif
  zoom_controller_.reset();
  privileged_guest_contents_.reset();
}

void GlicGuestContentsManager::Load() {
  loading_timer_.Stop();
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  SetGuestStatus(GuestStatus::Loading());
  if (!self || !web_contents() || !profile_) {
    return;
  }
  ApplySize(gfx::Size());
  GURL guest_url = GetGuestURL(profile_);
  net_log::LogDummyNetworkRequestForTrafficAnnotation(guest_url);
  web_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(guest_url));
}

void GlicGuestContentsManager::ApplySize(const gfx::Size& fallback_size) {
  if (!fallback_size.IsEmpty()) {
    cached_size_ = fallback_size;
  }
  if (!web_contents()) {
    return;
  }
  gfx::Size target_size;
  if (host_) {
    target_size = host_->instance().GetPanelSize();
    if (!target_size.IsEmpty()) {
      cached_size_ = target_size;
    }
  }
  if (target_size.IsEmpty()) {
    target_size = cached_size_;
  }
  if (target_size.IsEmpty() &&
      (base::FeatureList::IsEnabled(features::kGlicGuestInitialSize) ||
       features::IsGlicNativeLoadingPlaceholderEnabled())) {
    // Give the guest WebContents a non-zero initial viewport while warming in
    // the background (or while native loading skips overlay WebContents
    // creation) so Blink layout, ResizeObserver/IntersectionObserver callbacks,
    // and async UI island hydration complete before the panel swaps to guest.
    // The exact dimensions are not critical as long as the viewport is
    // non-empty; 384x675 DIPs matches the default side panel width and lands in
    // the same narrow-column CSS breakpoint (~352-412 DIPs) used across desktop
    // side panel, floaty, and Android surfaces.
    target_size = gfx::Size(384, 675);
  }
  if (target_size.IsEmpty()) {
    return;
  }
#if BUILDFLAG(IS_ANDROID)
  if (gfx::NativeView native_view = web_contents()->GetNativeView()) {
    gfx::Size size_px =
        gfx::ScaleToCeiledSize(target_size, native_view->GetDipScale());
    native_view->OnSizeChanged(size_px.width(), size_px.height());
    native_view->OnPhysicalBackingSizeChanged(size_px);
  }
#else
  // Resize the WebContentsView container bounds (and any active
  // RenderWidgetHostView). Sizing the WebContentsView before
  // `LoadURLWithParams()` ensures `WebContentsImpl::GetSizeForMainFrame()`
  // returns `target_size` when creating both the initial RenderWidgetHostView
  // and any speculative RenderWidgetHostView (e.g. for
  // Cross-Origin-Opener-Policy or RenderDocument swaps), so the renderer never
  // observes a 0x0 viewport.
  web_contents()->Resize(gfx::Rect(target_size));
  if (content::RenderWidgetHostView* rwhv =
          web_contents()->GetRenderWidgetHostView()) {
    rwhv->SetSize(target_size);
  }
#endif
  // While the overlay is shown, the guest is not attached to a view, so mark it
  // visible to let it load and render at full priority.
  if (is_visible_) {
    web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  }
}

void GlicGuestContentsManager::SetVisibility(content::Visibility visibility) {
  const bool was_visible = is_visible_;
  is_visible_ = (visibility == content::Visibility::VISIBLE);
  if (web_contents()) {
    web_contents()->UpdateWebContentsVisibility(visibility);
  }
  if (is_visible_ && !was_visible) {
    // Grant the full visible loading duration when transitioning to visible.
    loading_timer_.Stop();
    UpdateLoadingTimer();
  }
}

bool GlicGuestContentsManager::IsCrashed() const {
  return web_contents() && web_contents()->IsCrashed();
}

void GlicGuestContentsManager::StartBootstrap() {
  if (!profile_ || GetGlicProviderSpec(profile_).SupportsApiBundleResource()) {
    return;
  }
  if (!web_contents() || !web_contents()->GetPrimaryMainFrame()) {
    return;
  }
  web_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      GetBootstrapScript(), base::NullCallback(),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GlicGuestContentsManager::StopBootstrap() {
  if (!profile_ || GetGlicProviderSpec(profile_).SupportsApiBundleResource()) {
    return;
  }
  if (!web_contents() || !web_contents()->GetPrimaryMainFrame()) {
    return;
  }
  static constexpr char16_t kStopScript[] =
      u"window.__glic_bootstrap_active = false;";
  web_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      kStopScript, base::NullCallback(), ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void GlicGuestContentsManager::SetBlocked(bool blocked) {
  is_blocked_ = blocked;
  if (is_blocked_) {
    StopBootstrap();
    loading_timer_.Stop();
    SetGuestStatus(GuestStatus::Loading());
  } else {
    UpdateLoadingTimer();
  }
}

void GlicGuestContentsManager::ShowGuestForError() {
  StopBootstrap();
  loading_timer_.Stop();
  SetGuestStatus(GuestStatus::Direct(GuestState::kGuestError));
}

void GlicGuestContentsManager::SetGuestError(mojom::ErrorPanelType panel_type,
                                             ClientLoadError error) {
  GuestError next{panel_type, std::move(error)};
  if (HasNonTransientGuestError() && next.is_transient()) {
    return;
  }
  StopBootstrap();
  loading_timer_.Stop();
  SetGuestStatus(GuestStatus::Failed(next.panel_type, std::move(next.error)));
}

void GlicGuestContentsManager::ClearGuestError() {
  if (!guest_status_->error) {
    return;
  }
  SetGuestStatus(GuestStatus::Loading());
}

void GlicGuestContentsManager::OnActuationStateChanged(
    GlicActuationState state) {
  if (state == GlicActuationState::kNone || !web_contents()) {
    guest_capture_runner_.RunAndReset();
  } else if (!guest_capture_runner_) {
    guest_capture_runner_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/true,
        /*is_activity=*/true);
  }
  if (web_contents()) {
    GlicPerfTraitsTracker::GetInstance()->NotifyActuationStateChanged(
        web_contents(), state);
  }
}

void GlicGuestContentsManager::OnAwaitingResponseChanged(
    bool awaiting_response) {
  if (!awaiting_response || !web_contents()) {
    awaiting_response_capture_runner_.RunAndReset();
    return;
  }
  if (!awaiting_response_capture_runner_) {
    awaiting_response_capture_runner_ = web_contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
        /*is_activity=*/true);
  }
}

void GlicGuestContentsManager::Zoom(mojom::ZoomAction zoom_action,
                                    ZoomSource source) {
  if (zoom_controller_) {
    zoom_controller_->Zoom(zoom_action, source);
  }
}

void GlicGuestContentsManager::OnZoomLevelChange() {
  if (host_) {
    host_->instance_metrics().OnZoomLevelChange();
  }
}

void GlicGuestContentsManager::AttachGuestContentsForTesting(
    content::WebContents* guest_contents) {
  AttachGuestContents(guest_contents);
}

void GlicGuestContentsManager::AttachToHost(Host* host) {
  CHECK(!host_);
  CHECK(host);
  host_ = host;
  if (web_contents()) {
    SetHostForGuest(*web_contents(), host);
  }
  connection_.AttachToHost(host);
  guest_presentation_tracker_->OnAttachedToHost(host->instance_metrics());
  if (auto* task_manager = host->instance().GetActorTaskManager()) {
    actuation_state_subscription_ = task_manager->actuation_state().AddObserver(
        this, &GlicGuestContentsManager::OnActuationStateChanged);
    if (*task_manager->actuation_state() != GlicActuationState::kNone) {
      OnActuationStateChanged(*task_manager->actuation_state());
    }
  }
  awaiting_response_subscription_ =
      host->instance_delegate().awaiting_response().AddObserverAndNotify(
          this, &GlicGuestContentsManager::OnAwaitingResponseChanged);
}

void GlicGuestContentsManager::AttachGuestContents(
    content::WebContents* guest_contents) {
  CHECK(guest_contents);
  DVLOG(1) << "Glic [GuestContentsManager] AttachGuestContents "
           << guest_contents;
  connection_.CancelPendingDisconnect();
  blocked_navigation_ids_.clear();
  consecutive_guest_canonicalizations_ = 0;
  guest_load_stage_ = GuestLoadStage::kNotStarted;
  last_committed_page_type_.reset();
  metrics_->OnGuestContentsAttached();
  guest_status_.Set(GuestStatus::Loading());
  if (base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    // Ensure SecurityInterstitialTabHelper is registered as a
    // WebContentsObserver before GlicGuestContentsManager so its
    // DidFinishNavigation runs first to update committed interstitial state.
    security_interstitials::SecurityInterstitialTabHelper::CreateForWebContents(
        guest_contents);
  }
  ObservePrimaryContents(guest_contents);
  guest_presentation_tracker_->ObserveGuestContents(*guest_contents);
}

bool GlicGuestContentsManager::HasNonTransientGuestError() const {
  return guest_status_->error.has_value() &&
         !guest_status_->error->is_transient();
}

void GlicGuestContentsManager::SetGuestStatus(GuestStatus status) {
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  guest_status_.Set(std::move(status));
  if (self) {
    UpdateLoadingTimer();
  }
}

void GlicGuestContentsManager::UpdateLoadingTimer() {
  if (guest_status_->is_loading() && !is_blocked_ && profile_) {
    if (!loading_timer_.IsRunning()) {
      loading_timer_.Start(FROM_HERE, GetMaxLoadingTime(), this,
                           &GlicGuestContentsManager::OnLoadingTimeout);
    }
  } else {
    loading_timer_.Stop();
  }
}

void GlicGuestContentsManager::OnLoadingTimeout() {
  const ClientLoadErrorReason reason = ReasonForClientLoadTimeout();
  if (!is_visible_ && web_contents()) {
    web_contents()->Stop();
  }
  SetGuestError(mojom::ErrorPanelType::kError, {.reason = reason});
}

ClientLoadErrorReason
GlicGuestContentsManager::ReasonForClientLoadTimeoutForTesting() const {
  return ReasonForClientLoadTimeout();
}

ClientLoadErrorReason GlicGuestContentsManager::ReasonForClientLoadTimeout()
    const {
  switch (guest_load_stage_) {
    case GuestLoadStage::kNavigationInProgress:
      return ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress;
    case GuestLoadStage::kNavigationNotCommitted:
      return ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted;
    case GuestLoadStage::kCommittedRegularBeforeOnload:
      return ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload;
    case GuestLoadStage::kCommittedRegularAfterOnload:
      return ClientLoadErrorReason::kClientLoadTimeoutAfterOnload;
    case GuestLoadStage::kNotStarted:
    case GuestLoadStage::kCommittedNonRegularOrDisallowed:
      return ClientLoadErrorReason::kClientLoadTimeout;
  }
}

void GlicGuestContentsManager::SetGuestMounted(bool mounted) {
  guest_presentation_tracker_->SetGuestMounted(mounted);
}

void GlicGuestContentsManager::OnGuestNavigationBlocked(
    int64_t navigation_id,
    mojom::GuestPageType page_type,
    const GURL& blocked_url) {
  if (page_type != mojom::GuestPageType::kSignInRequired &&
      !base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    DVLOG(1) << "Glic [GuestContentsManager] OnGuestNavigationBlocked "
             << page_type;
    return;
  }
  // A single blocked navigation can be observed by both
  // `GlicGuestNavigationThrottle` (during `WillStartRequest`) and
  // `DidFinishNavigation` (when `PwcNavigationThrottle` cancels the request).
  // Deduplicate by navigation ID so metrics and delegate notifications fire at
  // most once per navigation without colliding across overlapping navigations.
  if (!blocked_navigation_ids_.insert(navigation_id).second) {
    return;
  }
  consecutive_guest_canonicalizations_ = 0;
  DVLOG(1) << "Glic [GuestContentsManager] OnGuestNavigationBlocked "
           << page_type;
  // If a web client is already connected (or warmed) on the currently committed
  // page, a cancelled navigation (e.g. a subframe attempting to navigate the
  // top frame to about:blank) leaves the primary main frame on its active
  // document and should not tear down the connected client or show the error
  // screen unless the navigation was explicitly blocked by admin policy or
  // requires sign-in.
  if (connection_.HasActiveOrPendingWebClient() &&
      page_type != mojom::GuestPageType::kDisabledByAdmin &&
      page_type != mojom::GuestPageType::kSignInRequired) {
    last_committed_page_type_ = mojom::GuestPageType::kRegular;
    StopBootstrap();
    // Restore the ready state that `DidStartNavigation()` cleared to
    // `GuestState::kLoading` when the cancelled navigation began.
    if (!connection_.has_pending_receiver() &&
        connection_.web_client_access() &&
        connection_.web_client_access()->web_client_state() ==
            mojom::WebClientState::kError) {
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kClientError});
    } else if (!HasNonTransientGuestError()) {
      SetGuestStatus(GuestStatus::Ready());
    }
    return;
  }
  // When no web client is active (e.g. clicking "Go back" on an initial
  // security interstitial, or a blocked initial load) or when the navigation is
  // blocked by admin policy (`kDisabledByAdmin`) or requires sign-in
  // (`kSignInRequired`), mirror `DidFinishNavigation` for a failed navigation:
  // reset state, record the navigation metric, notify the delegate to
  // transition the panel to the error UI, and disconnect any active web client.
  // `DidFinishNavigation` updates `guest_load_stage_` once all in-flight
  // primary-main-frame navigations finish.
  guest_presentation_tracker_->Reset();
  connection_.ResetPendingReceiver();
  last_committed_page_type_ = page_type;
  if (page_type == mojom::GuestPageType::kSignInRequired && web_contents()) {
    if (Profile* profile =
            Profile::FromBrowserContext(web_contents()->GetBrowserContext())) {
      GeicSignInController::GetForProfile(profile)->OnSignInRequired(
          blocked_url);
    }
  }
  metrics_->OnGuestNavigation(page_type, /*is_api_allowed=*/false);
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  HandleGuestNavigationOutcome({
      .url = blocked_url,
      .is_api_allowed = false,
      .page_type = page_type,
  });
  if (self) {
    connection_.Disconnect(
        GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  }
}

bool GlicGuestContentsManager::TryConsumeGuestCanonicalizationBudget() {
  static constexpr int kMaxConsecutiveGuestCanonicalizations = 3;
  if (consecutive_guest_canonicalizations_ >=
      kMaxConsecutiveGuestCanonicalizations) {
    return false;
  }
  ++consecutive_guest_canonicalizations_;
  return true;
}

content::WebContents* GlicGuestContentsManager::web_client_contents() const {
  return web_contents();
}

mojom::WebClientState GlicGuestContentsManager::web_client_state() const {
  return connection_.web_client_state();
}

void GlicGuestContentsManager::BindWebClient(
    mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver) {
  consecutive_guest_canonicalizations_ = 0;
  connection_.Bind(std::move(web_client_receiver));
}

void GlicGuestContentsManager::WebClientInitialized() {
  connection_.WebClientInitialized();
}

void GlicGuestContentsManager::UnsetWebClient() {
  connection_.Disconnect();
}

void GlicGuestContentsManager::OnWebClientPending() {
  StopBootstrap();
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  if (!HasNonTransientGuestError()) {
    SetGuestStatus(GuestStatus::Ready(guest_status_->main_page_loaded));
  }
  if (self) {
    metrics_->MaybeRecordTimeToWarmed();
  }
}

void GlicGuestContentsManager::OnWebClientCreated() {
  consecutive_guest_canonicalizations_ = 0;
  StopBootstrap();
  if (!HasNonTransientGuestError()) {
    SetGuestStatus(GuestStatus::Ready(guest_status_->main_page_loaded));
  }
}

void GlicGuestContentsManager::OnWebClientInitialized() {
  metrics_->OnWebClientInitialized();
}

void GlicGuestContentsManager::OnWebClientStateChanged(
    mojom::WebClientState state) {
  switch (state) {
    case mojom::WebClientState::kWarmed:
      metrics_->MaybeRecordTimeToWarmed();
      StopBootstrap();
      [[fallthrough]];
    case mojom::WebClientState::kResponsive:
      if (!HasNonTransientGuestError()) {
        SetGuestStatus(GuestStatus::Ready(guest_status_->main_page_loaded));
      }
      break;
    case mojom::WebClientState::kError:
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kClientError});
      break;
    case mojom::WebClientState::kUninitialized:
    case mojom::WebClientState::kUnresponsive:
      // Leave `guest_status_` unchanged: `kUninitialized` fires when replacing
      // or tearing down a client after a navigation/error/deferred disconnect
      // already set (or will set) the guest status, and `kUnresponsive` keeps
      // the guest mounted rather than swapping back to a loading state.
      break;
  }
}

void GlicGuestContentsManager::HandleGuestNavigationOutcome(
    const GuestNavigationInfo& navigation) {
  StopBootstrap();

  const std::optional<net::Error> guest_net_error =
      navigation.net_error != net::OK ? std::optional(navigation.net_error)
                                      : std::nullopt;
  const std::optional<int> guest_http_response_code =
      navigation.http_response_code && *navigation.http_response_code >= 400
          ? navigation.http_response_code
          : std::nullopt;

  switch (navigation.page_type) {
    case mojom::GuestPageType::kDisabledByAdmin:
      SetGuestError(mojom::ErrorPanelType::kDisabledByAdminWithLink,
                    {.reason = ClientLoadErrorReason::kDisabledByAdmin});
      break;
    case mojom::GuestPageType::kOffline:
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kOffline,
                     .net_error = guest_net_error});
      break;
    case mojom::GuestPageType::kLoadError:
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kGuestLoadFailed,
                     .net_error = guest_net_error});
      break;
    case mojom::GuestPageType::kHttpClientError:
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kGuestHttpClientError,
                     .net_error = guest_net_error,
                     .http_response_code = guest_http_response_code});
      break;
    case mojom::GuestPageType::kHttpServerError:
      SetGuestError(mojom::ErrorPanelType::kError,
                    {.reason = ClientLoadErrorReason::kGuestHttpServerError,
                     .net_error = guest_net_error,
                     .http_response_code = guest_http_response_code});
      break;
    case mojom::GuestPageType::kOriginBlocked: {
      Profile* profile =
          profile_ ? profile_.get()
                   : (web_contents() ? Profile::FromBrowserContext(
                                           web_contents()->GetBrowserContext())
                                     : nullptr);
      const ClientLoadErrorReason reason =
          GetGuestOriginBlockedReason(navigation.url, profile);
      SetGuestError(
          mojom::ErrorPanelType::kError,
          {.reason = reason,
           .blocked_google_domain =
               reason == ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain
                   ? std::optional(ClassifyBlockedGoogleDomain(navigation.url))
                   : std::nullopt});
      break;
    }
    case mojom::GuestPageType::kSignInRequired:
      SetGuestError(mojom::ErrorPanelType::kSignIn,
                    {.reason = ClientLoadErrorReason::kSignIn});
      break;
    case mojom::GuestPageType::kLogin:
      // Present web login or proxy authentication pages directly so the user
      // can enter credentials.
      if (!is_blocked_ && !HasNonTransientGuestError()) {
        SetGuestStatus(GuestStatus::Direct(GuestState::kLogin));
      }
      break;
    case mojom::GuestPageType::kSecurityInterstitial:
      // Present security interstitials (e.g. an enterprise warning page)
      // directly so the user can interact with them.
      if (!is_blocked_ && !HasNonTransientGuestError()) {
        SetGuestStatus(GuestStatus::Direct(GuestState::kSecurityInterstitial));
      }
      break;
    case mojom::GuestPageType::kGuestError:
      // Present in-page errors (e.g. /sorry/ or CAPTCHA) directly so the user
      // can see the error or solve the challenge.
      if (!is_blocked_ && !HasNonTransientGuestError()) {
        SetGuestStatus(GuestStatus::Direct(GuestState::kGuestError));
      }
      break;
    case mojom::GuestPageType::kRegular:
      if (!navigation.is_api_allowed) {
        SetGuestError(mojom::ErrorPanelType::kError,
                      {.reason = ClientLoadErrorReason::kGuestApiNotAllowed});
      } else if (!HasNonTransientGuestError()) {
        base::WeakPtr<GlicGuestContentsManager> self =
            weak_ptr_factory_.GetWeakPtr();
        SetGuestStatus(GuestStatus::Loading());
        if (self && !is_blocked_) {
          StartBootstrap();
        }
      }
      break;
  }
}

void GlicGuestContentsManager::OnPrimaryNavigationStarted(
    content::NavigationHandle* navigation_handle) {
  connection_.ResolvePendingDisconnect(
      GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  StopBootstrap();
  guest_load_stage_ = GuestLoadStage::kNavigationInProgress;
  last_committed_page_type_.reset();
  if (!base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    connection_.ResetPendingReceiver();
  }
  // Allow the full loading time after navigation starts.
  loading_timer_.Stop();
  if (!guest_status_->error || guest_status_->error->is_transient() ||
      guest_status_->error->panel_type == mojom::ErrorPanelType::kSignIn) {
    SetGuestStatus(GuestStatus::Loading());
  }
}

void GlicGuestContentsManager::OnPrimaryNavigationFinished(
    content::NavigationHandle* navigation_handle) {
  const int64_t navigation_id = navigation_handle->GetNavigationId();
  if (!navigation_handle->HasCommitted()) {
    // PwcNavigationThrottle cancels navigations to disallowed origins (e.g.
    // when a user clicks "Go back" on a security interstitial and it navigates
    // to a default safe page like about:blank or chrome://newtab, or when a
    // Workforce Auth Portal redirect continues to a 3P IdP). Transition
    // directly to the appropriate error state.
    if (auto* privileged =
            pwc::PrivilegedWebContents::FromWebContents(web_contents())) {
      const GURL& url = navigation_handle->GetURL();
      if (!privileged->policy().IsNavigationAllowed(url::Origin::Create(url))) {
        const BlockedGuestNavigation blocked =
            ClassifyBlockedGuestNavigation(*navigation_handle);
        base::WeakPtr<GlicGuestContentsManager> self =
            weak_ptr_factory_.GetWeakPtr();
        OnGuestNavigationBlocked(navigation_id, blocked.page_type,
                                 blocked.blocked_url);
        if (!self) {
          return;
        }
      }
    }
    const bool was_blocked = blocked_navigation_ids_.erase(navigation_id) > 0;
    if (!HasInFlightNavigation()) {
      if (!was_blocked) {
        guest_load_stage_ = GuestLoadStage::kNavigationNotCommitted;
      } else if (connection_.HasActiveOrPendingWebClient()) {
        if (web_contents() &&
            web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
          MaybeMarkGuestMainPageLoaded();
        } else {
          guest_load_stage_ = GuestLoadStage::kCommittedRegularBeforeOnload;
        }
      } else {
        guest_load_stage_ = GuestLoadStage::kCommittedNonRegularOrDisallowed;
      }
    }
    return;
  }
  blocked_navigation_ids_.erase(navigation_id);
  guest_presentation_tracker_->Reset();
  // Only drop a warmed guest's pending receiver once a new navigation commits
  // (or fails fatally in `OnGuestNavigationBlocked`), so a navigation cancelled
  // by a throttle while warming does not sever the warmed page's Mojo pipe.
  connection_.ResetPendingReceiver();
  content::RenderFrameHost* guest_main_frame =
      navigation_handle->GetRenderFrameHost();
  DVLOG(1) << "Glic [GuestContentsManager] OnPrimaryNavigationFinished, url="
           << guest_main_frame->GetLastCommittedURL();
  bool is_api_allowed =
      IsOriginAllowedGlicApi(guest_main_frame->GetLastCommittedOrigin(),
                             guest_main_frame->GetBrowserContext());
  bool is_security_interstitial = false;
  if (base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials) &&
      navigation_handle->IsErrorPage()) {
    auto* interstitial_helper =
        security_interstitials::SecurityInterstitialTabHelper::FromWebContents(
            web_contents());
    is_security_interstitial =
        interstitial_helper &&
        interstitial_helper->IsInterstitialCommittedForFrame(
            navigation_handle->GetFrameTreeNodeId());
  }
  const std::optional<int> http_response_code =
      navigation_handle->GetResponseHeaders()
          ? std::optional(
                navigation_handle->GetResponseHeaders()->response_code())
          : std::nullopt;
  const int status_code = http_response_code.value_or(0);
  mojom::GuestPageType page_type =
      GetGuestPageType(guest_main_frame->GetLastCommittedURL());
  // The sorry server serves its CAPTCHA challenge (/sorry/) with HTTP 429.
  // Keep kGuestError for that response so the guest is shown and the user can
  // solve it; kHttpClientError would hide it behind the generic error panel,
  // where "Retry" only reloads the same challenge. This is a heuristic: it
  // matches a 429 that committed the server's own document on a /sorry/ path,
  // not the challenge itself. Any other 4xx there is still a client error.
  const bool is_sorry_429_document =
      page_type == mojom::GuestPageType::kGuestError &&
      status_code == net::HTTP_TOO_MANY_REQUESTS &&
      !navigation_handle->IsErrorPage();
  if (is_security_interstitial) {
    page_type = mojom::GuestPageType::kSecurityInterstitial;
  } else if (status_code >= 500) {
    page_type = mojom::GuestPageType::kHttpServerError;
  } else if (status_code >= 400 && !is_sorry_429_document) {
    page_type = mojom::GuestPageType::kHttpClientError;
  } else if (navigation_handle->IsErrorPage()) {
    page_type =
        navigation_handle->GetNetErrorCode() == net::ERR_INTERNET_DISCONNECTED
            ? mojom::GuestPageType::kOffline
            : mojom::GuestPageType::kLoadError;
  }
  last_committed_page_type_ = page_type;
  if (!HasInFlightNavigation()) {
    guest_load_stage_ =
        (page_type == mojom::GuestPageType::kRegular && is_api_allowed)
            ? GuestLoadStage::kCommittedRegularBeforeOnload
            : GuestLoadStage::kCommittedNonRegularOrDisallowed;
  }
  metrics_->OnGuestNavigation(
      page_type, is_api_allowed,
      Profile::FromBrowserContext(guest_main_frame->GetBrowserContext()),
      guest_main_frame->GetLastCommittedURL());
  // Note, this notifies observers about the navigation, which may hide, show,
  // or evict the guest contents.
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  HandleGuestNavigationOutcome({
      .url = guest_main_frame->GetLastCommittedURL(),
      .is_api_allowed = is_api_allowed,
      .page_type = page_type,
      .net_error = navigation_handle->GetNetErrorCode(),
      .http_response_code = http_response_code,
  });
  if (self) {
    connection_.Disconnect(
        GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  }
}

void GlicGuestContentsManager::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (guest_load_stage_ != GuestLoadStage::kCommittedRegularBeforeOnload) {
    return;
  }
  MaybeMarkGuestMainPageLoaded();
}

void GlicGuestContentsManager::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  if (host_ && IsDirectPanelInteractionEvent(event)) {
    host_->OnPanelUserInteraction();
  }
}

void GlicGuestContentsManager::MaybeMarkGuestMainPageLoaded() {
  guest_load_stage_ = GuestLoadStage::kCommittedRegularAfterOnload;
  if (!web_contents() || is_blocked_ || guest_status_->error.has_value() ||
      (guest_status_->state != GuestState::kLoading &&
       guest_status_->state != GuestState::kReady)) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (GetSsrMode(profile) == SsrMode::kShowLoaderUntilMainPageOnload) {
    GuestStatus next = *guest_status_;
    next.main_page_loaded = true;
    base::WeakPtr<GlicGuestContentsManager> self =
        weak_ptr_factory_.GetWeakPtr();
    SetGuestStatus(std::move(next));
    if (self && is_visible_) {
      // Grant the full visible loading duration when swapping to SSR guest.
      loading_timer_.Stop();
      UpdateLoadingTimer();
    }
  }
}

void GlicGuestContentsManager::OnPrimaryRenderProcessGone(
    base::TerminationStatus status) {
  blocked_navigation_ids_.clear();
  consecutive_guest_canonicalizations_ = 0;
  guest_load_stage_ = GuestLoadStage::kNotStarted;
  last_committed_page_type_.reset();
  metrics_->OnProcessGone(status);
  DVLOG(1) << "Glic [GuestContentsManager] OnPrimaryRenderProcessGone, status="
           << std::to_underlying(status);
  guest_presentation_tracker_->Reset();
  connection_.ResetPendingReceiver();
  base::WeakPtr<GlicGuestContentsManager> self = weak_ptr_factory_.GetWeakPtr();
  connection_.Disconnect(
      GlicWebClientLifecycleEvent::kDisconnectedOnProcessGone);
  if (!self) {
    return;
  }
  // On Android, termination of a background/hidden renderer process is reported
  // as TERMINATION_STATUS_NORMAL_TERMINATION because waitpid is not used for
  // Android service processes without a visible/strong binding. Any process
  // exit while the guest WebContents is still alive (outside browser shutdown)
  // leaves the guest unusable and must report the error.
  if (!browser_shutdown::HasShutdownStarted()) {
    SetGuestError(mojom::ErrorPanelType::kError,
                  {.reason = ReasonForGuestProcessGone(status)});
  } else {
    loading_timer_.Stop();
  }
}

// static
ClientLoadErrorReason
GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
    base::TerminationStatus status) {
  return ReasonForGuestProcessGone(status);
}

// static
ClientLoadErrorReason GlicGuestContentsManager::ReasonForGuestProcessGone(
    base::TerminationStatus status) {
  switch (status) {
    case base::TERMINATION_STATUS_PROCESS_CRASHED:
      return ClientLoadErrorReason::kGuestProcessCrashed;
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED:
      return ClientLoadErrorReason::kGuestProcessKilled;
    case base::TERMINATION_STATUS_OOM:
    case base::TERMINATION_STATUS_EVICTED_FOR_MEMORY:
#if BUILDFLAG(IS_CHROMEOS)
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED_BY_OOM:
#endif
      return ClientLoadErrorReason::kGuestProcessOom;
    case base::TERMINATION_STATUS_LAUNCH_FAILED:
      return ClientLoadErrorReason::kGuestProcessLaunchFailed;
#if BUILDFLAG(IS_WIN)
    case base::TERMINATION_STATUS_INTEGRITY_FAILURE:
      return ClientLoadErrorReason::kGuestProcessIntegrityFailure;
#endif
#if BUILDFLAG(IS_ANDROID)
    // On Android, ChildProcessLauncherHelper::GetTerminationInfo() maps every
    // bound foreground renderer termination (crashes, kills, and OOMs alike) to
    // TERMINATION_STATUS_OOM_PROTECTED because waitpid() is unavailable.
    case base::TERMINATION_STATUS_OOM_PROTECTED:
#endif
    case base::TERMINATION_STATUS_NORMAL_TERMINATION:
    case base::TERMINATION_STATUS_ABNORMAL_TERMINATION:
    case base::TERMINATION_STATUS_STILL_RUNNING:
    case base::TERMINATION_STATUS_MAX_ENUM:
      return ClientLoadErrorReason::kGuestProcessGone;
  }
  return ClientLoadErrorReason::kGuestProcessGone;
}

}  // namespace glic
