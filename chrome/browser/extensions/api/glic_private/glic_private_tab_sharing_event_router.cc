// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"

#include <utility>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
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
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/event_args.h"
#include "mojo/public/cpp/bindings/receiver.h"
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

void DetachEvictedSession(base::WeakPtr<glic::GlicWebDocumentSession> session) {
  if (!session) {
    return;
  }
  session->ClearActiveModal();
  session->Detach();
}

}  // namespace

GlicPrivateTabSharingEventRouter::PinnedTabEligibilityTracker::
    PinnedTabEligibilityTracker() = default;
GlicPrivateTabSharingEventRouter::PinnedTabEligibilityTracker::
    ~PinnedTabEligibilityTracker() = default;
GlicPrivateTabSharingEventRouter::ObservedSession::ObservedSession() = default;
GlicPrivateTabSharingEventRouter::ObservedSession::~ObservedSession() = default;

GlicPrivateTabSharingEventRouter::GlicPrivateTabSharingEventRouter(
    content::BrowserContext* context)
    : browser_context_(context) {}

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
  is_shut_down_ = true;
  weak_ptr_factory_.InvalidateWeakPtrs();
  pinned_tab_trackers_.clear();
  sessions_.clear();
}

void GlicPrivateTabSharingEventRouter::ObserveDocumentSession(
    const std::string& document_id,
    glic::GlicWebDocumentSession& session) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return;
  }

  base::EraseIf(sessions_, [](const auto& kv) { return !kv.second->session; });

  auto it = sessions_.find(document_id);
  if (it != sessions_.end() && it->second->session.get() == &session) {
    if (!it->second->pinned_tabs_subscription) {
      RebindSharingManagerSubscriptions(document_id, *it->second);
    }
    SyncPinnedTabEligibilityTrackers();
    return;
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

  if (glic::GlicSharingManager* sharing_manager = session.sharing_manager()) {
    const auto pinned_tabs = sharing_manager->GetPinnedTabs();
    if (!pinned_tabs.empty()) {
      DispatchPinnedTabsChanged(document_id, pinned_tabs);
    }
  }
}

// static
BrowserContextKeyedAPIFactory<GlicPrivateTabSharingEventRouter>*
GlicPrivateTabSharingEventRouter::GetFactoryInstance() {
  return GlicPrivateTabSharingEventRouterFactory::GetInstance();
}

bool GlicPrivateTabSharingEventRouter::ValidateOrEvictObservedSession(
    const std::string& document_id) {
  if (is_shut_down_ || !browser_context_ ||
      browser_context_->ShutdownStarted()) {
    return false;
  }
  auto it = sessions_.find(document_id);
  if (it == sessions_.end()) {
    return false;
  }
  if (!it->second->session) {
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    return false;
  }
  if (!it->second->session->IsAttached()) {
    it->second->pinned_tabs_subscription = {};
    it->second->pinned_tab_data_subscription = {};
    it->second->favicon_subscribers.clear();
    SyncPinnedTabEligibilityTrackers();
    return false;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context_);
  if (!ValidateGeminiWebRenderFrameHost(profile, document_id).has_value()) {
    base::WeakPtr<glic::GlicWebDocumentSession> session = it->second->session;
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    if (session) {
      // Defer `Detach()` so we never re-enter `GlicSharingManager` (e.g. via
      // `UnpinAllTabs()`) while inside a pinned-tab notification callback.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&DetachEvictedSession, std::move(session)));
    }
    return false;
  }
  return true;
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
        PinnedTabEligibilityTracker& tracker = *existing_it->second;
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

      auto tracker = std::make_unique<PinnedTabEligibilityTracker>();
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
    PinnedTabEligibilityTracker& tracker) {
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
    if (!ValidateOrEvictObservedSession(doc_id)) {
      continue;
    }
    auto it = sessions_.find(doc_id);
    if (it != sessions_.end() && it->second->session &&
        it->second->session->sharing_manager()) {
      DispatchPinnedTabsChanged(
          doc_id, it->second->session->sharing_manager()->GetPinnedTabs());
      if (should_resend_favicon && tab_eligible) {
        DispatchTabFaviconPngChanged(doc_id, handle, resend_favicon_png);
      }
    }
  }
}

void GlicPrivateTabSharingEventRouter::RebindSharingManagerSubscriptions(
    const std::string& document_id,
    ObservedSession& entry) {
  entry.pinned_tabs_subscription = {};
  entry.pinned_tab_data_subscription = {};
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
  if (!ValidateOrEvictObservedSession(document_id)) {
    return;
  }
  auto it = sessions_.find(document_id);
  if (it == sessions_.end() || !it->second->session) {
    return;
  }
  glic::GlicSharingManager* sharing_manager =
      it->second->session->sharing_manager();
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
  auto it = sessions_.find(document_id);
  if (it == sessions_.end()) {
    return;
  }
  it->second->favicon_subscribers.erase(tab_handle);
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
    sessions_.erase(it);
    SyncPinnedTabEligibilityTrackers();
    return;
  }
  if (!is_attached || !it->second->session->IsAttached()) {
    it->second->pinned_tabs_subscription = {};
    it->second->pinned_tab_data_subscription = {};
    it->second->favicon_subscribers.clear();
    SyncPinnedTabEligibilityTrackers();
    return;
  }
  if (!ValidateOrEvictObservedSession(document_id)) {
    return;
  }
  it = sessions_.find(document_id);
  if (it == sessions_.end() || !it->second->session) {
    return;
  }

  RebindSharingManagerSubscriptions(document_id, *it->second);
  SyncPinnedTabEligibilityTrackers();
  if (glic::GlicSharingManager* sharing_manager =
          it->second->session->sharing_manager()) {
    DispatchPinnedTabsChanged(document_id, sharing_manager->GetPinnedTabs());
  }
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabsChanged(
    const std::string& document_id,
    const std::vector<raw_ptr<tabs::TabInterface>>& pinned_tabs) {
  if (!ValidateOrEvictObservedSession(document_id)) {
    return;
  }
  if (auto it = sessions_.find(document_id); it != sessions_.end()) {
    SyncPinnedTabFaviconSubscribers(document_id, *it->second, pinned_tabs);
  }
  SyncPinnedTabEligibilityTrackers();
  DispatchPinnedTabsChanged(document_id, pinned_tabs);
}

void GlicPrivateTabSharingEventRouter::OnPinnedTabDataChanged(
    const std::string& document_id,
    const glic::TabDataChange& change) {
  if (!ValidateOrEvictObservedSession(document_id)) {
    return;
  }
  auto it = sessions_.find(document_id);
  if (it == sessions_.end() || !it->second->session) {
    return;
  }

  glic::GlicSharingManager* sharing_manager =
      it->second->session->sharing_manager();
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
    if (tab && glic::IsTabEligibleForGlicContextSharing(tab)) {
      out_tabs.push_back(BuildTabSharingTabData(tab));
    }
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

  const std::string tab_id = base::NumberToString(tab_handle.raw_value());
  base::ListValue args_list;
  if (png_bytes.has_value() && !png_bytes->empty()) {
    args_list = api::glic_private::OnTabFaviconChanged::Create(
        document_id, tab_id, *png_bytes);
  } else {
    args_list.Append(document_id);
    args_list.Append(tab_id);
  }

  auto event_args = base::MakeRefCounted<EventArgs>(std::move(args_list));
  auto event = std::make_unique<Event>(
      events::GLIC_PRIVATE_ON_TAB_FAVICON_CHANGED,
      api::glic_private::OnTabFaviconChanged::kEventName, std::move(event_args),
      browser_context_);
  router->DispatchEventToExtension(extension_misc::kGlicExtensionId,
                                   std::move(event));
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
