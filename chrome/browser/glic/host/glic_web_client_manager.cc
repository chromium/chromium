// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_client_manager.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_sign_in_controller.h"
#include "chrome/browser/glic/host/glic_guest_page_load_metrics_observer.h"
#include "chrome/browser/glic/host/glic_web_client_handler.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {

// Default-enabled platforms: all (security interstitial handling for the Glic
// guest).
BASE_FEATURE(kGlicShowSecurityInterstitials, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Posts `callback` back to the current thread after two sequential hops on
// `BrowserThread::IO`. When a guest renderer process terminates, `NodeLink`
// teardown on the IO thread signals unassociated Mojo pipes (such as
// `WebClientHandler` and `WebClient`) directly to the UI thread, whereas
// `IPC::ChannelProxy` handles its pipe error in a queued IO-thread task before
// posting `RenderProcessHostImpl::OnChannelError()`
// (`PrimaryMainFrameRenderProcessGone`) to the UI thread. Hop 1 runs after
// `NodeLink` teardown has finished queuing `IPC::ChannelProxy`'s IO task; hop 2
// runs after that task has posted `OnChannelError()` to the UI thread, so
// `PrimaryMainFrameRenderProcessGone` runs before `callback`.
void PostAfterIoThreadChannelErrors(base::OnceClosure callback) {
  if (!content::BrowserThread::IsThreadInitialized(
          content::BrowserThread::IO)) {
    std::move(callback).Run();
    return;
  }
  auto post_to_ui =
      base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                     base::SingleThreadTaskRunner::GetCurrentDefault(),
                     FROM_HERE, std::move(callback));
  scoped_refptr<base::SingleThreadTaskRunner> io_runner =
      content::GetIOThreadTaskRunner({});
  io_runner->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                                io_runner, FROM_HERE, std::move(post_to_ui)));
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

class GlicWebClientManager::Metrics {
 public:
  Metrics() = default;
  ~Metrics() = default;

  void OnWebClientCreated() {
    base::UmaHistogramEnumeration("Glic.Host.WebClientLifecycleEvent",
                                  GlicWebClientLifecycleEvent::kCreated);
  }

  void OnWebClientInitialized() {
    base::UmaHistogramEnumeration("Glic.Host.WebClientLifecycleEvent",
                                  GlicWebClientLifecycleEvent::kInitialized);
    if (guest_client_type_.has_value()) {
      // Justification: GEiC-only metric recording which GE web client
      // initialized in the side panel; consumer Glic does not emit it, so
      // provider splitting via GlicMetricReporter does not apply.
      base::UmaHistogramEnumeration("Geic.GuestClient", *guest_client_type_);
      guest_client_type_.reset();
    }
  }

  void OnWebClientDisconnected(std::optional<GlicWebClientLifecycleEvent> event,
                               bool had_web_client) {
    base::UmaHistogramEnumeration(
        "Glic.Host.WebClientLifecycleEvent",
        event.value_or(
            had_web_client
                ? GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization
                : GlicWebClientLifecycleEvent::
                      kDisconnectedBeforeInitialization));
  }

  void SetPendingDisconnect(bool had_web_client) {
    pending_disconnect_had_web_client_ = had_web_client;
  }

  void ResolvePendingDisconnect(
      std::optional<GlicWebClientLifecycleEvent> event) {
    if (!pending_disconnect_had_web_client_) {
      return;
    }
    const bool had_web_client = *pending_disconnect_had_web_client_;
    pending_disconnect_had_web_client_.reset();
    OnWebClientDisconnected(event, had_web_client);
  }

  void OnGuestContentsAttached() {
    pending_disconnect_had_web_client_.reset();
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
    base::UmaHistogramEnumeration("Glic.Contents.WebClientCrash.ExitReason",
                                  TerminationStatusToExitReason(status));
    if (status != base::TERMINATION_STATUS_NORMAL_TERMINATION) {
      base::RecordAction(base::UserMetricsAction("GlicSessionWebClientCrash"));
    }
  }

  void OnWebClientStateChanged(mojom::WebClientState state) {
    if (state == mojom::WebClientState::kWarmed) {
      MaybeRecordTimeToWarmed();
    } else if (state == mojom::WebClientState::kError) {
      ResolvePendingDisconnect(std::nullopt);
    }
  }

  void MaybeRecordTimeToWarmed() {
    if (has_recorded_time_to_warmed_ || has_error_or_crash_) {
      return;
    }
    has_recorded_time_to_warmed_ = true;
    base::TimeDelta duration = base::TimeTicks::Now() - creation_time_;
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
  // Set while a Mojo pipe disconnect is waiting two IO-thread hops to see
  // whether `PrimaryMainFrameRenderProcessGone`, a navigation, or a new client
  // explains the disconnect before emitting `kError`. Stores whether the
  // disconnected client had finished initializing.
  std::optional<bool> pending_disconnect_had_web_client_;
};

// Tracks guest presentation state for `Glic.Instance.TimeToActionable` and
// `Glic.Instance.TimeToSubmittable`.
//
// The guest page emits `performance.mark("gemini.interactive")` when its input
// UI is rendered and `performance.mark("gemini.submittable")` when prompt
// submission is wired up. Once the guest is attached to a `Host`, shown in the
// panel (`guest_mounted_`), and has emitted a mark, this class waits for the
// renderer to submit an independent compositor frame
// (`InsertVisualStateCallback`) for each milestone and notifies
// `GlicInstanceMetrics`.
class GlicWebClientManager::GuestPresentationTracker {
 public:
  explicit GuestPresentationTracker(GlicWebClientManager& manager)
      : manager_(manager) {}
  ~GuestPresentationTracker() = default;

  GuestPresentationTracker(const GuestPresentationTracker&) = delete;
  GuestPresentationTracker& operator=(const GuestPresentationTracker&) = delete;

  void OnAttachedToHost(GlicInstanceMetrics& instance_metrics) {
    CHECK(!instance_metrics_);
    instance_metrics_ = &instance_metrics;
    InvalidateVisualStateCallbacks();
    instance_metrics_->OnGuestReset();
    for (const MilestoneSpec& spec : kMilestoneSpecs) {
      if (const auto& mark_time =
              milestones_[ToIndex(spec.milestone)].mark_time) {
        // Replay any mark that fired while warming before `AttachToHost()`.
        instance_metrics_->OnGuestMilestoneMarkObserved(spec.milestone,
                                                        *mark_time);
      }
    }
    MaybeRequestVisualStateCallbacks();
  }

  void ObserveGuestContents(content::WebContents& guest_contents) {
    // Drop any mark callbacks bound to a previous `guest_contents` (in
    // `<webview>` mode, the old guest WebContents can stay alive until GC after
    // a new `<webview>` is attached). This is intentionally not invalidated in
    // `Reset()` on navigation, because `ObserveGlicGuestPageLoadMetrics`
    // attaches a WebContents-scoped observer once per `guest_contents` and
    // reuses this callback across navigations of that WebContents.
    guest_mark_weak_ptr_factory_.InvalidateWeakPtrs();
    Reset();
    ObserveGlicGuestPageLoadMetrics(
        guest_contents,
        base::BindRepeating(&GuestPresentationTracker::OnMarkObserved,
                            guest_mark_weak_ptr_factory_.GetWeakPtr()));
  }

  void SetGuestMounted(bool mounted) {
    guest_mounted_ = mounted;
    if (!guest_mounted_) {
      InvalidateVisualStateCallbacks();
      return;
    }
    MaybeRequestVisualStateCallbacks();
  }

  void Reset() {
    for (MilestoneState& state : milestones_) {
      state.mark_time.reset();
    }
    InvalidateVisualStateCallbacks();
    if (instance_metrics_) {
      instance_metrics_->OnGuestReset();
    }
  }

 private:
  using GuestMilestone = GlicInstanceMetrics::GuestMilestone;
  static constexpr size_t kMilestoneCount =
      GlicInstanceMetrics::kGuestMilestoneCount;

  struct MilestoneSpec {
    GuestMilestone milestone;
    std::string_view mark_name;
  };

  static constexpr auto kMilestoneSpecs = std::to_array<MilestoneSpec>({
      {GuestMilestone::kActionable, "gemini.interactive"},
      {GuestMilestone::kSubmittable, "gemini.submittable"},
  });

  static_assert(kMilestoneSpecs.size() == kMilestoneCount);
  static_assert([] {
    for (size_t i = 0; i < kMilestoneCount; ++i) {
      if (static_cast<size_t>(kMilestoneSpecs[i].milestone) != i ||
          kMilestoneSpecs[i].mark_name.empty()) {
        return false;
      }
      for (size_t j = 0; j < i; ++j) {
        if (kMilestoneSpecs[i].mark_name == kMilestoneSpecs[j].mark_name) {
          return false;
        }
      }
    }
    return true;
  }());

  struct MilestoneState {
    std::optional<base::TimeTicks> mark_time;
    bool visual_state_pending = false;
  };

  static constexpr size_t ToIndex(GuestMilestone milestone) {
    return static_cast<size_t>(milestone);
  }

  void InvalidateVisualStateCallbacks() {
    visual_state_weak_ptr_factory_.InvalidateWeakPtrs();
    for (MilestoneState& state : milestones_) {
      state.visual_state_pending = false;
    }
  }

  void MaybeRequestVisualStateCallbacks() {
    for (const MilestoneSpec& spec : kMilestoneSpecs) {
      MaybeRequestVisualStateCallback(spec.milestone);
    }
  }

  void OnMarkObserved(std::string_view mark_name, base::TimeTicks mark_time) {
    for (const MilestoneSpec& spec : kMilestoneSpecs) {
      if (spec.mark_name != mark_name) {
        continue;
      }
      MilestoneState& state = milestones_[ToIndex(spec.milestone)];
      // Only the first mark per guest document counts.
      if (state.mark_time) {
        return;
      }
      state.mark_time = mark_time;
      if (instance_metrics_) {
        instance_metrics_->OnGuestMilestoneMarkObserved(spec.milestone,
                                                        mark_time);
      }
      MaybeRequestVisualStateCallback(spec.milestone);
      return;
    }
  }

  void MaybeRequestVisualStateCallback(GuestMilestone milestone) {
    MilestoneState& state = milestones_[ToIndex(milestone)];
    if (!instance_metrics_ || !guest_mounted_ || !state.mark_time ||
        !instance_metrics_->IsWaitingForGuestMilestone(milestone) ||
        state.visual_state_pending) {
      return;
    }
    content::RenderFrameHost* rfh = manager_->GetGuestMainFrame();
    if (!rfh || !rfh->IsRenderFrameLive()) {
      return;
    }
    // Set `visual_state_pending` before `InsertVisualStateCallback` because the
    // callback can run synchronously (with `updated = false`) when the frame
    // widget is unavailable. Each milestone tracks its own pending flag so an
    // earlier milestone's frame cannot satisfy a mark that arrived later.
    state.visual_state_pending = true;
    rfh->InsertVisualStateCallback(
        base::BindOnce(&GuestPresentationTracker::OnVisualStateCallback,
                       visual_state_weak_ptr_factory_.GetWeakPtr(), milestone));
  }

  void OnVisualStateCallback(GuestMilestone milestone, bool updated) {
    MilestoneState& state = milestones_[ToIndex(milestone)];
    state.visual_state_pending = false;
    // `InsertVisualStateCallback` only passes `updated = false` when the
    // renderer widget is missing or destroyed before completing the request
    // (including synchronously when `!blink_frame_widget_`), so do not
    // immediately re-request here.
    if (!updated || !instance_metrics_ || !guest_mounted_ || !state.mark_time ||
        !instance_metrics_->IsWaitingForGuestMilestone(milestone)) {
      return;
    }
    instance_metrics_->OnGuestMilestoneFrameSubmitted(milestone);
  }

  const raw_ref<GlicWebClientManager> manager_;
  // Null while warming in `GlicWebContentsWarmingPool`; set once in
  // `OnAttachedToHost()`. Must outlive `this` (guaranteed because
  // `GlicInstanceImpl::~GlicInstanceImpl()` hibernates `host_` before
  // `instance_metrics_` is destroyed).
  raw_ptr<GlicInstanceMetrics> instance_metrics_ = nullptr;
  // True when the guest WebContents is shown in the panel (not hidden or
  // covered by a loading/error overlay).
  bool guest_mounted_ = false;
  std::array<MilestoneState, kMilestoneCount> milestones_{};

  base::WeakPtrFactory<GuestPresentationTracker> guest_mark_weak_ptr_factory_{
      this};
  // Invalidated when unmounting or resetting to cancel all in-flight
  // `InsertVisualStateCallback` requests.
  base::WeakPtrFactory<GuestPresentationTracker> visual_state_weak_ptr_factory_{
      this};
};

PrimaryMainFrameNavigationTracker::PrimaryMainFrameNavigationTracker() =
    default;

PrimaryMainFrameNavigationTracker::~PrimaryMainFrameNavigationTracker() =
    default;

void PrimaryMainFrameNavigationTracker::ObservePrimaryContents(
    content::WebContents* web_contents) {
  in_flight_ids_.clear();
  Observe(web_contents);
}

// static
bool PrimaryMainFrameNavigationTracker::IsTracked(
    const content::NavigationHandle* navigation_handle) {
  return navigation_handle && navigation_handle->IsInPrimaryMainFrame() &&
         !navigation_handle->IsSameDocument();
}

void PrimaryMainFrameNavigationTracker::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!IsTracked(navigation_handle)) {
    return;
  }
  in_flight_ids_.insert(navigation_handle->GetNavigationId());
  OnPrimaryNavigationStarted(navigation_handle);
}

void PrimaryMainFrameNavigationTracker::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!IsTracked(navigation_handle)) {
    return;
  }
  in_flight_ids_.erase(navigation_handle->GetNavigationId());
  OnPrimaryNavigationFinished(navigation_handle);
}

void PrimaryMainFrameNavigationTracker::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  in_flight_ids_.clear();
  OnPrimaryRenderProcessGone(status);
}

GlicWebClientManager::GlicWebClientManager()
    : metrics_(std::make_unique<Metrics>()),
      guest_presentation_tracker_(
          std::make_unique<GuestPresentationTracker>(*this)) {}

GlicWebClientManager::~GlicWebClientManager() {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  web_client_ = nullptr;
  // Destroy the handler before member destructors tear down
  // `weak_ptr_factory_`, since `~GlicWebClientHandler()` notifies
  // `OnWebClientStateChanged(kUninitialized)`.
  web_client_owned_.reset();
}

void GlicWebClientManager::SetDelegate(Delegate* delegate) {
  delegate_ = delegate;
}

void GlicWebClientManager::AttachToHost(Host* host) {
  CHECK(!host_);
  CHECK(host);
  host_ = host;
  if (pending_web_client_receiver_.is_valid()) {
    CreateWebClient(std::move(pending_web_client_receiver_));
  }
  guest_presentation_tracker_->OnAttachedToHost(host->instance_metrics());
}

void GlicWebClientManager::AttachGuestContents(
    content::WebContents* guest_contents) {
  CHECK(guest_contents);
  DVLOG(1) << "Glic [WebClientManager] AttachGuestContents " << guest_contents;
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  has_navigation_committed_ = false;
  blocked_navigation_ids_.clear();
  consecutive_guest_canonicalizations_ = 0;
  guest_load_stage_ = GuestLoadStage::kNotStarted;
  last_committed_page_type_.reset();
  metrics_->OnGuestContentsAttached();
  guest_main_page_loaded_ = false;
  if (base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    // Ensure SecurityInterstitialTabHelper is registered as a
    // WebContentsObserver before GlicWebClientManager so its
    // DidFinishNavigation runs first to update committed interstitial state.
    security_interstitials::SecurityInterstitialTabHelper::CreateForWebContents(
        guest_contents);
  }
  ObservePrimaryContents(guest_contents);
  guest_presentation_tracker_->ObserveGuestContents(*guest_contents);
}

ClientLoadErrorReason GlicWebClientManager::ReasonForClientLoadTimeout() const {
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

void GlicWebClientManager::SetGuestMounted(bool mounted) {
  guest_presentation_tracker_->SetGuestMounted(mounted);
}

void GlicWebClientManager::OnGuestNavigationBlocked(
    int64_t navigation_id,
    mojom::GuestPageType page_type,
    const GURL& blocked_url) {
  if (page_type != mojom::GuestPageType::kSignInRequired &&
      !base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    DVLOG(1) << "Glic [WebClientManager] OnGuestNavigationBlocked "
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
  DVLOG(1) << "Glic [WebClientManager] OnGuestNavigationBlocked " << page_type;
  // If a web client is already connected (or warmed) on the currently committed
  // page, a cancelled navigation (e.g. a subframe attempting to navigate the
  // top frame to about:blank) leaves the primary main frame on its active
  // document and should not tear down the connected client or show the error
  // screen unless the navigation was explicitly blocked by admin policy or
  // requires sign-in.
  if ((web_client_owned_ || pending_web_client_receiver_.is_valid()) &&
      page_type != mojom::GuestPageType::kDisabledByAdmin &&
      page_type != mojom::GuestPageType::kSignInRequired) {
    last_committed_page_type_ = mojom::GuestPageType::kRegular;
    if (delegate_) {
      // Restore the delegate's ready state that `DidStartNavigation()` cleared
      // to `GuestState::kLoading` when the cancelled navigation began.
      if (pending_web_client_receiver_.is_valid()) {
        delegate_->OnWebClientStateChanged(mojom::WebClientState::kWarmed);
      } else {
        delegate_->OnWebClientCreated();
        if (web_client_) {
          delegate_->OnWebClientStateChanged(web_client_->web_client_state());
        }
      }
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
  pending_web_client_receiver_.reset();
  last_committed_page_type_ = page_type;
  guest_main_page_loaded_ = false;
  if (page_type == mojom::GuestPageType::kSignInRequired && web_contents()) {
    if (Profile* profile =
            Profile::FromBrowserContext(web_contents()->GetBrowserContext())) {
      GeicSignInController::GetForProfile(profile)->OnSignInRequired(
          blocked_url);
    }
  }
  metrics_->OnGuestNavigation(page_type, /*is_api_allowed=*/false);
  if (delegate_) {
    delegate_->OnGuestNavigated(
        blocked_url, /*is_api_allowed=*/false, page_type,
        /*is_initial_commit=*/!has_navigation_committed_);
  }
  UnsetWebClient(GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  if (host_) {
    host_->UpdateNativeLoadingState();
  }
}

bool GlicWebClientManager::TryConsumeGuestCanonicalizationBudget() {
  static constexpr int kMaxConsecutiveGuestCanonicalizations = 3;
  if (consecutive_guest_canonicalizations_ >=
      kMaxConsecutiveGuestCanonicalizations) {
    return false;
  }
  ++consecutive_guest_canonicalizations_;
  return true;
}

content::RenderFrameHost* GlicWebClientManager::GetGuestMainFrame() const {
  return web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
}

content::WebContents* GlicWebClientManager::web_client_contents() const {
  return web_contents();
}

mojom::WebClientState GlicWebClientManager::web_client_state() const {
  return web_client_owned_ ? web_client_owned_->web_client_state()
                           : mojom::WebClientState::kUninitialized;
}

void GlicWebClientManager::SetPendingWebClientReceiver(
    mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver) {
  consecutive_guest_canonicalizations_ = 0;
  if (host_) {
    CreateWebClient(std::move(web_client_receiver));
  } else {
    pending_web_client_receiver_ = std::move(web_client_receiver);
    if (delegate_) {
      delegate_->OnWebClientStateChanged(mojom::WebClientState::kWarmed);
    }
    metrics_->MaybeRecordTimeToWarmed();
  }
}

void GlicWebClientManager::CreateWebClient(
    mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver) {
  CHECK(host_);
  if (host_->pending_provider_change() != GlicProviderChange::kNone) {
    // A pending provider change is fixed for the Host's lifetime and the
    // relaunch overlay cannot clear in place; do not bind a stale-provider web
    // client behind it.
    return;
  }
  consecutive_guest_canonicalizations_ = 0;
  metrics_->OnWebClientCreated();
  if (delegate_) {
    delegate_->OnWebClientCreated();
  }
  UnsetWebClient();
  web_client_owned_ = MakeGlicWebClient(
      host_, host_->profile(), std::move(web_client_receiver),
      base::BindOnce(&GlicWebClientManager::OnWebClientDisconnected,
                     // Safe, web_client_owned_ is owned by this.
                     base::Unretained(this)),
      base::BindRepeating(&GlicWebClientManager::OnWebClientStateChanged,
                          // Safe, web_client_owned_ is owned by this.
                          base::Unretained(this)));
}

void GlicWebClientManager::OnWebClientStateChanged(
    mojom::WebClientState state) {
  base::WeakPtr<GlicWebClientManager> self = weak_ptr_factory_.GetWeakPtr();
  metrics_->OnWebClientStateChanged(state);
  if (delegate_) {
    delegate_->OnWebClientStateChanged(state);
    if (!self) {
      return;
    }
  }
  if (host_) {
    host_->OnWebClientStateChanged(state);
  }
}

void GlicWebClientManager::ClearWebClient(bool had_web_client) {
  web_client_ = nullptr;
  base::WeakPtr<GlicWebClientManager> self = weak_ptr_factory_.GetWeakPtr();
  web_client_owned_.reset();
  if (self && host_ && !web_client_) {
    host_->OnGuestWebClientCleared(had_web_client);
  }
}

void GlicWebClientManager::OnWebClientDisconnected(
    WebClientDisconnectReason reason) {
  if (reason == WebClientDisconnectReason::kClientError) {
    UnsetWebClient(std::nullopt);
    return;
  }
  if (!web_client_owned_) {
    return;
  }
  DVLOG(1) << "Glic [WebClientManager] OnWebClientDisconnected (pipe)";
  const bool had_web_client = (web_client_ != nullptr);
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  metrics_->SetPendingDisconnect(had_web_client);
  base::WeakPtr<GlicWebClientManager> pending_weak_ptr =
      pending_disconnect_weak_ptr_factory_.GetWeakPtr();

  // Destroy the handler immediately so subscriptions are torn down and `Host`
  // sees a null client during the deferred window while waiting to learn
  // whether the guest renderer process died.
  ClearWebClient(had_web_client);
  if (!pending_weak_ptr) {
    return;
  }

  PostAfterIoThreadChannelErrors(base::BindOnce(
      &GlicWebClientManager::OnWebClientStateChanged,
      std::move(pending_weak_ptr), mojom::WebClientState::kError));
}

void GlicWebClientManager::WebClientInitialized() {
  CHECK(web_client_owned_);
  web_client_ = web_client_owned_.get();
  metrics_->OnWebClientInitialized();
}

void GlicWebClientManager::UnsetWebClient(
    std::optional<GlicWebClientLifecycleEvent> event) {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  metrics_->ResolvePendingDisconnect(event);
  if (!web_client_owned_) {
    return;
  }
  DVLOG(1) << "Glic [WebClientManager] UnsetWebClient, had_access=true";
  const bool had_web_client = (web_client_ != nullptr);
  metrics_->OnWebClientDisconnected(event, had_web_client);
  ClearWebClient(had_web_client);
}

void GlicWebClientManager::OnPrimaryNavigationStarted(
    content::NavigationHandle* navigation_handle) {
  pending_disconnect_weak_ptr_factory_.InvalidateWeakPtrs();
  metrics_->ResolvePendingDisconnect(
      GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  guest_load_stage_ = GuestLoadStage::kNavigationInProgress;
  last_committed_page_type_.reset();
  guest_main_page_loaded_ = false;
  if (!base::FeatureList::IsEnabled(kGlicShowSecurityInterstitials)) {
    pending_web_client_receiver_.reset();
  }
  if (delegate_) {
    delegate_->OnGuestNavigationStarted();
  }
  if (host_) {
    host_->OnGuestNavigationStarted();
  }
}

void GlicWebClientManager::OnPrimaryNavigationFinished(
    content::NavigationHandle* navigation_handle) {
  const int64_t navigation_id = navigation_handle->GetNavigationId();
  if (!navigation_handle->HasCommitted()) {
    // In NoWebview mode, PwcNavigationThrottle cancels navigations to
    // disallowed origins (e.g. when a user clicks "Go back" on a security
    // interstitial and it navigates to a default safe page like about:blank
    // or chrome://newtab, or when a Workforce Auth Portal redirect continues
    // to a 3P IdP). Transition directly to the appropriate error state.
    if (auto* privileged =
            pwc::PrivilegedWebContents::FromWebContents(web_contents())) {
      const GURL& url = navigation_handle->GetURL();
      if (!privileged->policy().IsNavigationAllowed(url::Origin::Create(url))) {
        const BlockedGuestNavigation blocked =
            ClassifyBlockedGuestNavigation(*navigation_handle);
        OnGuestNavigationBlocked(navigation_id, blocked.page_type,
                                 blocked.blocked_url);
      }
    }
    const bool was_blocked = blocked_navigation_ids_.erase(navigation_id) > 0;
    if (!HasInFlightNavigation()) {
      if (!was_blocked) {
        guest_load_stage_ = GuestLoadStage::kNavigationNotCommitted;
      } else if (web_client_owned_ || pending_web_client_receiver_.is_valid()) {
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
  pending_web_client_receiver_.reset();
  content::RenderFrameHost* guest_main_frame =
      navigation_handle->GetRenderFrameHost();
  DVLOG(1) << "Glic [WebClientManager] OnPrimaryNavigationFinished, url="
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
  const int http_response_code =
      navigation_handle->GetResponseHeaders()
          ? navigation_handle->GetResponseHeaders()->response_code()
          : 0;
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
      http_response_code == net::HTTP_TOO_MANY_REQUESTS &&
      !navigation_handle->IsErrorPage();
  if (is_security_interstitial) {
    page_type = mojom::GuestPageType::kSecurityInterstitial;
  } else if (http_response_code >= 500) {
    page_type = mojom::GuestPageType::kHttpServerError;
  } else if (http_response_code >= 400 && !is_sorry_429_document) {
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
  guest_main_page_loaded_ = false;
  metrics_->OnGuestNavigation(
      page_type, is_api_allowed,
      Profile::FromBrowserContext(guest_main_frame->GetBrowserContext()),
      guest_main_frame->GetLastCommittedURL());
  bool is_initial_commit = !has_navigation_committed_;
  has_navigation_committed_ = true;

  // Note, this notifies the WebUI page about the navigation, which may hide or
  // show the guest contents.
  if (delegate_) {
    delegate_->OnGuestNavigated(guest_main_frame->GetLastCommittedURL(),
                                is_api_allowed, page_type, is_initial_commit);
  }
  UnsetWebClient(GlicWebClientLifecycleEvent::kDisconnectedOnNavigation);
  if (host_) {
    host_->UpdateNativeLoadingState();
  }
}

void GlicWebClientManager::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (guest_load_stage_ != GuestLoadStage::kCommittedRegularBeforeOnload) {
    return;
  }
  MaybeMarkGuestMainPageLoaded();
}

bool IsDirectPanelKeyInteraction(const PanelKeyEventInfo& key_event) {
  // Allow keyboard paste into the panel (Ctrl+V / Cmd+V, plain-text paste
  // chords, or a dedicated Paste key) even when the platform marks it as a
  // browser shortcut (such as Cmd+V / IDC_PASTE on macOS).
  if (key_event.key_code == ui::VKEY_PASTE) {
    return true;
  }
  if (key_event.key_code == ui::VKEY_V) {
#if BUILDFLAG(IS_MAC)
    const bool is_paste_chord = key_event.has_meta && !key_event.has_ctrl &&
                                (!key_event.has_alt || key_event.has_shift);
#else
    const bool is_paste_chord =
        key_event.has_ctrl && !key_event.has_meta && !key_event.has_alt;
#endif
    if (is_paste_chord) {
      return true;
    }
  }

  if (key_event.is_browser_shortcut) {
    return false;
  }
  switch (key_event.key_code) {
    case ui::VKEY_SHIFT:
    case ui::VKEY_LSHIFT:
    case ui::VKEY_RSHIFT:
    case ui::VKEY_CONTROL:
    case ui::VKEY_LCONTROL:
    case ui::VKEY_RCONTROL:
    case ui::VKEY_MENU:
    case ui::VKEY_LMENU:
    case ui::VKEY_RMENU:
    case ui::VKEY_LWIN:
    case ui::VKEY_RWIN:
    case ui::VKEY_ALTGR:
    case ui::VKEY_CAPITAL:
    case ui::VKEY_NUMLOCK:
    case ui::VKEY_SCROLL:
    case ui::VKEY_ESCAPE:
    case ui::VKEY_TAB:
    case ui::VKEY_F6:
      return false;
    default:
      break;
  }
#if BUILDFLAG(IS_MAC)
  // On macOS, Option maps strictly to kAltKey (never kAltGrKey) and is used
  // for composed characters (e.g. Option+3, Option+e) and word editing (e.g.
  // Option+Backspace). Registered accelerators are already filtered above via
  // `is_browser_shortcut`.
  const bool has_shortcut_modifier = key_event.has_ctrl || key_event.has_meta;
#else
  const bool has_shortcut_modifier =
      (key_event.has_ctrl || key_event.has_alt || key_event.has_meta) &&
      !key_event.has_altgr;
#endif
  if (has_shortcut_modifier) {
    return false;
  }
  return true;
}

bool IsDirectPanelInteractionEvent(const blink::WebInputEvent& event) {
  if (!blink::WebInputEvent::IsKeyboardEventType(event.GetType())) {
    return true;
  }

  const auto& key_event = static_cast<const blink::WebKeyboardEvent&>(event);
  const int modifiers = key_event.GetModifiers();
  return IsDirectPanelKeyInteraction({
      .key_code = static_cast<ui::KeyboardCode>(key_event.windows_key_code),
      .is_browser_shortcut = key_event.is_browser_shortcut,
      .has_ctrl = (modifiers & blink::WebInputEvent::kControlKey) != 0,
      .has_alt = (modifiers & blink::WebInputEvent::kAltKey) != 0,
      .has_meta = (modifiers & blink::WebInputEvent::kMetaKey) != 0,
      .has_shift = (modifiers & blink::WebInputEvent::kShiftKey) != 0,
      .has_altgr = (modifiers & blink::WebInputEvent::kAltGrKey) != 0,
  });
}

void GlicWebClientManager::DidGetUserInteraction(
    const blink::WebInputEvent& event) {
  if (host_ && IsDirectPanelInteractionEvent(event)) {
    host_->OnPanelUserInteraction();
  }
}

void GlicWebClientManager::MaybeMarkGuestMainPageLoaded() {
  guest_load_stage_ = GuestLoadStage::kCommittedRegularAfterOnload;
  if (!web_contents()) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (GetGlicProviderSpec(profile).SupportsSsr() &&
      features::kGlicShowLoaderUntilMainPageOnload.Get()) {
    guest_main_page_loaded_ = true;
    if (delegate_) {
      delegate_->OnGuestMainPageLoaded();
    }
    if (host_) {
      host_->UpdateNativeLoadingState();
    }
  }
}

void GlicWebClientManager::OnPrimaryRenderProcessGone(
    base::TerminationStatus status) {
  blocked_navigation_ids_.clear();
  consecutive_guest_canonicalizations_ = 0;
  guest_load_stage_ = GuestLoadStage::kNotStarted;
  last_committed_page_type_.reset();
  guest_main_page_loaded_ = false;
  metrics_->OnProcessGone(status);
  DVLOG(1) << "Glic [WebClientManager] OnPrimaryRenderProcessGone, status="
           << std::to_underlying(status);
  guest_presentation_tracker_->Reset();
  pending_web_client_receiver_.reset();
  UnsetWebClient(GlicWebClientLifecycleEvent::kDisconnectedOnProcessGone);
  // On Android, termination of a background/hidden renderer process is reported
  // as TERMINATION_STATUS_NORMAL_TERMINATION because waitpid is not used for
  // Android service processes without a visible/strong binding. Any process
  // exit while the guest WebContents is still alive (outside browser shutdown)
  // leaves the guest unusable and must notify the delegate.
  if (!browser_shutdown::HasShutdownStarted() && delegate_) {
    delegate_->OnGuestProcessGone(status);
  }
  if (host_) {
    host_->UpdateNativeLoadingState();
  }
}

// static
ClientLoadErrorReason GlicWebClientManager::ReasonForGuestProcessGone(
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

// static
mojom::ClientLoadErrorReason
GlicWebClientManager::MojoReasonForGuestProcessGone(
    base::TerminationStatus status) {
  switch (ReasonForGuestProcessGone(status)) {
    case ClientLoadErrorReason::kGuestProcessGone:
      return mojom::ClientLoadErrorReason::kGuestProcessGone;
    case ClientLoadErrorReason::kGuestProcessCrashed:
      return mojom::ClientLoadErrorReason::kGuestProcessCrashed;
    case ClientLoadErrorReason::kGuestProcessKilled:
      return mojom::ClientLoadErrorReason::kGuestProcessKilled;
    case ClientLoadErrorReason::kGuestProcessOom:
      return mojom::ClientLoadErrorReason::kGuestProcessOom;
    case ClientLoadErrorReason::kGuestProcessLaunchFailed:
      return mojom::ClientLoadErrorReason::kGuestProcessLaunchFailed;
    case ClientLoadErrorReason::kGuestProcessIntegrityFailure:
      return mojom::ClientLoadErrorReason::kGuestProcessIntegrityFailure;
    default:
      NOTREACHED();
  }
}

}  // namespace glic
