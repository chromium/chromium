// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_web_host.h"

#include <cstdint>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/common/future_browser_features.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_provider.h"
#include "chrome/browser/glic/host/context/glic_tab_favicon_observer.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/location.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "ui/base/base_window.h"
#endif

namespace glic {

namespace {

WebHostId NextWebHostId() {
  static uint64_t next_id = 1;
  return WebHostId::FromUnsafeValue(next_id++);
}

bool IsProfileEnabledForWebTabSession(Profile* profile) {
  return profile && !profile->IsOffTheRecord() &&
         GlicEnabling::IsEnabledForProfile(profile);
}

bool IsLiveActivePrimaryMainFrame(content::RenderFrameHost* rfh) {
  return rfh && rfh->IsInPrimaryMainFrame() && rfh->IsActive() &&
         rfh->IsRenderFrameLive();
}

std::optional<std::string> NormalizeConversationId(
    const std::optional<std::string>& conversation_id) {
  if (!conversation_id.has_value() || conversation_id->empty()) {
    return std::nullopt;
  }
  return conversation_id;
}

}  // namespace

class GlicWebHost::WebContentsStateObserver
    : public content::WebContentsObserver {
 public:
  WebContentsStateObserver(GlicWebHost* owner,
                           content::WebContents* contents,
                           content::GlobalRenderFrameHostId bound_rfh_id)
      : content::WebContentsObserver(contents),
        owner_(owner),
        bound_rfh_id_(bound_rfh_id) {}
  WebContentsStateObserver(const WebContentsStateObserver&) = delete;
  WebContentsStateObserver& operator=(const WebContentsStateObserver&) = delete;
  ~WebContentsStateObserver() override = default;

  void OnVisibilityChanged(content::Visibility visibility) override {
    owner_->OnWebContentsVisibilityChanged(visibility !=
                                           content::Visibility::HIDDEN);
  }

  void RenderFrameHostStateChanged(
      content::RenderFrameHost* render_frame_host,
      content::RenderFrameHost::LifecycleState /*old_state*/,
      content::RenderFrameHost::LifecycleState new_state) override {
    if (!render_frame_host ||
        render_frame_host->GetGlobalId() != bound_rfh_id_) {
      return;
    }
    if (new_state == content::RenderFrameHost::LifecycleState::kActive) {
      owner_->OnBoundRenderFrameHostReactivated();
    } else {
      owner_->OnBoundRenderFrameHostDeactivated(
          new_state ==
          content::RenderFrameHost::LifecycleState::kInBackForwardCache);
    }
  }

  void RenderFrameDeleted(
      content::RenderFrameHost* render_frame_host) override {
    if (render_frame_host &&
        render_frame_host->GetGlobalId() == bound_rfh_id_) {
      owner_->OnBoundRenderFrameHostDeleted();
    }
  }

  void WasDiscarded() override { owner_->OnWebContentsDiscarded(); }

  void PrimaryPageChanged(content::Page& page) override {
    if (page.GetMainDocument().GetGlobalId() == bound_rfh_id_) {
      owner_->OnBoundRenderFrameHostReactivated();
    } else {
      content::RenderFrameHost* rfh =
          content::RenderFrameHost::FromID(bound_rfh_id_);
      const bool in_bfcache =
          rfh &&
          rfh->GetLifecycleState() ==
              content::RenderFrameHost::LifecycleState::kInBackForwardCache;
      owner_->OnBoundRenderFrameHostDeactivated(in_bfcache);
    }
  }

 private:
  const raw_ptr<GlicWebHost> owner_;
  const content::GlobalRenderFrameHostId bound_rfh_id_;
};

#if BUILDFLAG(IS_ANDROID)
class GlicWebHost::AndroidBrowserActivationObserver
    : public BrowserCollectionObserver {
 public:
  explicit AndroidBrowserActivationObserver(GlicWebHost* owner)
      : owner_(owner) {
    observation_.Observe(GlobalBrowserCollection::GetInstance());
  }
  AndroidBrowserActivationObserver(const AndroidBrowserActivationObserver&) =
      delete;
  AndroidBrowserActivationObserver& operator=(
      const AndroidBrowserActivationObserver&) = delete;
  ~AndroidBrowserActivationObserver() override = default;

  void OnBrowserActivated(BrowserWindowInterface* browser) override {
    owner_->OnAndroidBrowserActivationChanged(browser, true);
  }

  void OnBrowserDeactivated(BrowserWindowInterface* browser) override {
    owner_->OnAndroidBrowserActivationChanged(browser, false);
  }

 private:
  const raw_ptr<GlicWebHost> owner_;
  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      observation_{this};
};
#endif

GlicWebHost::GlicWebHost(tabs::TabInterface* tab,
                         content::RenderFrameHost& render_frame_host)
    : web_host_id_(NextWebHostId()),
      tab_(tab),
      bound_rfh_id_(render_frame_host.GetGlobalId()) {
  if (!tab_) {
    return;
  }

  is_tab_activated_ = tab_->IsActivated();
  did_activate_subscription_ = tab_->RegisterDidActivate(base::BindRepeating(
      &GlicWebHost::OnTabDidActivate, base::Unretained(this)));
  will_deactivate_subscription_ =
      tab_->RegisterWillDeactivate(base::BindRepeating(
          &GlicWebHost::OnTabWillDeactivate, base::Unretained(this)));
  will_detach_subscription_ = tab_->RegisterWillDetach(base::BindRepeating(
      &GlicWebHost::OnTabWillDetach, base::Unretained(this)));
  did_insert_subscription_ = tab_->RegisterDidInsert(base::BindRepeating(
      &GlicWebHost::OnTabDidInsert, base::Unretained(this)));
  will_discard_contents_subscription_ =
      tab_->RegisterWillDiscardContents(base::BindRepeating(
          &GlicWebHost::OnWillDiscardContents, base::Unretained(this)));

  BindBrowserWindowSubscriptions();
  BindSidePanelSubscription();
  StartWebContentsObservation(tab_->GetContents());
}

GlicWebHost::~GlicWebHost() {
  Detach();
}

bool GlicWebHost::CanAttach() const {
  if (!tab_) {
    return false;
  }
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromID(bound_rfh_id_);
  return IsLiveActivePrimaryMainFrame(rfh);
}

void GlicWebHost::SetInstance(InstanceDelegate* new_instance) {
  if (!CanAttach()) {
    Detach();
    return;
  }

  if (instance_delegate_ == new_instance) {
    return;
  }

  if (!new_instance) {
    Detach();
    return;
  }

  if (instance_delegate_) {
    will_be_destroyed_subscription_ = {};
    InstanceDelegate* old_instance = std::exchange(instance_delegate_, nullptr);
    last_detached_conversation_id_.reset();
    last_detached_bfcache_instance_id_.reset();
    is_active_ = false;
    old_instance->DetachWebTab(web_host_id_, DetachReason::kPermanent);
  }

  last_detached_conversation_id_.reset();
  last_detached_bfcache_instance_id_.reset();
  instance_delegate_ = new_instance;
  is_active_ = ComputeIsActive();
  will_be_destroyed_subscription_ =
      instance_delegate_->RegisterInstanceWillBeDestroyed(base::BindOnce(
          &GlicWebHost::OnInstanceWillBeDestroyed, base::Unretained(this)));
  instance_delegate_->AttachWebTab(web_host_id_, tab_, is_active_);

  // `AttachWebTab` can synchronously re-enter and repoint or detach
  // `instance_delegate_`; only notify if this attachment is still intact.
  if (instance_delegate_ == new_instance) {
    instance_changed_callbacks_.Notify(/*is_attached=*/true);
  }
}

void GlicWebHost::Detach(DetachReason reason) {
  if (!instance_delegate_) {
    is_active_ = false;
    return;
  }
  will_be_destroyed_subscription_ = {};
  InstanceDelegate* old_instance = std::exchange(instance_delegate_, nullptr);
  last_detached_conversation_id_ = old_instance->conversation_id();
  last_detached_bfcache_instance_id_ =
      (reason == DetachReason::kBackForwardCache &&
       !last_detached_conversation_id_.has_value())
          ? std::optional<InstanceId>(old_instance->id())
          : std::nullopt;
  is_active_ = false;
  old_instance->DetachWebTab(web_host_id_, reason);
  instance_changed_callbacks_.Notify(/*is_attached=*/false);
}

base::CallbackListSubscription GlicWebHost::AddInstanceChangedCallback(
    InstanceChangedCallback callback) {
  return instance_changed_callbacks_.Add(std::move(callback));
}

base::CallbackListSubscription GlicWebHost::AddBackForwardCacheEvictedCallback(
    base::RepeatingClosure callback) {
  return bfcache_evicted_callbacks_.Add(std::move(callback));
}

base::CallbackListSubscription GlicWebHost::AddReactivatedCallback(
    base::RepeatingClosure callback) {
  return reactivated_callbacks_.Add(std::move(callback));
}

void GlicWebHost::BindBrowserWindowSubscriptions() {
  ClearBrowserWindowSubscriptions();
  if (!tab_) {
    has_browser_window_ = false;
    is_browser_active_ = false;
    return;
  }

  BrowserWindowInterface* browser_window = tab_->GetBrowserWindowInterface();
  if (!browser_window) {
    has_browser_window_ = false;
    is_browser_active_ = false;
    return;
  }

  has_browser_window_ = true;
#if !BUILDFLAG(IS_ANDROID)
  is_browser_active_ = glic::IsActive(browser_window);
  browser_became_active_subscription_ =
      browser_window->RegisterDidBecomeActive(base::BindRepeating(
          &GlicWebHost::OnBrowserWindowBecameActive, base::Unretained(this)));
  browser_became_inactive_subscription_ =
      browser_window->RegisterDidBecomeInactive(base::BindRepeating(
          &GlicWebHost::OnBrowserWindowBecameInactive, base::Unretained(this)));
#else
  is_browser_active_ =
      browser_window->GetWindow() && browser_window->GetWindow()->IsActive();
  android_browser_activation_observer_ =
      std::make_unique<AndroidBrowserActivationObserver>(this);
#endif
}

void GlicWebHost::ClearBrowserWindowSubscriptions() {
#if !BUILDFLAG(IS_ANDROID)
  browser_became_active_subscription_ = {};
  browser_became_inactive_subscription_ = {};
#else
  android_browser_activation_observer_.reset();
#endif
}

void GlicWebHost::BindSidePanelSubscription() {
  ClearSidePanelSubscription();
  if (!tab_) {
    return;
  }
  if (auto* sp_coordinator = GlicSidePanelCoordinator::GetForTab(tab_)) {
    side_panel_state_subscription_ =
        sp_coordinator->AddStateCallback(base::BindRepeating(
            &GlicWebHost::OnSidePanelStateChanged, base::Unretained(this)));
  }
  if (Profile* profile = tab_->GetProfile()) {
    if (GlicKeyedService* service =
            GlicKeyedServiceFactory::GetGlicKeyedService(profile,
                                                         /*create=*/false)) {
      global_show_hide_subscription_ =
          service->instance_coordinator().AddGlobalShowHideCallback(
              base::BindRepeating(&GlicWebHost::UpdateActiveState,
                                  base::Unretained(this)));
    }
  }
}

void GlicWebHost::ClearSidePanelSubscription() {
  side_panel_state_subscription_ = {};
  global_show_hide_subscription_ = {};
}

void GlicWebHost::StartWebContentsObservation(content::WebContents* contents) {
  if (!contents) {
    ClearWebContentsObservation();
    return;
  }
  is_contents_visible_ =
      contents->GetVisibility() != content::Visibility::HIDDEN;
  web_contents_observer_ =
      std::make_unique<WebContentsStateObserver>(this, contents, bound_rfh_id_);
}

void GlicWebHost::ClearWebContentsObservation() {
  web_contents_observer_.reset();
  is_contents_visible_ = false;
}

bool GlicWebHost::ComputeIsActive() const {
  if (!tab_ || !instance_delegate_) {
    return false;
  }

  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromID(bound_rfh_id_);
  if (!IsLiveActivePrimaryMainFrame(rfh)) {
    return false;
  }

  // When an active Glic Side Panel embedder is showing on the same tab, Side
  // Panel takes precedence for `active_instance_` while open; an inactive
  // placeholder (`GlicInactiveSidePanelUi`, e.g. while detached to Floaty or
  // after Floaty closes) does not block this Gemini Web tab. Closing Side Panel
  // (`kClosed`) or peeking the Android bottom sheet (`kPeek`) restores
  // activation to this Gemini Web tab's instance. Also yield during
  // `kBackgrounded` so observer ordering inside `ActivateTab` (`kShown` ->
  // `kBackgrounded` before `GlicWebHost::OnTabWillDeactivate`, or
  // `kBackgrounded` -> `kShown`/`kPeek` on reactivation) cannot transiently
  // activate `web_instance` and overwrite `active_instance_`.
  if (auto* sp_coordinator = GlicSidePanelCoordinator::GetForTab(tab_)) {
    const auto state = sp_coordinator->state();
    if (state == GlicSidePanelCoordinator::State::kBackgrounded) {
      return false;
    }
    if (state == GlicSidePanelCoordinator::State::kShown &&
        instance_delegate_->IsActiveSidePanelShowingForTab(*tab_)) {
      return false;
    }
  }
  return is_tab_activated_ && is_contents_visible_ && has_browser_window_ &&
         is_browser_active_;
}

void GlicWebHost::UpdateActiveState() {
  const bool new_active = ComputeIsActive();
  if (is_active_ == new_active) {
    return;
  }
  is_active_ = new_active;
  if (instance_delegate_) {
    instance_delegate_->SetWebTabActive(web_host_id_, is_active_);
  }
}

void GlicWebHost::OnTabDidActivate(tabs::TabInterface* /*tab*/) {
  is_tab_activated_ = true;
#if BUILDFLAG(IS_ANDROID)
  // Re-sync the window pointer/active state here in case `OnTabDidInsert`
  // ran before `TabModelJniBridge::TabAddedToModel()` updated
  // `TabAndroid::session_window_id_` during a cross-window reparenting.
  if (tab_) {
    if (BrowserWindowInterface* browser_window =
            tab_->GetBrowserWindowInterface()) {
      has_browser_window_ = true;
      is_browser_active_ = browser_window->GetWindow() &&
                           browser_window->GetWindow()->IsActive();
      if (!android_browser_activation_observer_) {
        android_browser_activation_observer_ =
            std::make_unique<AndroidBrowserActivationObserver>(this);
      }
    }
  }
#endif
  UpdateActiveState();
}

void GlicWebHost::OnTabWillDeactivate(tabs::TabInterface* /*tab*/) {
  is_tab_activated_ = false;
  UpdateActiveState();
}

void GlicWebHost::OnTabWillDetach(tabs::TabInterface* /*tab*/,
                                  tabs::TabInterface::DetachReason reason) {
#if BUILDFLAG(IS_ANDROID)
  weak_ptr_factory_.InvalidateWeakPtrs();
#endif
  ClearBrowserWindowSubscriptions();
  ClearSidePanelSubscription();
  has_browser_window_ = false;
  is_browser_active_ = false;

  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    did_activate_subscription_ = {};
    will_deactivate_subscription_ = {};
    will_detach_subscription_ = {};
    did_insert_subscription_ = {};
    will_discard_contents_subscription_ = {};
    ClearWebContentsObservation();
    tab_ = nullptr;
    if (instance_delegate_) {
      Detach(DetachReason::kPermanent);
    } else if (last_detached_bfcache_instance_id_.has_value()) {
      last_detached_bfcache_instance_id_.reset();
      bfcache_evicted_callbacks_.Notify();
    }
    return;
  }

  UpdateActiveState();
}

void GlicWebHost::OnTabDidInsert(tabs::TabInterface* /*tab*/) {
  if (!tab_) {
    return;
  }
  is_tab_activated_ = tab_->IsActivated();
  if (content::WebContents* contents = tab_->GetContents()) {
    is_contents_visible_ =
        contents->GetVisibility() != content::Visibility::HIDDEN;
  }
  BindBrowserWindowSubscriptions();
  BindSidePanelSubscription();
  UpdateActiveState();
#if BUILDFLAG(IS_ANDROID)
  // On Android, `TabCollectionTabModelImpl.addTab` invokes
  // `Tab.onAddedToTabModel` (`RegisterDidInsert`) before `tabAddedToModel`
  // updates `TabAndroid::session_window_id_` to the destination window. Post a
  // follow-up refresh so window activation reflects the destination window once
  // reparenting finishes.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&GlicWebHost::RefreshBrowserWindowAfterInsert,
                                weak_ptr_factory_.GetWeakPtr()));
#endif
}

void GlicWebHost::OnWillDiscardContents(
    tabs::TabInterface* /*tab*/,
    content::WebContents* /*old_contents*/,
    content::WebContents* /*new_contents*/) {
  OnWebContentsDiscarded();
}

void GlicWebHost::OnWebContentsDiscarded() {
#if BUILDFLAG(IS_ANDROID)
  weak_ptr_factory_.InvalidateWeakPtrs();
#endif
  ClearBrowserWindowSubscriptions();
  ClearSidePanelSubscription();
  did_activate_subscription_ = {};
  will_deactivate_subscription_ = {};
  will_detach_subscription_ = {};
  did_insert_subscription_ = {};
  will_discard_contents_subscription_ = {};
  ClearWebContentsObservation();
  has_browser_window_ = false;
  is_browser_active_ = false;
  is_tab_activated_ = false;
  tab_ = nullptr;
  if (instance_delegate_) {
    Detach(DetachReason::kPermanent);
  } else if (last_detached_bfcache_instance_id_.has_value()) {
    last_detached_bfcache_instance_id_.reset();
    bfcache_evicted_callbacks_.Notify();
  }
}

void GlicWebHost::OnSidePanelStateChanged(
    GlicSidePanelCoordinator::State /*state*/) {
  UpdateActiveState();
}

#if !BUILDFLAG(IS_ANDROID)
void GlicWebHost::OnBrowserWindowBecameActive(
    BrowserWindowInterface* /*browser_window*/) {
  is_browser_active_ = true;
  UpdateActiveState();
}

void GlicWebHost::OnBrowserWindowBecameInactive(
    BrowserWindowInterface* /*browser_window*/) {
  is_browser_active_ = false;
  UpdateActiveState();
}
#else
void GlicWebHost::OnAndroidBrowserActivationChanged(
    BrowserWindowInterface* browser_window,
    bool is_active) {
  if (!tab_ || tab_->GetBrowserWindowInterface() != browser_window) {
    return;
  }
  has_browser_window_ = true;
  is_browser_active_ = is_active;
  UpdateActiveState();
}

void GlicWebHost::RefreshBrowserWindowAfterInsert() {
  if (!tab_) {
    return;
  }
  is_tab_activated_ = tab_->IsActivated();
  if (content::WebContents* contents = tab_->GetContents()) {
    is_contents_visible_ =
        contents->GetVisibility() != content::Visibility::HIDDEN;
  }
  BindBrowserWindowSubscriptions();
  BindSidePanelSubscription();
  UpdateActiveState();
}
#endif

void GlicWebHost::OnWebContentsVisibilityChanged(bool is_visible) {
  is_contents_visible_ = is_visible;
  UpdateActiveState();
}

void GlicWebHost::OnBoundRenderFrameHostDeactivated(bool entered_bfcache) {
  if (entered_bfcache) {
    Detach(DetachReason::kBackForwardCache);
    return;
  }
  if (instance_delegate_) {
    Detach(DetachReason::kPermanent);
  } else if (last_detached_bfcache_instance_id_.has_value()) {
    last_detached_bfcache_instance_id_.reset();
    bfcache_evicted_callbacks_.Notify();
  }
}

void GlicWebHost::OnBoundRenderFrameHostReactivated() {
  if (!tab_ || instance_delegate_) {
    return;
  }
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromID(bound_rfh_id_);
  if (!IsLiveActivePrimaryMainFrame(rfh)) {
    return;
  }
  reactivated_callbacks_.Notify();
}

void GlicWebHost::OnBoundRenderFrameHostDeleted() {
  ClearWebContentsObservation();
  if (instance_delegate_) {
    Detach(DetachReason::kPermanent);
  } else if (last_detached_bfcache_instance_id_.has_value()) {
    last_detached_bfcache_instance_id_.reset();
    bfcache_evicted_callbacks_.Notify();
  }
}

void GlicWebHost::OnInstanceWillBeDestroyed() {
  will_be_destroyed_subscription_ = {};
  last_detached_conversation_id_.reset();
  last_detached_bfcache_instance_id_.reset();
  instance_delegate_ = nullptr;
  is_active_ = false;
  instance_changed_callbacks_.Notify(/*is_attached=*/false);
}

DOCUMENT_USER_DATA_KEY_IMPL(GlicWebDocumentSession);

GlicWebDocumentSession::GlicWebDocumentSession(content::RenderFrameHost* rfh)
    : content::DocumentUserData<GlicWebDocumentSession>(rfh) {}

GlicWebDocumentSession::~GlicWebDocumentSession() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  ClearActiveModal();
  web_host_bfcache_evicted_subscription_ = {};
  web_host_reactivated_subscription_ = {};
  const bool was_attached = IsAttached();
  if (web_host_) {
    web_host_->Detach();
  }
  ReleaseCachedBlankInstance();
  web_host_instance_subscription_ = {};
  web_host_.reset();
  if (!was_attached) {
    // Notify observers when a previously detached session (e.g., evicted from
    // BFCache) is destroyed so registries keyed by document_id drop it.
    instance_changed_callbacks_.Notify(/*is_attached=*/false);
  }
}

// static
GlicWebDocumentSession* GlicWebDocumentSession::EnsureForCurrentDocument(
    content::RenderFrameHost* rfh) {
  return EnsureForCurrentDocument(rfh, std::nullopt);
}

// static
GlicWebDocumentSession* GlicWebDocumentSession::EnsureForCurrentDocument(
    content::RenderFrameHost* rfh,
    const std::optional<std::string>& initial_conversation_id) {
  if (!IsLiveActivePrimaryMainFrame(rfh)) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(rfh->GetBrowserContext());
  if (!IsProfileEnabledForWebTabSession(profile)) {
    if (auto* existing = GetForCurrentDocument(rfh)) {
      existing->ClearActiveModal();
      existing->Detach();
    }
    return nullptr;
  }

  content::WebContents* contents =
      content::WebContents::FromRenderFrameHost(rfh);
  tabs::TabInterface* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  if (!tab) {
    return nullptr;
  }

  GlicWebDocumentSession* session = GetOrCreateForCurrentDocument(rfh);
  if (!session->IsAttached() &&
      !session->Attach(tab, initial_conversation_id)) {
    return nullptr;
  }

  return session;
}

bool GlicWebDocumentSession::IsAttached() const {
  return web_host_ && web_host_->IsAttached();
}

bool GlicWebDocumentSession::IsActive() const {
  return web_host_ && web_host_->IsActive();
}

void GlicWebDocumentSession::Detach() {
  ReleaseCachedBlankInstance();
  if (web_host_) {
    web_host_->Detach();
  }
}

tabs::TabInterface* GlicWebDocumentSession::tab() const {
  return web_host_ ? web_host_->tab() : nullptr;
}

std::optional<InstanceId> GlicWebDocumentSession::instance_id() const {
  return web_host_ ? web_host_->instance_id() : std::nullopt;
}

std::optional<std::string> GlicWebDocumentSession::conversation_id() const {
  return web_host_ ? web_host_->conversation_id() : std::nullopt;
}

GlicSharingManager* GlicWebDocumentSession::sharing_manager() const {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  return delegate ? &delegate->GetSharingManagerInternal() : nullptr;
}

std::vector<tabs::TabHandle> GlicWebDocumentSession::GetInstanceWebTabHandles()
    const {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  return delegate ? delegate->GetWebTabHandles()
                  : std::vector<tabs::TabHandle>();
}

base::CallbackListSubscription
GlicWebDocumentSession::AddPinnedTabsChangedCallback(
    GlicSharingManagerInternal::PinnedTabsChangedCallback callback) {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (!delegate) {
    return {};
  }
  return delegate->GetSharingManagerInternal().AddPinnedTabsChangedCallback(
      std::move(callback));
}

base::CallbackListSubscription
GlicWebDocumentSession::AddPinnedTabDataChangedCallback(
    GlicSharingManagerInternal::PinnedTabDataChangedCallback callback) {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (!delegate) {
    return {};
  }
  return delegate->GetSharingManagerInternal().AddPinnedTabDataChangedCallback(
      std::move(callback));
}

base::CallbackListSubscription
GlicWebDocumentSession::AddPinCandidatesChangedCallback(
    base::RepeatingClosure callback) {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (!delegate) {
    return {};
  }
  return delegate->pin_candidate_provider().AddPinCandidatesChangedCallback(
      std::move(callback));
}

void GlicWebDocumentSession::SubscribeToTabFavicon(
    tabs::TabHandle tab_handle,
    mojo::PendingRemote<mojom::TabFaviconHandler> remote) {
  if (!IsAttached()) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (auto* service = GlicKeyedServiceFactory::GetGlicKeyedService(profile)) {
    service->tab_favicon_observer().SubscribeToTabFavicon(
        tab_handle.raw_value(), std::move(remote));
  }
}

void GlicWebDocumentSession::UnpinAllTabs(GlicUnpinTrigger trigger) {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (delegate) {
    delegate->GetSharingManagerInternal().UnpinAllTabs(trigger);
  }
}

std::vector<raw_ptr<tabs::TabInterface>>
GlicWebDocumentSession::GetPinCandidates(
    const mojom::GetPinCandidatesOptions& options) const {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (!delegate) {
    return {};
  }
  return delegate->pin_candidate_provider().GetPinCandidates(options);
}

void GlicWebDocumentSession::GetContextFromTab(
    tabs::TabHandle tab_handle,
    const mojom::TabContextOptions& options,
    base::OnceCallback<void(GlicGetContextResult)> callback) {
  GlicWebHost::InstanceDelegate* delegate =
      web_host_ ? web_host_->instance_delegate() : nullptr;
  if (!delegate) {
    std::move(callback).Run(base::unexpected(GlicGetContextError{
        GlicGetContextFromTabError::kTabNotFound, "not attached"}));
    return;
  }
  delegate->GetSharingManagerInternal().GetContextFromTab(tab_handle, options,
                                                          std::move(callback));
}

bool GlicWebDocumentSession::PrepareForConversationChange() {
  if (!IsAttached()) {
    return false;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!IsProfileEnabledForWebTabSession(profile)) {
    ClearActiveModal();
    ReleaseCachedBlankInstance();
    web_host_->Detach();
    return false;
  }

  ReleaseCachedBlankInstance();
  return true;
}

bool GlicWebDocumentSession::SwitchConversation(
    std::optional<std::string> conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (!PrepareForConversationChange()) {
    return false;
  }

  std::optional<std::string> normalized_id =
      NormalizeConversationId(conversation_id);
  const bool switched =
      web_host_->instance_delegate()->SwitchWebTabConversation(
          *web_host_, normalized_id, std::move(title), std::move(turn_id));
  if (!switched || !IsAttached()) {
    return false;
  }

  last_conversation_id_ = web_host_->conversation_id();
  return true;
}

bool GlicWebDocumentSession::RegisterConversation(
    std::string conversation_id,
    std::optional<std::string> title,
    std::optional<std::string> turn_id) {
  if (conversation_id.empty() || !PrepareForConversationChange()) {
    return false;
  }

  const bool registered =
      web_host_->instance_delegate()->RegisterWebTabConversation(
          *web_host_, std::move(conversation_id), std::move(title),
          std::move(turn_id));
  if (!registered || !IsAttached()) {
    return false;
  }

  last_conversation_id_ = web_host_->conversation_id();
  return true;
}

void GlicWebDocumentSession::SetActiveModal(std::unique_ptr<GlicModal> modal) {
  if (!IsAttached()) {
    modal.reset();
    return;
  }
  active_modal_ = std::move(modal);
}

void GlicWebDocumentSession::ClearActiveModal() {
  active_modal_.reset();
}

base::CallbackListSubscription
GlicWebDocumentSession::AddInstanceChangedCallback(
    InstanceChangedCallback callback) {
  return instance_changed_callbacks_.Add(std::move(callback));
}

bool GlicWebDocumentSession::Attach(
    tabs::TabInterface* tab,
    const std::optional<std::string>& initial_conversation_id) {
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!IsProfileEnabledForWebTabSession(profile)) {
    return false;
  }

  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile, /*create=*/true);
  if (!service) {
    return false;
  }

  std::optional<std::string> target_conversation_id =
      NormalizeConversationId(initial_conversation_id);
  if (!target_conversation_id.has_value()) {
    target_conversation_id = last_conversation_id_;
  }
  std::optional<InstanceId> preferred_instance_id;
  if (target_conversation_id.has_value()) {
    ReleaseCachedBlankInstance();
  } else {
    preferred_instance_id = std::exchange(bfcache_instance_id_, std::nullopt);
  }

  const bool created_new = !web_host_ || web_host_->tab() != tab;
  if (created_new) {
    web_host_instance_subscription_ = {};
    web_host_bfcache_evicted_subscription_ = {};
    web_host_reactivated_subscription_ = {};
    web_host_ = std::make_unique<GlicWebHost>(tab, render_frame_host());
    web_host_instance_subscription_ = web_host_->AddInstanceChangedCallback(
        base::BindRepeating(&GlicWebDocumentSession::OnWebHostInstanceChanged,
                            base::Unretained(this)));
    web_host_bfcache_evicted_subscription_ =
        web_host_->AddBackForwardCacheEvictedCallback(base::BindRepeating(
            &GlicWebDocumentSession::OnWebHostBackForwardCacheEvicted,
            base::Unretained(this)));
    web_host_reactivated_subscription_ = web_host_->AddReactivatedCallback(
        base::BindRepeating(&GlicWebDocumentSession::OnWebHostReactivated,
                            base::Unretained(this)));
  }

  service->instance_coordinator().RegisterWebHost(
      *web_host_, target_conversation_id, preferred_instance_id);
  if (!web_host_->IsAttached()) {
    if (preferred_instance_id.has_value()) {
      service->instance_coordinator().ReleaseCachedBlankWebInstance(
          *preferred_instance_id);
    }
    if (created_new) {
      web_host_instance_subscription_ = {};
      web_host_bfcache_evicted_subscription_ = {};
      web_host_reactivated_subscription_ = {};
      web_host_.reset();
    }
    return false;
  }

  last_conversation_id_ = web_host_->conversation_id();
  return true;
}

void GlicWebDocumentSession::OnWebHostInstanceChanged(bool is_attached) {
  ClearActiveModal();

  if (is_attached && web_host_ && web_host_->instance_delegate()) {
    GlicWebHost::InstanceDelegate* new_instance =
        web_host_->instance_delegate();
    if (bfcache_instance_id_.has_value() &&
        *bfcache_instance_id_ != new_instance->id()) {
      ReleaseCachedBlankInstance();
    } else {
      bfcache_instance_id_.reset();
    }
    last_conversation_id_ = new_instance->conversation_id();
  } else if (web_host_) {
    if (web_host_->last_detached_conversation_id().has_value()) {
      last_conversation_id_ = web_host_->last_detached_conversation_id();
    }
    if (web_host_->last_detached_bfcache_instance_id().has_value()) {
      bfcache_instance_id_ = web_host_->last_detached_bfcache_instance_id();
    }
  }

  instance_changed_callbacks_.Notify(is_attached);
}

void GlicWebDocumentSession::OnWebHostBackForwardCacheEvicted() {
  ReleaseCachedBlankInstance();
}

void GlicWebDocumentSession::OnWebHostReactivated() {
  if (!IsAttached()) {
    EnsureForCurrentDocument(&render_frame_host(), last_conversation_id_);
  }
}

void GlicWebDocumentSession::ReleaseCachedBlankInstance() {
  std::optional<InstanceId> cached_id =
      std::exchange(bfcache_instance_id_, std::nullopt);
  if (!cached_id.has_value()) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!profile || profile->ShutdownStarted()) {
    return;
  }
  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile, /*create=*/false);
  if (!service) {
    return;
  }
  service->instance_coordinator().ReleaseCachedBlankWebInstance(*cached_id);
}

}  // namespace glic
