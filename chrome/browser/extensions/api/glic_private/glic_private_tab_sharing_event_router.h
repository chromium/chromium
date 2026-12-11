// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_EVENT_ROUTER_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_TAB_SHARING_EVENT_ROUTER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "components/tabs/public/tab_interface.h"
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

  bool HasCandidateObserverForTesting() const;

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

  struct ObservedSession {
    ObservedSession();
    ~ObservedSession();

    base::WeakPtr<glic::GlicWebDocumentSession> session;
    bool iframe_picker_active = false;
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

  bool ValidateOrEvictObservedSession(const std::string& document_id);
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
