// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_CONTENTS_MANAGER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_CONTENTS_MANAGER_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/client_load_error.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/glic/host/glic_overlay.mojom-shared.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_web_client_connection.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/primary_main_frame_navigation_tracker.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "net/base/net_errors.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

class Profile;

namespace blink {
class WebInputEvent;
}  // namespace blink

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace pwc {
class PrivilegedWebContents;
}  // namespace pwc

namespace glic {

BASE_DECLARE_FEATURE(kGlicShowSecurityInterstitials);

class GlicGuestPresentationTracker;
class GlicWebContentsManager;
class GlicZoomController;
class Host;

// Summary of a finished or pre-commit blocked guest primary main frame
// navigation.
struct GuestNavigationInfo {
  GURL url;
  bool is_api_allowed = false;
  mojom::GuestPageType page_type = mojom::GuestPageType::kRegular;
  // `navigation_handle->GetNetErrorCode()` for committed navigations, or
  // `net::OK` for pre-commit blocked navigations.
  net::Error net_error = net::OK;
  // `navigation_handle->GetResponseHeaders()->response_code()` when HTTP
  // response headers are present, or `std::nullopt` otherwise.
  std::optional<int> http_response_code;
};

// Error state produced by a guest navigation, renderer crash, client failure,
// timeout, or blocking policy/profile condition.
struct GuestError {
  mojom::ErrorPanelType panel_type;
  ClientLoadError error;

  // Transient errors (e.g. offline, generic error, unavailable) are cleared by
  // subsequent guest progress and cause a reload on next show. Non-transient
  // errors (e.g. policy, sign-in, provider change) are not overwritten by
  // transient errors.
  bool is_transient() const;
  bool operator==(const GuestError&) const = default;
};

// Atomic lifecycle status of the guest WebContents owned by
// `GlicGuestContentsManager`. When `error` is present, `state` is always
// `GuestState::kLoading` and `main_page_loaded` is always `false`.
struct GuestStatus {
  GuestState state = GuestState::kLoading;
  std::optional<GuestError> error;
  bool main_page_loaded = false;

  static GuestStatus Loading() {
    return {GuestState::kLoading, std::nullopt, false};
  }
  static GuestStatus Ready(bool main_page_loaded = false) {
    return {GuestState::kReady, std::nullopt, main_page_loaded};
  }
  static GuestStatus Direct(GuestState state) {
    return {state, std::nullopt, false};
  }
  static GuestStatus Failed(mojom::ErrorPanelType panel_type,
                            ClientLoadError error) {
    return {GuestState::kLoading, GuestError{panel_type, std::move(error)},
            false};
  }

  bool is_loading() const {
    return state == GuestState::kLoading && !error.has_value();
  }

  bool operator==(const GuestStatus&) const = default;
};

// Manages the Glic web client and owns/observes the guest `WebContents`.
// Owned by GlicWebContentsManagerImpl.
class GlicGuestContentsManager : private PrimaryMainFrameNavigationTracker,
                                 private GlicWebClientConnection::Delegate {
 public:
  // Creates and owns the guest `PrivilegedWebContents`, configures its policy
  // and permission delegates, background color, and zoom controller, and starts
  // observing it.
  GlicGuestContentsManager(Profile* profile,
                           bool initially_hidden,
                           GlicWebContentsManager& owner);
  // Default constructor for tests and `FakeWebContentsManager` (no owned
  // `PrivilegedWebContents`; attach a test `WebContents` with
  // `AttachGuestContentsForTesting()`).
  GlicGuestContentsManager();
  ~GlicGuestContentsManager() override;

  GlicGuestContentsManager(const GlicGuestContentsManager&) = delete;
  GlicGuestContentsManager& operator=(const GlicGuestContentsManager&) = delete;

  // --- Owner (GlicWebContentsManagerImpl) ---

  void AttachToHost(Host* host);
  // Navigates the guest WebContents to the profile's Glic guest URL after
  // sizing it for the current panel / fallback viewport.
  void Load();
  // Applies the panel size (or `fallback_size`, cached size, or default
  // warming viewport) to the guest WebContents. If currently visible, also
  // marks the guest visible so it loads at full priority while unattached.
  void ApplySize(const gfx::Size& fallback_size);
  // Updates visibility on the guest WebContents.
  void SetVisibility(content::Visibility visibility);
  // Sets whether the guest WebContents is currently shown in the panel, used
  // to know when an actionable or submittable guest is on screen.
  void SetGuestMounted(bool mounted);
  // Performs a zoom action on the owned guest `PrivilegedWebContents`. No-op
  // when constructed without an owned `PrivilegedWebContents` (in tests).
  void Zoom(mojom::ZoomAction zoom_action, ZoomSource source);
  // Marks whether an owner-level blocking panel (e.g. policy, profile sign-in,
  // or provider change) currently supersedes the guest. When blocked,
  // bootstrap and loading timeouts are paused and guest status is reset to
  // loading.
  void SetBlocked(bool blocked);
  // Transitions the guest into `GuestState::kGuestError` (clearing any guest
  // overlay error) so the underlying guest page can be displayed directly.
  void ShowGuestForError();
  // Sets a guest error unless a non-transient guest error is already active
  // and `panel_type` is transient.
  void SetGuestError(mojom::ErrorPanelType panel_type, ClientLoadError error);
  // Clears any active guest error and resumes loading/timeout tracking.
  void ClearGuestError();

  content::WebContents* web_client_contents() const;
  bool IsCrashed() const;
  ObservableValueView<GuestStatus>& guest_status() const {
    return guest_status_.view();
  }
  // The state of the web client, or `kUninitialized` if there is none. Unlike
  // `web_client_access()`, this covers a client that was created but has not
  // finished initializing (`kWarmed`).
  mojom::WebClientState web_client_state() const;

  // --- Host ---

  GlicWebClientAccess* web_client_access() const {
    return connection_.web_client_access();
  }
  void WebClientInitialized();
  void UnsetWebClient();

  // --- Guest navigation & Mojo binding ---

  // Binds an incoming `WebClientHandler` receiver immediately if attached to a
  // `Host`, or stashes it as pending while warming.
  void BindWebClient(
      mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver);
  // Called when a guest navigation is cancelled before it commits. `page_type`
  // says why: kDisabledByAdmin, kSignInRequired (with the Workforce Auth Portal
  // URL in `blocked_url`), or kOriginBlocked (with the blocked navigation's URL
  // in `blocked_url`, when known).
  void OnGuestNavigationBlocked(int64_t navigation_id,
                                mojom::GuestPageType page_type,
                                const GURL& blocked_url = GURL());
  // Bounds consecutive canonicalization rewrites until a client connects to
  // prevent redirect loops.
  bool TryConsumeGuestCanonicalizationBudget();
  bool HasActiveOrPendingWebClient() const {
    return connection_.HasActiveOrPendingWebClient();
  }

  // --- Testing ---

  static ClientLoadErrorReason ReasonForGuestProcessGoneForTesting(
      base::TerminationStatus status);
  void AttachGuestContentsForTesting(content::WebContents* guest_contents);
  base::OneShotTimer& loading_timer_for_testing() { return loading_timer_; }
  ClientLoadErrorReason ReasonForClientLoadTimeoutForTesting() const;
  bool has_in_flight_navigation_for_testing() const {
    return HasInFlightNavigation();
  }
  std::optional<mojom::GuestPageType> last_committed_page_type_for_testing()
      const {
    return last_committed_page_type_;
  }
  bool has_pending_web_client_receiver_for_testing() const {
    return connection_.has_pending_receiver();
  }
  void DocumentOnLoadCompletedForTesting() {
    DocumentOnLoadCompletedInPrimaryMainFrame();
  }
  void OnWebClientStateChangedForTesting(mojom::WebClientState state) {
    connection_.OnWebClientStateChangedForTesting(state);  // IN-TEST
  }
  void HandleGuestNavigationOutcomeForTesting(
      const GuestNavigationInfo& navigation) {
    HandleGuestNavigationOutcome(navigation);
  }

 private:
  class Metrics;

  enum class GuestLoadStage {
    kNotStarted,
    kNavigationInProgress,
    kNavigationNotCommitted,
    kCommittedNonRegularOrDisallowed,
    kCommittedRegularBeforeOnload,
    kCommittedRegularAfterOnload,
  };

  // content::WebContentsObserver:
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;

  // PrimaryMainFrameNavigationTracker:
  void OnPrimaryNavigationStarted(
      content::NavigationHandle* navigation_handle) override;
  void OnPrimaryNavigationFinished(
      content::NavigationHandle* navigation_handle) override;
  void OnPrimaryRenderProcessGone(base::TerminationStatus status) override;

  // GlicWebClientConnection::Delegate:
  void OnWebClientPending() override;
  void OnWebClientCreated() override;
  void OnWebClientInitialized() override;
  void OnWebClientStateChanged(mojom::WebClientState state) override;

  static ClientLoadErrorReason ReasonForGuestProcessGone(
      base::TerminationStatus status);

  void AttachGuestContents(content::WebContents* guest_contents);
  bool HasNonTransientGuestError() const;
  void SetGuestStatus(GuestStatus status);
  void UpdateLoadingTimer();
  void OnLoadingTimeout();
  ClientLoadErrorReason ReasonForClientLoadTimeout() const;
  void HandleGuestNavigationOutcome(const GuestNavigationInfo& navigation);
  void StartBootstrap();
  void StopBootstrap();
  void OnActuationStateChanged(GlicActuationState state);
  void OnAwaitingResponseChanged(bool awaiting_response);
  void OnZoomLevelChange();
  void MaybeMarkGuestMainPageLoaded();

  std::unique_ptr<Metrics> metrics_;
  std::unique_ptr<GlicGuestPresentationTracker> guest_presentation_tracker_;

  raw_ptr<Profile> profile_ = nullptr;
  raw_ptr<Host> host_ = nullptr;

  std::unique_ptr<pwc::PrivilegedWebContents> privileged_guest_contents_;
  std::unique_ptr<GlicZoomController> zoom_controller_;

  // True if Glic is currently visible to the user (updated via
  // `SetVisibility()`).
  bool is_visible_ = false;
  // True while the owner has a blocking policy/profile/provider error panel.
  bool is_blocked_ = false;

  // Cached viewport size (from host panel or overlay) used to size the guest
  // before swap.
  gfx::Size cached_size_;

  // Keep-awake capture holds driven by the owning instance's actuation and
  // awaiting-response observables.
  base::ScopedClosureRunner guest_capture_runner_;
  // Keeps the hidden guest in kHiddenButPainting while awaiting a response
  // without holding a display wake lock.
  base::ScopedClosureRunner awaiting_response_capture_runner_;
  base::CallbackListSubscription actuation_state_subscription_;
  base::CallbackListSubscription awaiting_response_subscription_;

  // Primary-main-frame navigations that have already been handled as blocked,
  // avoiding duplicate notifications when multiple throttles or observers
  // detect the same blocked navigation.
  base::flat_set<int64_t> blocked_navigation_ids_;
  int consecutive_guest_canonicalizations_ = 0;
  GuestLoadStage guest_load_stage_ = GuestLoadStage::kNotStarted;
  std::optional<mojom::GuestPageType> last_committed_page_type_;
  ObservableValue<GuestStatus> guest_status_{GuestStatus::Loading()};
  base::OneShotTimer loading_timer_;

  // Declared after guest/metrics members so it tears down first.
  GlicWebClientConnection connection_{this};
  base::WeakPtrFactory<GlicGuestContentsManager> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_CONTENTS_MANAGER_H_
