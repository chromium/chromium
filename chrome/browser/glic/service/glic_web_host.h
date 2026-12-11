// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_WEB_HOST_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_WEB_HOST_H_

#include <memory>
#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/id_type.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/context/glic_web_tab_delegate.h"
#include "chrome/browser/glic/public/glic_instance_id.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"

class BrowserWindowInterface;

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace glic {

class GlicPinCandidateProvider;
class GlicSharingManagerInternal;

using WebHostId = base::IdTypeU64<class WebHostTag>;

// Lightweight attachment binding a regular Gemini Web browser tab (or primary
// main-frame document) to a `GlicInstance` without creating a Glic `Host` or
// awakening `GlicInstanceImpl::host_`.
class GlicWebHost {
 public:
  enum class DetachReason {
    kPermanent,
    kBackForwardCache,
  };

  // Interface for methods that `GlicWebHost` and `GlicWebDocumentSession` call
  // on their bound instance, mirroring `Host::InstanceDelegate`.
  class InstanceDelegate : public GlicWebTabDelegate {
   public:
    ~InstanceDelegate() override = default;

    virtual const InstanceId& id() const = 0;
    virtual std::optional<std::string> conversation_id() const = 0;
    virtual base::CallbackListSubscription RegisterInstanceWillBeDestroyed(
        base::OnceClosure callback) = 0;
    virtual GlicSharingManagerInternal& GetSharingManagerInternal() = 0;
    virtual GlicPinCandidateProvider& pin_candidate_provider() = 0;

    // Attaches, detaches, and updates foreground activation state for a Gemini
    // Web tab bound to this instance without awakening `Host`.
    virtual void AttachWebTab(WebHostId web_host_id,
                              tabs::TabInterface* tab,
                              bool is_active) = 0;
    virtual void DetachWebTab(WebHostId web_host_id, DetachReason reason) = 0;
    virtual void SetWebTabActive(WebHostId web_host_id, bool is_active) = 0;

    // Returns whether this instance has any currently active/foreground Gemini
    // Web tab.
    virtual bool HasActiveWebTab() const = 0;

    // Switches `web_host` to `conversation_id` (or rotates to a new blank
    // zero-state instance if nullopt/empty), calling `web_host.SetInstance()`
    // before any detached blank source cleanup. Returns true on success.
    virtual bool SwitchWebTabConversation(
        GlicWebHost& web_host,
        std::optional<std::string> conversation_id,
        std::optional<std::string> title,
        std::optional<std::string> turn_id) = 0;

    // Registers `conversation_id` on this blank instance, or rebinds `web_host`
    // onto an existing owner of `conversation_id`. Returns true on success.
    virtual bool RegisterWebTabConversation(
        GlicWebHost& web_host,
        std::string conversation_id,
        std::optional<std::string> title,
        std::optional<std::string> turn_id) = 0;

    // Returns true if `tab`'s side panel is currently the active embedder of
    // whichever `GlicInstanceImpl` is bound to `tab`.
    virtual bool IsActiveSidePanelShowingForTab(
        const tabs::TabInterface& tab) const = 0;
  };

  using InstanceChangedCallback =
      base::RepeatingCallback<void(bool is_attached)>;

  GlicWebHost(tabs::TabInterface* tab,
              content::RenderFrameHost& render_frame_host);
  GlicWebHost(const GlicWebHost&) = delete;
  GlicWebHost& operator=(const GlicWebHost&) = delete;
  ~GlicWebHost();

  WebHostId id() const { return web_host_id_; }
  tabs::TabInterface* tab() const { return tab_; }
  InstanceDelegate* instance_delegate() const { return instance_delegate_; }
  std::optional<InstanceId> instance_id() const {
    return instance_delegate_
               ? std::optional<InstanceId>(instance_delegate_->id())
               : std::nullopt;
  }
  std::optional<std::string> conversation_id() const {
    return instance_delegate_ ? instance_delegate_->conversation_id()
                              : std::nullopt;
  }

  bool IsAttached() const {
    return tab_ != nullptr && instance_delegate_ != nullptr;
  }
  bool CanAttach() const;
  bool IsActive() const { return is_active_; }
  const std::optional<std::string>& last_detached_conversation_id() const {
    return last_detached_conversation_id_;
  }
  const std::optional<InstanceId>& last_detached_bfcache_instance_id() const {
    return last_detached_bfcache_instance_id_;
  }

  // Repoints this attachment to `new_instance` (or detaches if null).
  void SetInstance(InstanceDelegate* new_instance);

  // Detaches from the current `GlicInstance`. Safe to call multiple times.
  void Detach(DetachReason reason = DetachReason::kPermanent);

  // Notified synchronously whenever the bound `GlicInstance` changes or becomes
  // detached (`is_attached == false`, including inside
  // `GlicInstance::RegisterWillBeDestroyed` prior to `GlicSharingManager`
  // destruction).
  base::CallbackListSubscription AddInstanceChangedCallback(
      InstanceChangedCallback callback);

  // Notified when a previously BFCached primary main-frame `RenderFrameHost` is
  // evicted or destroyed without reactivating.
  base::CallbackListSubscription AddBackForwardCacheEvictedCallback(
      base::RepeatingClosure callback);

  // Notified when the bound primary main-frame `RenderFrameHost` transitions
  // back to `LifecycleState::kActive` (e.g. BackForwardCache restore).
  base::CallbackListSubscription AddReactivatedCallback(
      base::RepeatingClosure callback);

 private:
  class WebContentsStateObserver;
#if BUILDFLAG(IS_ANDROID)
  class AndroidBrowserActivationObserver;
#endif

  void BindBrowserWindowSubscriptions();
  void ClearBrowserWindowSubscriptions();
  void BindSidePanelSubscription();
  void ClearSidePanelSubscription();
  void StartWebContentsObservation(content::WebContents* contents);
  void ClearWebContentsObservation();
  bool ComputeIsActive() const;
  void UpdateActiveState();

  void OnTabDidActivate(tabs::TabInterface* tab);
  void OnTabWillDeactivate(tabs::TabInterface* tab);
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  void OnTabDidInsert(tabs::TabInterface* tab);
  void OnWillDiscardContents(tabs::TabInterface* tab,
                             content::WebContents* old_contents,
                             content::WebContents* new_contents);
  void OnWebContentsDiscarded();
  void OnSidePanelStateChanged(GlicSidePanelCoordinator::State state);
#if !BUILDFLAG(IS_ANDROID)
  void OnBrowserWindowBecameActive(BrowserWindowInterface* browser_window);
  void OnBrowserWindowBecameInactive(BrowserWindowInterface* browser_window);
#else
  void OnAndroidBrowserActivationChanged(BrowserWindowInterface* browser_window,
                                         bool is_active);
  void RefreshBrowserWindowAfterInsert();
#endif
  void OnWebContentsVisibilityChanged(bool is_visible);
  void OnBoundRenderFrameHostDeactivated(bool entered_bfcache);
  void OnBoundRenderFrameHostReactivated();
  void OnBoundRenderFrameHostDeleted();
  void OnInstanceWillBeDestroyed();

  const WebHostId web_host_id_;
  raw_ptr<tabs::TabInterface> tab_ = nullptr;
  raw_ptr<InstanceDelegate> instance_delegate_ = nullptr;
  const content::GlobalRenderFrameHostId bound_rfh_id_;
  std::optional<std::string> last_detached_conversation_id_;
  std::optional<InstanceId> last_detached_bfcache_instance_id_;

  bool is_tab_activated_ = false;
  bool has_browser_window_ = false;
  bool is_browser_active_ = false;
  bool is_contents_visible_ = false;
  bool is_active_ = false;

  std::unique_ptr<WebContentsStateObserver> web_contents_observer_;

  base::CallbackListSubscription did_activate_subscription_;
  base::CallbackListSubscription will_deactivate_subscription_;
  base::CallbackListSubscription will_detach_subscription_;
  base::CallbackListSubscription did_insert_subscription_;
  base::CallbackListSubscription will_discard_contents_subscription_;
  base::CallbackListSubscription side_panel_state_subscription_;
  base::CallbackListSubscription global_show_hide_subscription_;
#if !BUILDFLAG(IS_ANDROID)
  base::CallbackListSubscription browser_became_active_subscription_;
  base::CallbackListSubscription browser_became_inactive_subscription_;
#else
  std::unique_ptr<AndroidBrowserActivationObserver>
      android_browser_activation_observer_;
#endif
  base::CallbackListSubscription will_be_destroyed_subscription_;

  base::RepeatingCallbackList<void(bool is_attached)>
      instance_changed_callbacks_;
  base::RepeatingClosureList bfcache_evicted_callbacks_;
  base::RepeatingClosureList reactivated_callbacks_;
#if BUILDFLAG(IS_ANDROID)
  base::WeakPtrFactory<GlicWebHost> weak_ptr_factory_{this};
#endif
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_WEB_HOST_H_
