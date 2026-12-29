// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_EVENT_ROUTER_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_EVENT_ROUTER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/circular_deque.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/weak_document_ptr.h"
#include "extensions/browser/browser_context_keyed_api_factory.h"
#include "extensions/browser/event_router.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

class SkBitmap;

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace glic {
struct TabDataChange;
}  // namespace glic

namespace extensions {

// Routes pinned-tab list and favicon updates from bound
// `GlicWebDocumentSession` instances to the Glic component extension
// (`glicPrivate.onPinnedTabsChanged` / `glicPrivate.onTabFaviconChanged`),
// strictly tagged with each session's
// `document_id`.
class GlicPrivateTabSharingEventRouter : public BrowserContextKeyedAPI,
                                         public EventRouter::Observer {
 public:
  explicit GlicPrivateTabSharingEventRouter(content::BrowserContext* context);
  ~GlicPrivateTabSharingEventRouter() override;

  GlicPrivateTabSharingEventRouter(const GlicPrivateTabSharingEventRouter&) =
      delete;
  GlicPrivateTabSharingEventRouter& operator=(
      const GlicPrivateTabSharingEventRouter&) = delete;

  static GlicPrivateTabSharingEventRouter* Get(
      content::BrowserContext* context);

  // KeyedService:
  void Shutdown() override;

  // EventRouter::Observer:
  void OnListenerAdded(const EventListenerInfo& details) override;
  void OnListenerRemoved(const EventListenerInfo& details) override;

  void ObserveDocumentSession(const std::string& document_id,
                              glic::GlicWebDocumentSession& session);

  // Marks `document_id`'s session as actively showing a GPCE `tab_picker.html`
  // popover so `GlicPinCandidateProvider` and `PageContextEligibilityHelper`
  // changes broadcast `glicPrivate.onPinCandidatesChanged`.
  void MarkSessionIframePickerActive(const std::string& document_id);

  // Marks `document_id`'s session as actively using the `kWeb` native web tab
  // picker so `GlicPinCandidateProvider` and `PageContextEligibilityHelper`
  // changes broadcast `glicPrivate.tabSharing.onPinCandidatesChanged`. Starts
  // or resets the live-observer inactivity expiry timer when activating or when
  // `trimmed_query` changes (so passive refreshes do not keep background
  // candidate observers alive indefinitely).
  void MarkSessionWebPickerActive(const std::string& document_id,
                                  std::u16string_view trimmed_query);

  // Returns true if a `kWeb` `getPinCandidates` call for `document_id` with
  // `trimmed_query` requires transient user activation on the host tab (i.e.
  // starting/re-arming a picker session or changing the search query; passive
  // same-query refreshes while `web_picker_active` do not require activation).
  bool DoesWebPickerQueryRequireUserActivation(
      const std::string& document_id,
      std::u16string_view trimmed_query) const;

  // Consumes one token from `document_id`'s per-session `kWeb`
  // `getPinCandidates` pull rate limiter. Returns false if the session has
  // exceeded its burst/refill budget.
  bool ConsumeWebPickerRateLimitToken(const std::string& document_id);

  // Records `handles` as recently surfaced candidates for `document_id` in
  // `kWeb` mode (bounded and cleared on detach, conversation switch, or
  // session eviction) so `pinTabs` only accepts tabs actually surfaced to the
  // web picker. Kept separate from the 60s live-observer inactivity timeout so
  // clicking a visible row after pausing >60s still succeeds.
  void RecordSurfacedWebCandidates(const std::string& document_id,
                                   const std::vector<tabs::TabHandle>& handles);

  // Returns true if `handle` was recently surfaced by `getPinCandidates` for
  // `document_id` in `kWeb` mode.
  bool IsWebCandidateSurfaced(const std::string& document_id,
                              tabs::TabHandle handle) const;

  // Rotates per-document opaque tab IDs and clears `kWeb` picker state when
  // `switchConversation` reuses a blank zero-state `GlicInstance` in-place
  // without triggering `OnSessionInstanceChanged`.
  void OnConversationSwitchedInPlace(const std::string& document_id);

  // Returns the per-document opaque 128-bit hex token identifying `handle` for
  // `document_id`'s attached session (minting one if not yet assigned), or
  // `std::nullopt` if `document_id` has no active observed session.
  std::optional<std::string> GetOrCreateOpaqueTabId(
      const std::string& document_id,
      tabs::TabHandle handle);

  // Resolves a per-document opaque tab ID previously issued for `document_id`'s
  // attached session back to its `tabs::TabHandle`.
  std::optional<tabs::TabHandle> ResolveOpaqueTabId(
      const std::string& document_id,
      std::string_view opaque_tab_id) const;
  std::optional<tabs::TabHandle> ResolveOpaqueTabId(
      const std::string& document_id,
      const base::UnguessableToken& token) const;

  void SetWebPickerInactivityTimeoutForTesting(base::TimeDelta timeout);
  void SetWebPickerRateLimitForTesting(double burst,
                                       base::TimeDelta refill_interval);
  std::optional<base::TimeTicks> GetWebPickerExpiryTimeForTesting(
      const std::string& document_id) const;
  void FireWebPickerExpiryForTesting(const std::string& document_id);
  bool IsWebPickerActiveForTesting(const std::string& document_id) const;
  bool HasCandidateObserverForTesting() const;
  std::optional<std::string> GetOpaqueTabIdForTesting(
      const std::string& document_id,
      tabs::TabHandle handle) const;

  // BrowserContextKeyedAPI:
  static BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter>*
  GetFactoryInstance();

 private:
  friend class BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter>;
  FRIEND_TEST_ALL_PREFIXES(GlicPrivateTabSharingEventRouterTest,
                           FaviconSubscriberSkipsInitialEmptyAndSendsClear);
  FRIEND_TEST_ALL_PREFIXES(GlicPrivateTabSharingEventRouterTest,
                           FaviconSubscriberDisconnectRemovesEntry);
  FRIEND_TEST_ALL_PREFIXES(GlicPrivateTabSharingEventRouterTest,
                           FaviconSubscriberEvictionDuringCallbackIsSafe);

  class PinnedTabFaviconSubscriber;
#if BUILDFLAG(IS_ANDROID)
  class AndroidTabWebContentsInitObserver;
#endif

  struct TabEligibilityTracker {
    TabEligibilityTracker();
    ~TabEligibilityTracker();

    base::WeakPtr<content::WebContents> observed_contents;
    std::optional<bool> last_was_eligible;
    bool refresh_posted = false;
    bool pending_favicon_resend = false;
    base::CallbackListSubscription eligibility_subscription;
    base::CallbackListSubscription will_discard_subscription;
    base::CallbackListSubscription will_detach_subscription;
#if BUILDFLAG(IS_ANDROID)
    std::unique_ptr<AndroidTabWebContentsInitObserver> android_init_observer;
#endif
  };

  struct SurfacedWebCandidate {
    tabs::TabHandle handle;
    content::WeakDocumentPtr document;
  };

  struct ObservedSession {
    ObservedSession();
    ~ObservedSession();

    bool is_picker_active() const {
      return iframe_picker_active || web_picker_active;
    }

    bool ClearWebPickerObserverState();
    bool ClearWebPickerState();
    bool ClearPickerState();
    void ClearOpaqueTabIds();

    base::WeakPtr<glic::GlicWebDocumentSession> session;
    OpaqueTabIdMap opaque_tab_ids;
    bool iframe_picker_active = false;
    bool web_picker_active = false;
    std::u16string last_web_query;
    base::circular_deque<SurfacedWebCandidate> surfaced_web_candidate_handles;
    base::OneShotTimer web_picker_expiry_timer;
    std::optional<double> web_picker_rate_tokens;
    base::TimeTicks last_web_picker_rate_refill;
    base::CallbackListSubscription instance_subscription;
    base::CallbackListSubscription pinned_tabs_subscription;
    base::CallbackListSubscription pinned_tab_data_subscription;
    base::CallbackListSubscription pin_candidates_subscription;
    base::flat_map<tabs::TabHandle, std::unique_ptr<PinnedTabFaviconSubscriber>>
        favicon_subscribers;
  };

  static const char* service_name() {
    return "GlicPrivateTabSharingEventRouter";
  }
  static const bool kServiceIsCreatedWithBrowserContext = false;
  static const bool kServiceIsCreatedInGuestMode = false;
  static const bool kServiceHasOwnInstanceInIncognito = false;
  static const bool kServiceRedirectedInIncognito = false;

  ObservedSession* FindSession(const std::string& document_id);
  const ObservedSession* FindSession(const std::string& document_id) const;
  ObservedSession* FindAttachedSession(const std::string& document_id);
  const ObservedSession* FindAttachedSession(
      const std::string& document_id) const;
  ObservedSession* ValidateOrEvictObservedSession(
      const std::string& document_id);
  void OnWebPickerExpired(const std::string& document_id);
  void RebindSharingManagerSubscriptions(const std::string& document_id,
                                         ObservedSession& entry);
  void SyncPinnedTabFaviconSubscribers(
      const std::string& document_id,
      ObservedSession& entry,
      const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs);
  void OnPinnedTabFaviconUpdated(std::string document_id,
                                 tabs::TabHandle tab_handle,
                                 const SkBitmap& bitmap);
  void OnPinnedTabFaviconSubscriberDisconnected(std::string document_id,
                                                tabs::TabHandle tab_handle);
  void AddFaviconSubscriberForTesting(
      const std::string& document_id,
      tabs::TabHandle tab_handle,
      mojo::PendingReceiver<glic::mojom::TabFaviconHandler> receiver);
  void SyncPinnedTabEligibilityTrackers();
  void RegisterEligibilitySubscriptionForTab(tabs::TabHandle handle,
                                             tabs::TabInterface* tab,
                                             TabEligibilityTracker& tracker);
  void OnTrackedPinnedTabEligibilityChanged(tabs::TabHandle handle);
  void MaybeBroadcastEligibilityChange(tabs::TabHandle handle);
  void BroadcastPinnedTabsRefreshForTab(tabs::TabHandle handle);
  void OnSessionInstanceChanged(const std::string& document_id,
                                bool is_attached);
  void OnPinnedTabsChanged(
      const std::string& document_id,
      const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs);
  void OnPinnedTabDataChanged(const std::string& document_id,
                              const glic::TabDataChange& change);

  void DispatchPinnedTabsChanged(
      const std::string& document_id,
      const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs);
  void DispatchTabFaviconPngChanged(
      const std::string& document_id,
      tabs::TabHandle tab_handle,
      std::optional<std::vector<uint8_t>> png_bytes);
  void DispatchPinCandidatesChanged(const std::string& document_id);

  void SyncCandidateObservers();
  void OnSessionPinCandidatesChanged(const std::string& document_id);
  void PostPinCandidatesBroadcast();
  void FlushPinCandidatesBroadcast();

  const raw_ptr<content::BrowserContext> browser_context_;
  bool is_shut_down_ = false;
  bool candidate_broadcast_posted_ = false;
  base::TimeDelta web_picker_inactivity_timeout_;
  double web_picker_rate_limit_burst_;
  base::TimeDelta web_picker_rate_limit_refill_interval_;
  base::flat_map<std::string, std::unique_ptr<ObservedSession>> sessions_;
  base::flat_map<tabs::TabHandle, std::unique_ptr<TabEligibilityTracker>>
      pinned_tab_trackers_;
  base::flat_map<tabs::TabHandle, std::unique_ptr<TabEligibilityTracker>>
      candidate_tab_trackers_;
  base::RepeatingCallback<
      void(const std::string&, tabs::TabHandle, const SkBitmap&)>
      on_favicon_updated_for_testing_;
  base::WeakPtrFactory<GlicPrivateTabSharingEventRouter> weak_ptr_factory_{
      this};
};

class GlicPrivateTabSharingEventRouterFactory
    : public BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter> {
 public:
  static GlicPrivateTabSharingEventRouterFactory* GetInstance();

 private:
  friend base::NoDestructor<GlicPrivateTabSharingEventRouterFactory>;

  GlicPrivateTabSharingEventRouterFactory();
  ~GlicPrivateTabSharingEventRouterFactory() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_EVENT_ROUTER_H_
