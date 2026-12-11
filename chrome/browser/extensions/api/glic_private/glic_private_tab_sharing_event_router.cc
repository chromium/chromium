// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"

#include <algorithm>
#include <ranges>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/extensions/glic_tab_picker_features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/event_args.h"
#include "extensions/common/extension_features.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/scoped_observation.h"
#include "chrome/browser/android/tab_android.h"
#endif

namespace extensions {

class GlicPrivateTabSharingEventRouter::PinnedTabFaviconSubscriber
    : public glic::mojom::TabFaviconHandler {
 public:
  PinnedTabFaviconSubscriber(GlicPrivateTabSharingEventRouter* router,
                             std::string document_id,
                             tabs::TabHandle tab_handle,
                             glic::GlicWebDocumentSession& session)
      : router_(router),
        document_id_(std::move(document_id)),
        tab_handle_(tab_handle) {
    session.SubscribeToTabFavicon(tab_handle_,
                                  receiver_.BindNewPipeAndPassRemote());
    receiver_.set_disconnect_handler(base::BindOnce(
        &PinnedTabFaviconSubscriber::OnDisconnected, base::Unretained(this)));
  }

  PinnedTabFaviconSubscriber(
      GlicPrivateTabSharingEventRouter* router,
      std::string document_id,
      tabs::TabHandle tab_handle,
      mojo::PendingReceiver<glic::mojom::TabFaviconHandler> receiver)
      : router_(router),
        document_id_(std::move(document_id)),
        tab_handle_(tab_handle),
        receiver_(this, std::move(receiver)) {
    receiver_.set_disconnect_handler(base::BindOnce(
        &PinnedTabFaviconSubscriber::OnDisconnected, base::Unretained(this)));
  }

  PinnedTabFaviconSubscriber(const PinnedTabFaviconSubscriber&) = delete;
  PinnedTabFaviconSubscriber& operator=(const PinnedTabFaviconSubscriber&) =
      delete;

  ~PinnedTabFaviconSubscriber() override = default;

  // glic::mojom::TabFaviconHandler:
  void OnTabFaviconChanged(const SkBitmap& favicon) override {
    const bool is_empty = favicon.empty() || favicon.drawsNothing();
    if (!has_received_update_) {
      has_received_update_ = true;
      if (is_empty) {
        return;
      }
    }
    // Copy `document_id_` before calling into `router_`, because
    // `ValidateOrEvictObservedSession()` may erase `this`.
    std::string document_id = document_id_;
    router_->OnPinnedTabFaviconUpdated(std::move(document_id), tab_handle_,
                                       favicon);
  }

 private:
  void OnDisconnected() {
    std::string document_id = document_id_;
    router_->OnPinnedTabFaviconSubscriberDisconnected(std::move(document_id),
                                                      tab_handle_);
  }

  const raw_ptr<GlicPrivateTabSharingEventRouter> router_;
  const std::string document_id_;
  const tabs::TabHandle tab_handle_;
  bool has_received_update_ = false;
  mojo::Receiver<glic::mojom::TabFaviconHandler> receiver_{this};
};
#if BUILDFLAG(IS_ANDROID)
class GlicPrivateTabSharingEventRouter::AndroidTabWebContentsInitObserver
    : public TabAndroid::Observer {
 public:
  AndroidTabWebContentsInitObserver(GlicPrivateTabSharingEventRouter* router,
                                    tabs::TabHandle handle,
                                    TabAndroid* tab_android)
      : router_(router), tab_handle_(handle) {
    if (tab_android) {
      observation_.Observe(tab_android);
    }
  }

  ~AndroidTabWebContentsInitObserver() override = default;

  void OnInitWebContents(TabAndroid* tab) override {
    if (!tab) {
      return;
    }
    auto it = router_->pinned_tab_trackers_.find(tab_handle_);
    if (it == router_->pinned_tab_trackers_.end()) {
      return;
    }
    content::WebContents* contents = tab->GetContents();
    it->second->observed_contents = contents ? contents->GetWeakPtr() : nullptr;
    router_->RegisterEligibilitySubscriptionForTab(tab_handle_, tab,
                                                   *it->second);
    router_->MaybeBroadcastEligibilityChange(tab_handle_);
  }

 private:
  const raw_ptr<GlicPrivateTabSharingEventRouter> router_;
  const tabs::TabHandle tab_handle_;
  base::ScopedObservation<TabAndroid, TabAndroid::Observer> observation_{this};
};
#endif

namespace {

constexpr base::TimeDelta kWebPickerInactivityTimeout = base::Seconds(60);
constexpr double kWebPickerRateLimitBurst = 10.0;
constexpr base::TimeDelta kWebPickerRateLimitRefillInterval =
    base::Milliseconds(250);
constexpr size_t kMaxSurfacedWebCandidateHandles = 20;

void DetachEvictedSession(base::WeakPtr<glic::GlicWebDocumentSession> session) {
  if (!session) {
    return;
  }
  session->ClearActiveModal();
  session->Detach();
}

bool HasLiveTabPickerSubframe(Profile* profile,
                              const std::string& document_id) {
  if (!profile || profile->IsOffTheRecord() || profile->ShutdownStarted() ||
      !base::FeatureList::IsEnabled(blink::features::kUnboundedElement) ||
      !IsGlicTabPickerIframeModeEnabled()) {
    return false;
  }
  auto validated_rfh = ValidateGeminiWebRenderFrameHost(profile, document_id);
  if (!validated_rfh.has_value()) {
    return false;
  }
  content::RenderFrameHost* main_rfh = *validated_rfh;
  bool found = false;
  main_rfh->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
        if (rfh == main_rfh) {
          return content::RenderFrameHost::FrameIterationAction::kContinue;
        }
        if (rfh->GetParent() != main_rfh ||
            rfh->GetParentOrOuterDocument() != main_rfh) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        if (IsValidGlicTabPickerSubframe(profile, rfh)) {
          found = true;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
      });
  return found;
}

}  // namespace

GlicPrivateTabSharingEventRouter::TabEligibilityTracker::
    TabEligibilityTracker() = default;
GlicPrivateTabSharingEventRouter::TabEligibilityTracker::
    ~TabEligibilityTracker() = default;

GlicPrivateTabSharingEventRouter::ObservedSession::ObservedSession() = default;
GlicPrivateTabSharingEventRouter::ObservedSession::~ObservedSession() = default;

bool GlicPrivateTabSharingEventRouter::ObservedSession::
    ClearWebPickerObserverState() {
  const bool had_web_observer =
      web_picker_active || web_picker_expiry_timer.IsRunning();
  web_picker_active = false;
  last_web_query.clear();
  web_picker_expiry_timer.Stop();
  return had_web_observer;
}

bool GlicPrivateTabSharingEventRouter::ObservedSession::ClearWebPickerState() {
  const bool had_web_observer = ClearWebPickerObserverState();
  const bool had_web_picker =
      had_web_observer || !surfaced_web_candidate_handles.empty();
  surfaced_web_candidate_handles.clear();
  return had_web_picker;
}

bool GlicPrivateTabSharingEventRouter::ObservedSession::ClearPickerState() {
  const bool had_web_picker = ClearWebPickerState();
  const bool had_picker = had_web_picker || iframe_picker_active ||
                          static_cast<bool>(pin_candidates_subscription);
  iframe_picker_active = false;
  pin_candidates_subscription = {};
  web_picker_rate_tokens.reset();
  last_web_picker_rate_refill = base::TimeTicks();
  return had_picker;
}

void GlicPrivateTabSharingEventRouter::ObservedSession::ClearOpaqueTabIds() {
  opaque_tab_ids.Clear();
}

GlicPrivateTabSharingEventRouter::GlicPrivateTabSharingEventRouter(
    content::BrowserContext* context)
    : browser_context_(context),
      web_picker_inactivity_timeout_(kWebPickerInactivityTimeout),
      web_picker_rate_limit_burst_(kWebPickerRateLimitBurst),
      web_picker_rate_limit_refill_interval_(
          kWebPickerRateLimitRefillInterval) {
  if (browser_context_) {
    if (EventRouter* router = EventRouter::Get(browser_context_)) {
      router->RegisterObserver(
          this, api::glic_private::OnPinCandidatesChanged::kEventName);
    }
  }
}

GlicPrivateTabSharingEventRouter::~GlicPrivateTabSharingEventRouter() {
  Shutdown();
}

// static
GlicPrivateTabSharingEventRouter* GlicPrivateTabSharingEventRouter::Get(
    content::BrowserContext* context) {
  return BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter>::Get(
      context);
}

void GlicPrivateTabSharingEventRouter::Shutdown() {
  if (is_shut_down_) {
    return;
  }
  is_shut_down_ = true;
  if (browser_context_) {
    if (EventRouter* router = EventRouter::Get(browser_context_)) {
      router->UnregisterObserver(this);
    }
  }
  candidate_broadcast_posted_ = false;
  weak_ptr_factory_.InvalidateWeakPtrs();
  candidate_tab_trackers_.clear();
  pinned_tab_trackers_.clear();
  sessions_.clear();
}

void GlicPrivateTabSharingEventRouter::OnListenerAdded(
    const EventListenerInfo& /*details*/) {
  // Active picker sessions opt in explicitly via
  // `MarkSessionIframePickerActive` / `MarkSessionWebPickerActive` when
  // `getPinCandidates()` is called, so mounting a collapsed picker or
  // connecting a port never spins up candidate observers eagerly.
}

void GlicPrivateTabSharingEventRouter::OnListenerRemoved(
    const EventListenerInfo& details) {
  if (details.extension_id != extension_misc::kGlicExtensionId ||
      details.event_name !=
          api::glic_private::OnPinCandidatesChanged::kEventName ||
      is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }
  EventRouter* router = EventRouter::Get(browser_context_);
  const bool has_candidates_listener =
      router && router->ExtensionHasEventListener(
                    extension_misc::kGlicExtensionId,
                    api::glic_private::OnPinCandidatesChanged::kEventName);
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  bool changed = false;
  for (const auto& [doc_id, observed] : sessions_) {
    if (observed->iframe_picker_active &&
        (!has_candidates_listener ||
         !HasLiveTabPickerSubframe(profile, doc_id))) {
      observed->iframe_picker_active = false;
      changed = true;
    }
    if (!has_candidates_listener && observed->ClearWebPickerObserverState()) {
      changed = true;
    }
  }
  if (changed) {
    SyncCandidateObservers();
  }
}

void GlicPrivateTabSharingEventRouter::ObserveDocumentSession(
    const std::string& document_id,
    glic::GlicWebDocumentSession& session) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }

  bool needs_candidate_sync = false;
  base::EraseIf(sessions_, [&](const auto& kv) {
    if (!kv.second->session) {
      needs_candidate_sync =
          needs_candidate_sync || kv.second->is_picker_active();
      return true;
    }
    return false;
  });

  if (ObservedSession* existing = FindSession(document_id)) {
    if (existing->session.get() == &session) {
      if (!existing->pinned_tabs_subscription) {
        RebindSharingManagerSubscriptions(document_id, *existing);
        needs_candidate_sync =
            needs_candidate_sync || existing->is_picker_active();
      }
      SyncPinnedTabEligibilityTrackers();
      if (needs_candidate_sync) {
        SyncCandidateObservers();
      }
      return;
    }
    if (existing->is_picker_active()) {
      needs_candidate_sync = true;
    }
  }
  auto entry = std::make_unique<ObservedSession>();
  entry->session = session.GetWeakPtr();
  entry->instance_subscription =
      session.AddInstanceChangedCallback(base::BindRepeating(
          &GlicPrivateTabSharingEventRouter::OnSessionInstanceChanged,
          weak_ptr_factory_.GetWeakPtr(), document_id));
  RebindSharingManagerSubscriptions(document_id, *entry);
  sessions_[document_id] = std::move(entry);
  SyncPinnedTabEligibilityTrackers();
  if (needs_candidate_sync) {
    SyncCandidateObservers();
  }

  if (glic::GlicSharingManager* sharing_manager = session.sharing_manager()) {
    const auto pinned_tabs = sharing_manager->GetPinnedTabs();
    if (!pinned_tabs.empty()) {
      DispatchPinnedTabsChanged(document_id, pinned_tabs);
    }
  }
}

void GlicPrivateTabSharingEventRouter::MarkSessionIframePickerActive(
    const std::string& document_id) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }
  EventRouter* router = EventRouter::Get(browser_context_);
  if (!router || !router->ExtensionHasEventListener(
                     extension_misc::kGlicExtensionId,
                     api::glic_private::OnPinCandidatesChanged::kEventName)) {
    return;
  }
  ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return;
  }
  entry->iframe_picker_active = true;
  SyncCandidateObservers();
}

void GlicPrivateTabSharingEventRouter::MarkSessionWebPickerActive(
    const std::string& document_id,
    std::u16string_view trimmed_query) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted() || !IsGlicTabPickerWebModeEnabled()) {
    return;
  }
  ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return;
  }
  const bool timer_was_running = entry->web_picker_expiry_timer.IsRunning();
  const bool should_arm_timer = !entry->web_picker_active ||
                                !timer_was_running ||
                                entry->last_web_query != trimmed_query;
  entry->last_web_query.assign(trimmed_query);
  EventRouter* router = EventRouter::Get(browser_context_);
  const bool has_candidates_listener =
      router && router->ExtensionHasEventListener(
                    extension_misc::kGlicExtensionId,
                    api::glic_private::OnPinCandidatesChanged::kEventName);
  if (has_candidates_listener) {
    entry->web_picker_active = true;
    // Arm/reset the live-observer inactivity timer when activating or when the
    // query changes so passive refreshes do not keep background observers alive
    // indefinitely.
    if (should_arm_timer) {
      entry->web_picker_expiry_timer.Start(
          FROM_HERE, web_picker_inactivity_timeout_,
          base::BindOnce(&GlicPrivateTabSharingEventRouter::OnWebPickerExpired,
                         weak_ptr_factory_.GetWeakPtr(), document_id));
    }
    SyncCandidateObservers();
  }
}

bool GlicPrivateTabSharingEventRouter::DoesWebPickerQueryRequireUserActivation(
    const std::string& document_id,
    std::u16string_view trimmed_query) const {
  if (is_shut_down_) {
    return true;
  }
  const ObservedSession* entry = FindSession(document_id);
  if (!entry || !entry->web_picker_active) {
    return true;
  }
  return entry->last_web_query != trimmed_query;
}

bool GlicPrivateTabSharingEventRouter::ConsumeWebPickerRateLimitToken(
    const std::string& document_id) {
  if (is_shut_down_) {
    return false;
  }
  ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return false;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (!entry->web_picker_rate_tokens.has_value()) {
    entry->web_picker_rate_tokens = web_picker_rate_limit_burst_;
    entry->last_web_picker_rate_refill = now;
  } else if (web_picker_rate_limit_refill_interval_.is_positive() &&
             now > entry->last_web_picker_rate_refill) {
    const double elapsed_tokens = (now - entry->last_web_picker_rate_refill) /
                                  web_picker_rate_limit_refill_interval_;
    entry->web_picker_rate_tokens =
        std::min(web_picker_rate_limit_burst_,
                 *entry->web_picker_rate_tokens + elapsed_tokens);
    entry->last_web_picker_rate_refill = now;
  }
  if (*entry->web_picker_rate_tokens < 1.0) {
    return false;
  }
  *entry->web_picker_rate_tokens -= 1.0;
  return true;
}

void GlicPrivateTabSharingEventRouter::RecordSurfacedWebCandidates(
    const std::string& document_id,
    const std::vector<tabs::TabHandle>& handles) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted() || !IsGlicTabPickerWebModeEnabled()) {
    return;
  }
  ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return;
  }
  auto& surfaced = entry->surfaced_web_candidate_handles;
  // Insert in reverse ranked order so top-ranked candidates (`handles[0]`) end
  // up at the back of the LRU deque and are evicted last.
  for (tabs::TabHandle handle : std::views::reverse(handles)) {
    tabs::TabInterface* tab = handle.Get();
    content::WebContents* contents = tab ? tab->GetContents() : nullptr;
    content::RenderFrameHost* main_rfh =
        contents ? contents->GetPrimaryMainFrame() : nullptr;
    if (!main_rfh) {
      continue;
    }
    auto existing =
        std::ranges::find(surfaced, handle, &SurfacedWebCandidate::handle);
    if (existing != surfaced.end()) {
      surfaced.erase(existing);
    }
    surfaced.push_back(SurfacedWebCandidate{
        .handle = handle,
        .document = main_rfh->GetWeakDocumentPtr(),
    });
    if (surfaced.size() > kMaxSurfacedWebCandidateHandles) {
      surfaced.pop_front();
    }
  }
}

bool GlicPrivateTabSharingEventRouter::IsWebCandidateSurfaced(
    const std::string& document_id,
    tabs::TabHandle handle) const {
  if (is_shut_down_) {
    return false;
  }
  const ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return false;
  }
  auto candidate_it = std::ranges::find(entry->surfaced_web_candidate_handles,
                                        handle, &SurfacedWebCandidate::handle);
  if (candidate_it == entry->surfaced_web_candidate_handles.end()) {
    return false;
  }
  tabs::TabInterface* tab = handle.Get();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  content::RenderFrameHost* primary_rfh =
      contents ? contents->GetPrimaryMainFrame() : nullptr;
  return primary_rfh != nullptr &&
         candidate_it->document.AsRenderFrameHostIfValid() == primary_rfh;
}

void GlicPrivateTabSharingEventRouter::OnConversationSwitchedInPlace(
    const std::string& document_id) {
  if (is_shut_down_) {
    return;
  }
  ObservedSession* entry = FindSession(document_id);
  if (!entry) {
    return;
  }
  const bool had_web_picker = entry->ClearWebPickerState();
  entry->ClearOpaqueTabIds();
  if (entry->iframe_picker_active || had_web_picker) {
    SyncCandidateObservers();
    if (entry->iframe_picker_active) {
      PostPinCandidatesBroadcast();
    }
  }
  entry->favicon_subscribers.clear();
  if (entry->session && entry->session->IsAttached()) {
    if (glic::GlicSharingManager* sharing_manager =
            entry->session->sharing_manager()) {
      const std::vector<raw_ptr<tabs::TabInterface>> pinned_tabs =
          sharing_manager->GetPinnedTabs();
      SyncPinnedTabFaviconSubscribers(document_id, *entry, pinned_tabs);
      DispatchPinnedTabsChanged(document_id, pinned_tabs);
    }
  }
}

std::optional<std::string>
GlicPrivateTabSharingEventRouter::GetOrCreateOpaqueTabId(
    const std::string& document_id,
    tabs::TabHandle handle) {
  if (is_shut_down_ || handle == tabs::TabHandle::Null()) {
    return std::nullopt;
  }
  ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return std::nullopt;
  }
  return entry->opaque_tab_ids
      .GetOrCreate(
          handle,
          [&]() {
            base::flat_set<tabs::TabHandle> protected_handles;
            if (entry->session->sharing_manager()) {
              for (tabs::TabInterface* tab :
                   entry->session->sharing_manager()->GetPinnedTabs()) {
                if (tab) {
                  protected_handles.insert(tab->GetHandle());
                }
              }
            }
            for (const SurfacedWebCandidate& candidate :
                 entry->surfaced_web_candidate_handles) {
              if (candidate.handle.Get()) {
                protected_handles.insert(candidate.handle);
              }
            }
            return protected_handles;
          },
          [](tabs::TabHandle h) { return h.Get() != nullptr; })
      .ToString();
}

std::optional<tabs::TabHandle>
GlicPrivateTabSharingEventRouter::ResolveOpaqueTabId(
    const std::string& document_id,
    std::string_view opaque_tab_id) const {
  if (is_shut_down_) {
    return std::nullopt;
  }
  const ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return std::nullopt;
  }
  return entry->opaque_tab_ids.Resolve(opaque_tab_id);
}

std::optional<tabs::TabHandle>
GlicPrivateTabSharingEventRouter::ResolveOpaqueTabId(
    const std::string& document_id,
    const base::UnguessableToken& token) const {
  if (is_shut_down_ || token.is_empty()) {
    return std::nullopt;
  }
  const ObservedSession* entry = FindAttachedSession(document_id);
  if (!entry) {
    return std::nullopt;
  }
  return entry->opaque_tab_ids.Resolve(token);
}

std::optional<std::string>
GlicPrivateTabSharingEventRouter::GetOpaqueTabIdForTesting(
    const std::string& document_id,
    tabs::TabHandle handle) const {
  const ObservedSession* entry = FindSession(document_id);
  if (!entry) {
    return std::nullopt;
  }
  std::optional<base::UnguessableToken> token =
      entry->opaque_tab_ids.FindToken(handle);
  if (!token.has_value()) {
    return std::nullopt;
  }
  return token->ToString();
}

void GlicPrivateTabSharingEventRouter::SetWebPickerInactivityTimeoutForTesting(
    base::TimeDelta timeout) {
  web_picker_inactivity_timeout_ = timeout;
}

void GlicPrivateTabSharingEventRouter::SetWebPickerRateLimitForTesting(
    double burst,
    base::TimeDelta refill_interval) {
  web_picker_rate_limit_burst_ = burst;
  web_picker_rate_limit_refill_interval_ = refill_interval;
  for (auto& [doc_id, observed] : sessions_) {
    observed->web_picker_rate_tokens.reset();
    observed->last_web_picker_rate_refill = base::TimeTicks();
  }
}

std::optional<base::TimeTicks>
GlicPrivateTabSharingEventRouter::GetWebPickerExpiryTimeForTesting(
    const std::string& document_id) const {
  const ObservedSession* entry = FindSession(document_id);
  if (!entry || !entry->web_picker_expiry_timer.IsRunning()) {
    return std::nullopt;
  }
  return entry->web_picker_expiry_timer.desired_run_time();
}

void GlicPrivateTabSharingEventRouter::FireWebPickerExpiryForTesting(
    const std::string& document_id) {
  if (ObservedSession* entry = FindSession(document_id);
      entry && entry->web_picker_expiry_timer.IsRunning()) {
    entry->web_picker_expiry_timer.FireNow();
  }
}

bool GlicPrivateTabSharingEventRouter::IsWebPickerActiveForTesting(
    const std::string& document_id) const {
  const ObservedSession* entry = FindSession(document_id);
  return entry && entry->web_picker_active;
}

void GlicPrivateTabSharingEventRouter::OnWebPickerExpired(
    const std::string& document_id) {
  if (is_shut_down_) {
    return;
  }
  ObservedSession* entry = FindSession(document_id);
  if (!entry) {
    return;
  }
  // Stop background candidate observation after inactivity, while preserving
  // `surfaced_web_candidate_handles` so clicking an already-visible picker row
  // after pausing >60s still works (subject to fresh user activation, live
  // eligibility, and same-document checks).
  entry->ClearWebPickerObserverState();
  SyncCandidateObservers();
}
// static
BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter>*
GlicPrivateTabSharingEventRouter::GetFactoryInstance() {
  return GlicPrivateTabSharingEventRouterFactory::GetInstance();
}

GlicPrivateTabSharingEventRouter::ObservedSession*
GlicPrivateTabSharingEventRouter::FindSession(const std::string& document_id) {
  auto it = sessions_.find(document_id);
  return it != sessions_.end() ? it->second.get() : nullptr;
}

const GlicPrivateTabSharingEventRouter::ObservedSession*
GlicPrivateTabSharingEventRouter::FindSession(
    const std::string& document_id) const {
  auto it = sessions_.find(document_id);
  return it != sessions_.end() ? it->second.get() : nullptr;
}

GlicPrivateTabSharingEventRouter::ObservedSession*
GlicPrivateTabSharingEventRouter::FindAttachedSession(
    const std::string& document_id) {
  ObservedSession* entry = FindSession(document_id);
  return entry && entry->session && entry->session->IsAttached() ? entry
                                                                 : nullptr;
}

const GlicPrivateTabSharingEventRouter::ObservedSession*
GlicPrivateTabSharingEventRouter::FindAttachedSession(
    const std::string& document_id) const {
  const ObservedSession* entry = FindSession(document_id);
  return entry && entry->session && entry->session->IsAttached() ? entry
                                                                 : nullptr;
}

GlicPrivateTabSharingEventRouter::ObservedSession*
GlicPrivateTabSharingEventRouter::ValidateOrEvictObservedSession(
    const std::string& document_id) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return nullptr;
  }
  auto it = sessions_.find(document_id);
  if (it == sessions_.end()) {
    return nullptr;
  }
  if (!it->second->session) {
    const bool had_picker = it->second->ClearPickerState();
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    if (had_picker) {
      SyncCandidateObservers();
    }
    return nullptr;
  }
  if (!it->second->session->IsAttached()) {
    const bool had_picker = it->second->ClearPickerState();
    it->second->ClearOpaqueTabIds();
    it->second->pinned_tabs_subscription = {};
    it->second->pinned_tab_data_subscription = {};
    it->second->favicon_subscribers.clear();
    SyncPinnedTabEligibilityTrackers();
    if (had_picker) {
      SyncCandidateObservers();
    }
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context_);
  if (!ValidateGeminiWebRenderFrameHost(profile, document_id).has_value()) {
    base::WeakPtr<glic::GlicWebDocumentSession> session = it->second->session;
    const bool had_picker = it->second->ClearPickerState();
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    if (had_picker) {
      SyncCandidateObservers();
    }
    if (session) {
      // Defer `Detach()` so we never re-enter `GlicSharingManager` (e.g. via
      // `UnpinAllTabs()`) while inside a pinned-tab notification callback.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&DetachEvictedSession, std::move(session)));
    }
    return nullptr;
  }
  return it->second.get();
}

void GlicPrivateTabSharingEventRouter::SyncPinnedTabEligibilityTrackers() {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    pinned_tab_trackers_.clear();
    return;
  }

  base::flat_set<tabs::TabHandle> active_pinned_handles;
  for (const auto& [doc_id, observed] : sessions_) {
    if (!observed->session || !observed->session->IsAttached()) {
      continue;
    }
    glic::GlicSharingManager* sharing_manager =
        observed->session->sharing_manager();
    if (!sharing_manager) {
      continue;
    }
    for (tabs::TabInterface* tab : sharing_manager->GetPinnedTabs()) {
      if (!tab) {
        continue;
      }
      const tabs::TabHandle handle = tab->GetHandle();
      active_pinned_handles.insert(handle);
      if (auto existing_it = pinned_tab_trackers_.find(handle);
          existing_it != pinned_tab_trackers_.end()) {
        TabEligibilityTracker& tracker = *existing_it->second;
        content::WebContents* contents = tab->GetContents();
        const bool contents_changed =
            tracker.observed_contents.get() != contents;
        if (contents_changed) {
          tracker.observed_contents =
              contents ? contents->GetWeakPtr() : nullptr;
        }
        if (contents_changed || !tracker.eligibility_subscription) {
          RegisterEligibilitySubscriptionForTab(handle, tab, tracker);
        }
        continue;
      }

      auto tracker = std::make_unique<TabEligibilityTracker>();
      content::WebContents* contents = tab->GetContents();
      tracker->observed_contents = contents ? contents->GetWeakPtr() : nullptr;
      tracker->last_was_eligible =
          glic::IsTabEligibleForGlicContextSharing(tab);
      RegisterEligibilitySubscriptionForTab(handle, tab, *tracker);
      tracker->will_discard_subscription =
          tab->RegisterWillDiscardContents(base::BindRepeating(
              [](base::WeakPtr<GlicPrivateTabSharingEventRouter> self,
                 tabs::TabHandle tab_handle, tabs::TabInterface* /*tab*/,
                 content::WebContents* /*old_contents*/,
                 content::WebContents* new_contents) {
                if (!self) {
                  return;
                }
                auto it = self->pinned_tab_trackers_.find(tab_handle);
                if (it != self->pinned_tab_trackers_.end()) {
                  it->second->observed_contents =
                      new_contents ? new_contents->GetWeakPtr() : nullptr;
                }
              },
              weak_ptr_factory_.GetWeakPtr(), handle));
      tracker->will_detach_subscription =
          tab->RegisterWillDetach(base::BindRepeating(
              [](base::WeakPtr<GlicPrivateTabSharingEventRouter> self,
                 tabs::TabHandle tab_handle, tabs::TabInterface* /*tab*/,
                 tabs::TabInterface::DetachReason reason) {
                if (self &&
                    reason == tabs::TabInterface::DetachReason::kDelete) {
                  self->pinned_tab_trackers_.erase(tab_handle);
                }
              },
              weak_ptr_factory_.GetWeakPtr(), handle));
#if BUILDFLAG(IS_ANDROID)
      if (TabAndroid* tab_android = TabAndroid::FromTabHandle(handle)) {
        tracker->android_init_observer =
            std::make_unique<AndroidTabWebContentsInitObserver>(this, handle,
                                                                tab_android);
      }
#endif
      pinned_tab_trackers_.emplace(handle, std::move(tracker));
    }
  }

  base::EraseIf(pinned_tab_trackers_, [&](const auto& pair) {
    return !active_pinned_handles.contains(pair.first);
  });
}

void GlicPrivateTabSharingEventRouter::RegisterEligibilitySubscriptionForTab(
    tabs::TabHandle handle,
    tabs::TabInterface* tab,
    TabEligibilityTracker& tracker) {
  tracker.eligibility_subscription = {};
  if (!tab) {
    return;
  }
  if (auto* helper = tabs::PageContextEligibilityHelper::From(tab)) {
    tracker.eligibility_subscription =
        helper->RegisterEligibilityChangeCallback(
            base::IgnoreArgs<optimization_guide::PageContextEligibilityStatus>(
                base::BindRepeating(&GlicPrivateTabSharingEventRouter::
                                        OnTrackedPinnedTabEligibilityChanged,
                                    weak_ptr_factory_.GetWeakPtr(), handle)));
  }
}

void GlicPrivateTabSharingEventRouter::OnTrackedPinnedTabEligibilityChanged(
    tabs::TabHandle handle) {
  MaybeBroadcastEligibilityChange(handle);
}

void GlicPrivateTabSharingEventRouter::MaybeBroadcastEligibilityChange(
    tabs::TabHandle handle) {
  auto it = pinned_tab_trackers_.find(handle);
  if (it == pinned_tab_trackers_.end()) {
    return;
  }
  tabs::TabInterface* tab = handle.Get();
  const bool now_eligible =
      tab && glic::IsTabEligibleForGlicContextSharing(tab);
  if (it->second->last_was_eligible.has_value() &&
      *it->second->last_was_eligible == now_eligible) {
    return;
  }
  const bool became_eligible = it->second->last_was_eligible.has_value() &&
                               !*it->second->last_was_eligible && now_eligible;
  it->second->last_was_eligible = now_eligible;
  it->second->pending_favicon_resend |= became_eligible;
  if (it->second->refresh_posted) {
    return;
  }
  it->second->refresh_posted = true;
  // Post asynchronously so observer/session eviction never destroys the
  // notifying eligibility subscription while its callback is on the stack.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &GlicPrivateTabSharingEventRouter::BroadcastPinnedTabsRefreshForTab,
          weak_ptr_factory_.GetWeakPtr(), handle));
}

void GlicPrivateTabSharingEventRouter::BroadcastPinnedTabsRefreshForTab(
    tabs::TabHandle handle) {
  if (is_shut_down_) {
    return;
  }
  bool should_resend_favicon = false;
  if (auto tracker_it = pinned_tab_trackers_.find(handle);
      tracker_it != pinned_tab_trackers_.end()) {
    tracker_it->second->refresh_posted = false;
    should_resend_favicon =
        std::exchange(tracker_it->second->pending_favicon_resend, false);
  }
  tabs::TabInterface* tab = handle.Get();
  const bool tab_eligible =
      tab && glic::IsTabEligibleForGlicContextSharing(tab);
  std::optional<std::vector<uint8_t>> resend_favicon_png;
  if (should_resend_favicon && tab_eligible) {
    resend_favicon_png = EncodeTabFaviconAsPng(tab);
  }
  std::vector<std::string> matching_docs;
  for (const auto& [doc_id, observed] : sessions_) {
    if (observed->session && observed->session->IsAttached() &&
        observed->session->sharing_manager() &&
        observed->session->sharing_manager()->IsTabPinned(handle)) {
      matching_docs.push_back(doc_id);
    }
  }
  for (const std::string& doc_id : matching_docs) {
    ObservedSession* entry = ValidateOrEvictObservedSession(doc_id);
    if (entry && entry->session->sharing_manager()) {
      DispatchPinnedTabsChanged(
          doc_id, entry->session->sharing_manager()->GetPinnedTabs());
      if (should_resend_favicon && tab_eligible) {
        DispatchTabFaviconPngChanged(doc_id, handle, resend_favicon_png);
      }
    }
  }
  if (std::ranges::any_of(sessions_, [](const auto& kv) {
        return kv.second->is_picker_active();
      })) {
    PostPinCandidatesBroadcast();
  }
}

void GlicPrivateTabSharingEventRouter::RebindSharingManagerSubscriptions(
    const std::string& document_id,
    ObservedSession& entry) {
  entry.pinned_tabs_subscription = {};
  entry.pinned_tab_data_subscription = {};
  entry.pin_candidates_subscription = {};
  entry.favicon_subscribers.clear();

  if (!entry.session || !entry.session->IsAttached()) {
    return;
  }

  entry.pinned_tabs_subscription =
      entry.session->AddPinnedTabsChangedCallback(base::BindRepeating(
          &GlicPrivateTabSharingEventRouter::OnPinnedTabsChanged,
          weak_ptr_factory_.GetWeakPtr(), document_id));
  entry.pinned_tab_data_subscription =
      entry.session->AddPinnedTabDataChangedCallback(base::BindRepeating(
          &GlicPrivateTabSharingEventRouter::OnPinnedTabDataChanged,
          weak_ptr_factory_.GetWeakPtr(), document_id));
  if (glic::GlicSharingManager* sharing_manager =
          entry.session->sharing_manager()) {
    SyncPinnedTabFaviconSubscribers(document_id, entry,
                                    sharing_manager->GetPinnedTabs());
  }
}

void GlicPrivateTabSharingEventRouter::SyncPinnedTabFaviconSubscribers(
    const std::string& document_id,
    ObservedSession& entry,
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  base::flat_set<tabs::TabHandle> desired_handles;
  for (tabs::TabInterface* tab : pinned_tabs) {
    if (tab) {
      desired_handles.insert(tab->GetHandle());
    }
  }
  base::EraseIf(entry.favicon_subscribers, [&](const auto& kv) {
    return !desired_handles.contains(kv.first);
  });
  if (!entry.session || !entry.session->IsAttached()) {
    return;
  }
  for (tabs::TabInterface* tab : pinned_tabs) {
    if (!tab) {
      continue;
    }
    tabs::TabHandle handle = tab->GetHandle();
    if (!entry.favicon_subscribers.contains(handle)) {
      entry.favicon_subscribers.emplace(
          handle, std::make_unique<PinnedTabFaviconSubscriber>(
                      this, document_id, handle, *entry.session));
    }
  }
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabFaviconUpdated(
    std::string document_id,
    tabs::TabHandle tab_handle,
    const SkBitmap& bitmap) {
  if (on_favicon_updated_for_testing_) {
    on_favicon_updated_for_testing_.Run(document_id, tab_handle, bitmap);
    return;
  }
  ObservedSession* entry = ValidateOrEvictObservedSession(document_id);
  if (!entry) {
    return;
  }
  glic::GlicSharingManager* sharing_manager = entry->session->sharing_manager();
  if (!sharing_manager || !sharing_manager->IsTabPinned(tab_handle)) {
    return;
  }
  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab || !glic::IsTabEligibleForGlicContextSharing(tab)) {
    return;
  }
  std::optional<std::vector<uint8_t>> png_bytes;
  if (!bitmap.empty() && !bitmap.drawsNothing()) {
    png_bytes =
        gfx::PNGCodec::EncodeBGRASkBitmap(bitmap,
                                          /*discard_transparency=*/false);
  }
  DispatchTabFaviconPngChanged(document_id, tab_handle, std::move(png_bytes));
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabFaviconSubscriberDisconnected(
    std::string document_id,
    tabs::TabHandle tab_handle) {
  if (ObservedSession* entry = FindSession(document_id)) {
    entry->favicon_subscribers.erase(tab_handle);
  }
}

void GlicPrivateTabSharingEventRouter::AddFaviconSubscriberForTesting(
    const std::string& document_id,
    tabs::TabHandle tab_handle,
    mojo::PendingReceiver<glic::mojom::TabFaviconHandler> receiver) {
  auto& entry = sessions_[document_id];
  if (!entry) {
    entry = std::make_unique<ObservedSession>();
  }
  entry->favicon_subscribers.emplace(
      tab_handle, std::make_unique<PinnedTabFaviconSubscriber>(
                      this, document_id, tab_handle, std::move(receiver)));
}

void GlicPrivateTabSharingEventRouter::OnSessionInstanceChanged(
    const std::string& document_id,
    bool is_attached) {
  auto it = sessions_.find(document_id);
  if (it == sessions_.end()) {
    return;
  }
  if (!it->second->session) {
    const bool had_picker = it->second->ClearPickerState();
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    if (had_picker) {
      SyncCandidateObservers();
    }
    return;
  }
  if (!is_attached || !it->second->session->IsAttached()) {
    const bool had_picker = it->second->ClearPickerState();
    it->second->ClearOpaqueTabIds();
    it->second->pinned_tabs_subscription = {};
    it->second->pinned_tab_data_subscription = {};
    it->second->favicon_subscribers.clear();
    SyncPinnedTabEligibilityTrackers();
    if (had_picker) {
      SyncCandidateObservers();
    }
    return;
  }
  ObservedSession* entry = ValidateOrEvictObservedSession(document_id);
  if (!entry) {
    return;
  }

  // Conversation changed: clear `kWeb` picker state, surfaced handles, and
  // per-conversation opaque tab tokens, then rebind sharing/candidate
  // subscriptions for the new instance.
  const bool had_web_picker = entry->ClearWebPickerState();
  entry->ClearOpaqueTabIds();
  RebindSharingManagerSubscriptions(document_id, *entry);
  SyncPinnedTabEligibilityTrackers();
  if (entry->iframe_picker_active || had_web_picker) {
    SyncCandidateObservers();
    if (entry->iframe_picker_active) {
      PostPinCandidatesBroadcast();
    }
  }
  if (glic::GlicSharingManager* sharing_manager =
          entry->session->sharing_manager()) {
    DispatchPinnedTabsChanged(document_id, sharing_manager->GetPinnedTabs());
  }
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabsChanged(
    const std::string& document_id,
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  ObservedSession* entry = ValidateOrEvictObservedSession(document_id);
  if (!entry) {
    return;
  }
  SyncPinnedTabFaviconSubscribers(document_id, *entry, pinned_tabs);
  SyncPinnedTabEligibilityTrackers();
  DispatchPinnedTabsChanged(document_id, pinned_tabs);
  if (ObservedSession* updated_entry = FindSession(document_id);
      updated_entry && updated_entry->is_picker_active()) {
    PostPinCandidatesBroadcast();
  }
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabDataChanged(
    const std::string& document_id,
    const glic::TabDataChange& change) {
  ObservedSession* entry = ValidateOrEvictObservedSession(document_id);
  if (!entry) {
    return;
  }

  glic::GlicSharingManager* sharing_manager = entry->session->sharing_manager();
  if (!sharing_manager) {
    return;
  }

  if (change.causes.HasAny({glic::TabDataChangeCause::kCrossDocNavigation,
                            glic::TabDataChangeCause::kTabChanged})) {
    SyncPinnedTabEligibilityTrackers();
  }

  if (change.causes.HasAny({glic::TabDataChangeCause::kTitle,
                            glic::TabDataChangeCause::kCrossDocNavigation,
                            glic::TabDataChangeCause::kSameDocNavigation,
                            glic::TabDataChangeCause::kTabChanged})) {
    if (change.tab_data) {
      MaybeBroadcastEligibilityChange(tabs::TabHandle(change.tab_data->tab_id));
    }
    DispatchPinnedTabsChanged(document_id, sharing_manager->GetPinnedTabs());
  }
}

void GlicPrivateTabSharingEventRouter::DispatchPinnedTabsChanged(
    const std::string& document_id,
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  EventRouter* router = EventRouter::Get(browser_context_);
  if (!router || !router->ExtensionHasEventListener(
                     extension_misc::kGlicExtensionId,
                     api::glic_private::OnPinnedTabsChanged::kEventName)) {
    return;
  }

  std::vector<api::glic_private::TabData> out_tabs;
  out_tabs.reserve(pinned_tabs.size());
  for (tabs::TabInterface* tab : pinned_tabs) {
    if (!tab || !glic::IsTabEligibleForGlicContextSharing(tab)) {
      continue;
    }
    std::optional<std::string> opaque_tab_id =
        GetOrCreateOpaqueTabId(document_id, tab->GetHandle());
    if (!opaque_tab_id.has_value()) {
      continue;
    }
    out_tabs.push_back(BuildTabSharingTabData(tab, std::move(*opaque_tab_id)));
  }

  auto event_args = base::MakeRefCounted<EventArgs>(
      api::glic_private::OnPinnedTabsChanged::Create(document_id, out_tabs));
  auto event = std::make_unique<Event>(
      events::GLIC_PRIVATE_ON_PINNED_TABS_CHANGED,
      api::glic_private::OnPinnedTabsChanged::kEventName, std::move(event_args),
      browser_context_);
  router->DispatchEventToExtension(extension_misc::kGlicExtensionId,
                                   std::move(event));
}

void GlicPrivateTabSharingEventRouter::DispatchTabFaviconPngChanged(
    const std::string& document_id,
    tabs::TabHandle tab_handle,
    std::optional<std::vector<uint8_t>> png_bytes) {
  EventRouter* router = EventRouter::Get(browser_context_);
  if (!router || !router->ExtensionHasEventListener(
                     extension_misc::kGlicExtensionId,
                     api::glic_private::OnTabFaviconChanged::kEventName)) {
    return;
  }

  std::optional<std::string> tab_id =
      GetOrCreateOpaqueTabId(document_id, tab_handle);
  if (!tab_id.has_value()) {
    return;
  }
  base::ListValue args_list;
  if (png_bytes.has_value() && !png_bytes->empty()) {
    args_list = api::glic_private::OnTabFaviconChanged::Create(
        document_id, *tab_id, *png_bytes);
  } else {
    args_list.Append(document_id);
    args_list.Append(*tab_id);
  }

  auto event_args = base::MakeRefCounted<EventArgs>(std::move(args_list));
  auto event = std::make_unique<Event>(
      events::GLIC_PRIVATE_ON_TAB_FAVICON_CHANGED,
      api::glic_private::OnTabFaviconChanged::kEventName, std::move(event_args),
      browser_context_);
  router->DispatchEventToExtension(extension_misc::kGlicExtensionId,
                                   std::move(event));
}

void GlicPrivateTabSharingEventRouter::DispatchPinCandidatesChanged(
    const std::string& document_id) {
  EventRouter* router = EventRouter::Get(browser_context_);
  if (!router || !router->ExtensionHasEventListener(
                     extension_misc::kGlicExtensionId,
                     api::glic_private::OnPinCandidatesChanged::kEventName)) {
    return;
  }

  auto event_args = base::MakeRefCounted<EventArgs>(
      api::glic_private::OnPinCandidatesChanged::Create(document_id));
  auto event = std::make_unique<Event>(
      events::GLIC_PRIVATE_ON_PIN_CANDIDATES_CHANGED,
      api::glic_private::OnPinCandidatesChanged::kEventName,
      std::move(event_args), browser_context_);
  router->DispatchEventToExtension(extension_misc::kGlicExtensionId,
                                   std::move(event));
}

void GlicPrivateTabSharingEventRouter::SyncCandidateObservers() {
  const bool iframe_mode_enabled =
      base::FeatureList::IsEnabled(blink::features::kUnboundedElement) &&
      IsGlicTabPickerIframeModeEnabled();
  const bool web_mode_enabled = IsGlicTabPickerWebModeEnabled();
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted() ||
      (!iframe_mode_enabled && !web_mode_enabled)) {
    for (const auto& [doc_id, observed] : sessions_) {
      observed->ClearPickerState();
    }
    candidate_tab_trackers_.clear();
    return;
  }

  bool has_active_picker_session = false;
  for (const auto& [doc_id, observed] : sessions_) {
    const bool should_observe = observed->is_picker_active() &&
                                observed->session &&
                                observed->session->IsAttached();
    if (should_observe) {
      has_active_picker_session = true;
      if (!observed->pin_candidates_subscription) {
        observed->pin_candidates_subscription =
            observed->session->AddPinCandidatesChangedCallback(
                base::BindRepeating(&GlicPrivateTabSharingEventRouter::
                                        OnSessionPinCandidatesChanged,
                                    weak_ptr_factory_.GetWeakPtr(), doc_id));
      }
    } else {
      observed->pin_candidates_subscription = {};
    }
  }
  if (!has_active_picker_session) {
    candidate_tab_trackers_.clear();
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context_);
  if (!profile) {
    candidate_tab_trackers_.clear();
    return;
  }

  std::vector<tabs::TabHandle> live_handles_vec;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (!browser || browser->GetProfile() != profile ||
            browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        TabListInterface* tab_list = TabListInterface::From(browser);
        if (!tab_list) {
          return true;
        }
        for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
          if (!tab) {
            continue;
          }
          const tabs::TabHandle handle = tab->GetHandle();
          live_handles_vec.push_back(handle);
          if (auto existing_it = candidate_tab_trackers_.find(handle);
              existing_it != candidate_tab_trackers_.end()) {
            TabEligibilityTracker& tracker = *existing_it->second;
            content::WebContents* contents = tab->GetContents();
            const bool contents_changed =
                tracker.observed_contents.get() != contents;
            if (contents_changed) {
              tracker.observed_contents =
                  contents ? contents->GetWeakPtr() : nullptr;
            }
            if (contents_changed || !tracker.eligibility_subscription) {
              tracker.eligibility_subscription = {};
              if (auto* helper =
                      tabs::PageContextEligibilityHelper::From(tab)) {
                tracker.eligibility_subscription =
                    helper->RegisterEligibilityChangeCallback(
                        base::IgnoreArgs<
                            optimization_guide::PageContextEligibilityStatus>(
                            base::BindRepeating(
                                &GlicPrivateTabSharingEventRouter::
                                    PostPinCandidatesBroadcast,
                                weak_ptr_factory_.GetWeakPtr())));
              }
            }
            continue;
          }
          auto tracker = std::make_unique<TabEligibilityTracker>();
          content::WebContents* contents = tab->GetContents();
          tracker->observed_contents =
              contents ? contents->GetWeakPtr() : nullptr;
          if (auto* helper = tabs::PageContextEligibilityHelper::From(tab)) {
            tracker->eligibility_subscription =
                helper->RegisterEligibilityChangeCallback(
                    base::IgnoreArgs<
                        optimization_guide::PageContextEligibilityStatus>(
                        base::BindRepeating(&GlicPrivateTabSharingEventRouter::
                                                PostPinCandidatesBroadcast,
                                            weak_ptr_factory_.GetWeakPtr())));
          }
          tracker->will_discard_subscription =
              tab->RegisterWillDiscardContents(base::BindRepeating(
                  [](base::WeakPtr<GlicPrivateTabSharingEventRouter> self,
                     tabs::TabHandle tab_handle, tabs::TabInterface* /*tab*/,
                     content::WebContents* /*old_contents*/,
                     content::WebContents* new_contents) {
                    if (!self) {
                      return;
                    }
                    auto it = self->candidate_tab_trackers_.find(tab_handle);
                    if (it != self->candidate_tab_trackers_.end()) {
                      it->second->observed_contents =
                          new_contents ? new_contents->GetWeakPtr() : nullptr;
                    }
                  },
                  weak_ptr_factory_.GetWeakPtr(), handle));
          tracker->will_detach_subscription =
              tab->RegisterWillDetach(base::BindRepeating(
                  [](base::WeakPtr<GlicPrivateTabSharingEventRouter> self,
                     tabs::TabHandle tab_handle, tabs::TabInterface* /*tab*/,
                     tabs::TabInterface::DetachReason reason) {
                    if (self &&
                        reason == tabs::TabInterface::DetachReason::kDelete) {
                      self->candidate_tab_trackers_.erase(tab_handle);
                    }
                  },
                  weak_ptr_factory_.GetWeakPtr(), handle));
          candidate_tab_trackers_.emplace(handle, std::move(tracker));
        }
        return true;
      });

  base::flat_set<tabs::TabHandle> live_handles(std::move(live_handles_vec));
  base::EraseIf(candidate_tab_trackers_, [&](const auto& pair) {
    return !live_handles.contains(pair.first);
  });
}

void GlicPrivateTabSharingEventRouter::OnSessionPinCandidatesChanged(
    const std::string& document_id) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }
  ObservedSession* entry = ValidateOrEvictObservedSession(document_id);
  if (!entry || !entry->is_picker_active()) {
    return;
  }
  EventRouter* router = EventRouter::Get(browser_context_);
  const bool has_candidates_listener =
      router && router->ExtensionHasEventListener(
                    extension_misc::kGlicExtensionId,
                    api::glic_private::OnPinCandidatesChanged::kEventName);
  Profile* profile = Profile::FromBrowserContext(browser_context_);
  const bool is_web_mode = IsGlicTabPickerWebModeEnabled();

  entry->iframe_picker_active = entry->iframe_picker_active &&
                                has_candidates_listener &&
                                HasLiveTabPickerSubframe(profile, document_id);
  if (!is_web_mode) {
    entry->ClearWebPickerState();
  } else if (!has_candidates_listener) {
    entry->ClearWebPickerObserverState();
  }

  if (!entry->is_picker_active()) {
    SyncCandidateObservers();
    return;
  }

  bool should_dispatch = entry->iframe_picker_active;
  if (!should_dispatch && entry->web_picker_active) {
    tabs::TabInterface* host_tab =
        entry->session ? entry->session->tab() : nullptr;
    content::WebContents* host_contents =
        host_tab ? host_tab->GetContents() : nullptr;
    should_dispatch =
        host_tab && host_tab->IsActivated() && host_contents &&
        host_contents->GetVisibility() != content::Visibility::HIDDEN;
  }

  SyncCandidateObservers();
  if (should_dispatch) {
    DispatchPinCandidatesChanged(document_id);
  }
}

bool GlicPrivateTabSharingEventRouter::HasCandidateObserverForTesting() const {
  return !candidate_tab_trackers_.empty() ||
         std::ranges::any_of(sessions_, [](const auto& kv) {
           return static_cast<bool>(kv.second->pin_candidates_subscription);
         });
}

void GlicPrivateTabSharingEventRouter::PostPinCandidatesBroadcast() {
  if (is_shut_down_ || candidate_broadcast_posted_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }
  candidate_broadcast_posted_ = true;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &GlicPrivateTabSharingEventRouter::FlushPinCandidatesBroadcast,
          weak_ptr_factory_.GetWeakPtr()));
}

void GlicPrivateTabSharingEventRouter::FlushPinCandidatesBroadcast() {
  candidate_broadcast_posted_ = false;
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }

  // Sweep dead sessions whose `GlicWebDocumentSession` was destroyed (e.g.
  // BFCache eviction without a detach notification).
  base::EraseIf(sessions_, [](const auto& kv) { return !kv.second->session; });

  EventRouter* router = EventRouter::Get(browser_context_);
  const bool has_candidates_listener =
      router && router->ExtensionHasEventListener(
                    extension_misc::kGlicExtensionId,
                    api::glic_private::OnPinCandidatesChanged::kEventName);
  Profile* profile = Profile::FromBrowserContext(browser_context_);

  std::vector<std::string> active_picker_docs;
  for (const auto& [doc_id, observed] : sessions_) {
    if (observed->is_picker_active()) {
      active_picker_docs.push_back(doc_id);
    }
  }

  const bool is_web_mode = IsGlicTabPickerWebModeEnabled();

  std::vector<std::string> active_docs;
  for (const std::string& doc_id : active_picker_docs) {
    ObservedSession* entry = ValidateOrEvictObservedSession(doc_id);
    if (!entry) {
      continue;
    }
    entry->iframe_picker_active = entry->iframe_picker_active &&
                                  has_candidates_listener &&
                                  HasLiveTabPickerSubframe(profile, doc_id);
    if (!is_web_mode) {
      entry->ClearWebPickerState();
    } else if (!has_candidates_listener) {
      entry->ClearWebPickerObserverState();
    }
    if (entry->iframe_picker_active) {
      active_docs.push_back(doc_id);
    } else if (entry->web_picker_active) {
      tabs::TabInterface* host_tab =
          entry->session ? entry->session->tab() : nullptr;
      content::WebContents* host_contents =
          host_tab ? host_tab->GetContents() : nullptr;
      if (host_tab && host_tab->IsActivated() && host_contents &&
          host_contents->GetVisibility() != content::Visibility::HIDDEN) {
        active_docs.push_back(doc_id);
      }
    }
  }

  SyncCandidateObservers();

  for (const std::string& doc_id : active_docs) {
    DispatchPinCandidatesChanged(doc_id);
  }
}

// static
GlicPrivateTabSharingEventRouterFactory*
GlicPrivateTabSharingEventRouterFactory::GetInstance() {
  static base::NoDestructor<GlicPrivateTabSharingEventRouterFactory> instance;
  return instance.get();
}

GlicPrivateTabSharingEventRouterFactory::
    GlicPrivateTabSharingEventRouterFactory() {
  DependsOn(EventRouterFactory::GetInstance());
  DependsOn(glic::GlicKeyedServiceFactory::GetInstance());
}

GlicPrivateTabSharingEventRouterFactory::
    ~GlicPrivateTabSharingEventRouterFactory() = default;

}  // namespace extensions
