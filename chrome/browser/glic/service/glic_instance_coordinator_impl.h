// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_IMPL_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_IMPL_H_

#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/common/glic_tab_observer.h"
#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_tab_restore_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_cui_tracker.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_instance_limit_calculator.h"
#include "chrome/browser/glic/service/glic_invoke_handler.h"
#include "chrome/browser/glic/service/glic_onboarding_tracker.h"
#include "chrome/browser/glic/service/glic_wayfinding_controller.h"
#include "chrome/browser/glic/service/metrics/glic_instance_coordinator_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;

namespace tabs {
class TabInterface;
}

namespace glic {

class GlicActiveInstanceSharingManager;
class ContextualCueingService;
class GlicWebContentsManager;
class GlicWebContentsWarmingPool;
BASE_DECLARE_FEATURE(kGlicHibernateOnMemoryUsage);

class GlicInstanceCoordinatorImpl
    : public GlicInstanceCoordinator,
      public GlicInstanceImpl::InstanceCoordinatorDelegate,
      public base::MemoryConsumer,
      public GlicInstanceCoordinatorMetrics::DataProvider,
      public signin::IdentityManager::Observer {
 public:
  static constexpr std::string_view kMemoryConsumerName =
      "GlicInstanceCoordinatorImpl";

  GlicInstanceCoordinatorImpl(const GlicInstanceCoordinatorImpl&) = delete;
  GlicInstanceCoordinatorImpl& operator=(const GlicInstanceCoordinatorImpl&) =
      delete;

  GlicInstanceCoordinatorImpl(
      Profile* profile,
      signin::IdentityManager* identity_manager,
      GlicKeyedService* service,
      GlicEnabling* enabling,
      ContextualCueingService* contextual_cueing_service);
  ~GlicInstanceCoordinatorImpl() override;

  GlicKeyedService* service() { return service_; }

  // GlicInstanceImpl::InstanceCoordinatorDelegate implementation
  void OnInstanceVisibilityChanged(GlicInstanceImpl* instance,
                                   bool is_showing) override;
  void OnInstanceActivationChanged(GlicInstanceImpl* instance,
                                   bool is_active) override;
  void SwitchConversation(
      GlicInstanceImpl& source_instance,
      const ShowOptions& options,
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback) override;
  // Closes any existing GlicFloatingUi. This enforces at most one floating ui
  // per profile.
  void OnWillCreateFloaty() override;
  void UnbindTabFromAnyInstance(tabs::TabInterface* tab) override;
  void UnbindTabGroupFromAnyInstance(
      tab_groups::TabGroupId group_id,
      GlicInstanceImpl* excluding_instance) override;
  // Sorts conversations by recency and returns the ConversationInfoPtr of each
  // conversation. Used by the web client to get recent conversations.
  std::vector<glic::mojom::ConversationInfoPtr> GetRecentlyActiveConversations(
      size_t limit) override;
  Profile* GetProfile() const override;
  void ContextAccessIndicatorChanged(GlicInstanceImpl& instance,
                                     bool enabled) override;
  bool IsInvoking(const GlicInstanceImpl* instance) const override;
  void CancelInvoke(GlicInstanceImpl* instance, GlicInvokeError error) override;
  void CancelInvokesOnPanelClose(GlicInstanceImpl* instance,
                                 GlicInvokeError error) override;
  // TODO(crbug.com/545714879): Remove OnInvoked, OnUserInputSubmitted, and
  // OnFreOptInShown delegate overrides when GlicOnboardingTracker is refactored
  // to free-standing profile helper functions.
  void OnInvoked(mojom::InvocationSource source,
                 ukm::SourceId source_id) override;
  void OnUserInputSubmitted(ukm::SourceId source_id) override;
  void OnFreOptInShown(ukm::SourceId source_id) override;
  void OnUserLeftPanel(BrowserWindowInterface& window) override;
  std::unique_ptr<GlicWebContentsManager> CreateWebContentsManager() override;
  bool SwitchWebTabConversation(GlicInstanceImpl& source_instance,
                                GlicWebHost& web_host,
                                std::optional<std::string> conversation_id,
                                std::optional<std::string> title,
                                std::optional<std::string> turn_id) override;
  bool RegisterWebTabConversation(GlicInstanceImpl& source_instance,
                                  GlicWebHost& web_host,
                                  std::string conversation_id,
                                  std::optional<std::string> title,
                                  std::optional<std::string> turn_id) override;
  bool IsActiveSidePanelShowingForTab(
      const tabs::TabInterface& tab) const override;

  // signin::IdentityManager::Observer implementation
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // GlicInstanceCoordinatorMetrics::DataProvider implementation
  int GetVisibleInstanceCount() const override;
  std::vector<GlicInstanceImpl*> GetInstances() override;

  bool IsAnyPanelShowing() const override;
  bool IsConversationPresent(const std::string& conversation_id) const override;
  bool HasActiveActuationTab(const std::string& conversation_id) const override;
  bool IsConversationPanelShowingForTab(
      const std::string& conversation_id,
      const tabs::TabInterface* tab) const override;
  GlicInstanceCoordinator::ActivateTabResult ActivateTabWithConversation(
      const std::string& conversation_id) override;
  // GlicInstanceCoordinator implementation
  GlicInstance* GetInstanceForConversationId(
      const std::string& conversation_id) const override;
  GlicInstance* GetInstanceForTaskId(int task_id) const override;
  GlicInstance* GetInstanceForTab(const tabs::TabInterface* tab) const override;
  GlicInstance* ShowInstanceForTabGroup(
      tab_groups::TabGroupId group_id) override;
  GlicInstance* GetInstanceWithGlicWebContents(
      content::WebContents* glic_web_contents) const override;
  // Sorts instances by recency and returns the instance id and
  // conversation title of each conversation.
  std::vector<ConversationInfo> GetRecentlyActiveInstances(
      size_t limit,
      base::TimeDelta max_time_since_active) override;

  bool IsTabPinnedToAnyInstance(
      const tabs::TabHandle& tab_handle) const override;

  void UnpinTabsFromAllInstances(base::span<const tabs::TabHandle> tab_handles,
                                 GlicUnpinTrigger trigger) override;

  // Shows the side panel for the active tab if `browser` is provided,
  // otherwise shows the floating window for the instance. Focus is given
  // to the panel when opening since it is assumed all show sources are user
  // initiated.
  void Show(BrowserWindowInterface* browser,
            mojom::InvocationSource source) override;
  // Toggles the side panel for the active tab if `browser` is provided,
  // otherwise toggles the floating window for the instance. Focus is given
  // to the new panel when opening through toggle since it is assumed all toggle
  // sources are user initiated.
  void Toggle(BrowserWindowInterface* browser,
              bool prevent_close,
              mojom::InvocationSource source) override;
  bool MaybeStartWarming(GlicWarmingTrigger trigger) override;
  // Shuts down all hosts. Only call it before destruction of the instance
  // coordinator.
  void Shutdown() override;
  void CloseFloatingPanel() override;
  // Cancels in-flight invocations and active actor tasks, closes all Glic UI
  // embedders (side panels across all windows/tabs and floating panels), and
  // hibernates all instances when entering locked fullscreen mode.
  void CloseAllForLockedFullscreen();
  GlicInvocationHandle Invoke(GlicInvokeOptions options) override;
  GlicInvocationHandle InvokeWithAutoSubmit(
      InvokeWithAutoSubmitPasskey auto_submit_passkey,
      GlicInvokeOptions options);
  GlicInvocationHandle InvokeWithAutoSubmit(
      InvokeWithAutoSubmitPasskey auto_submit_passkey,
      GlicInvokeOptions options,
      GlicInvokeWithAutoSubmitOptions auto_submit_options);

  void CloseAndShutdownInstanceWithFrame(
      content::RenderFrameHost* render_frame_host) override;
  void ArchiveInstanceWithFrame(
      content::RenderFrameHost* render_frame_host) override;

  bool IsPanelShowingForBrowser(
      const BrowserWindowInterface& bwi) const override;
  bool WouldToggleClose(BrowserWindowInterface* browser) const override;

  base::CallbackListSubscription AddGlobalShowHideCallback(
      base::RepeatingClosure callback) override;
  base::CallbackListSubscription AddInvokeFinishedCallback(
      base::RepeatingClosure callback) override;
  using InstanceCreatedCallback =
      base::RepeatingCallback<void(GlicInstanceImpl*)>;
  base::CallbackListSubscription AddInstanceCreatedCallback(
      InstanceCreatedCallback callback);
  void Reload(content::RenderFrameHost* render_frame_host) override;
  base::WeakPtr<GlicInstanceCoordinatorImpl> GetWeakPtr();

  base::CallbackListSubscription
  AddActiveInstanceChangedCallbackAndNotifyImmediately(
      ActiveInstanceChangedCallback callback) override;
  GlicInstance* GetActiveInstance() override;
  GlicSharingManagerInternal& active_instance_sharing_manager() override;

  // Returns a pointer to an instance with a Floaty embedder or nullptr.
  GlicInstanceImpl* GetInstanceWithFloaty() const;

  // Testing support.
  void SetWarmingEnabledForTesting(bool warming_enabled);
  GlicWebContentsWarmingPool& GetWebContentsWarmingPoolForTesting();
  InstanceIndependentHotkeyManager* GetHotkeyManagerForTesting() {
    return hotkey_manager_.get();
  }

  // Testing support. These methods should not be added to the public interface.
  GlicInstanceImpl* GetInstanceImplFor(const InstanceId& id) const;
  GlicInstanceImpl* GetInstanceImplForTab(const tabs::TabInterface* tab) const;
  GlicInstanceImpl* GetInstanceImplForTabGroup(
      tab_groups::TabGroupId group_id) const;

  void RegisterWebHost(
      GlicWebHost& web_host,
      const std::optional<std::string>& conversation_id,
      const std::optional<InstanceId>& preferred_instance_id) override;
  void ReleaseCachedBlankWebInstance(const InstanceId& instance_id) override;

  void RemoveInstance(InstanceId id, InstanceRemovalReason reason) override;

 private:
  // Tells the Wayfinding controller the user left Glic, unless Glic is showing
  // on `window`'s active tab or the window has closed.
  void MaybeReportUserLeftPanel(base::WeakPtr<BrowserWindowInterface> window);
  void OnProfileReadyStateChanged();
  void RemoveAllInstances(InstanceRemovalReason reason);
  void TransferTabGroupBinding(GlicInstanceImpl& source_instance,
                               GlicInstanceImpl& target_instance);
  // `entry_path` says which public entry point this came from. It is
  // recorded on the invocation's structured metrics, and the toggle path
  // skips the check for a conflicting in-progress client invoke.
  // `cui_tracker`, if any, is resolved with the invocation's outcome.
  GlicInvocationHandle InvokeInternal(
      std::optional<InvokeWithAutoSubmitPasskey> auto_submit_passkey,
      GlicInvokeOptions options,
      GlicInvokeWithAutoSubmitOptions auto_submit_options,
      GlicInvokeEntryPath entry_path,
      std::unique_ptr<GlicCuiTracker> cui_tracker = nullptr);

  void OnTabEvent(const GlicTabEvent& event);
  // Returns a pointer to an instance with the given conversation id or nullptr
  // if no such instance exists.
  GlicInstanceImpl* GetInstanceImplForConversationId(
      const std::string& conversation_id) const;
  GlicInstanceImpl* GetOrCreateInstanceImplForConversationId(
      const std::string& conversation_id,
      const std::optional<std::string>& turn_id);
  GlicInstanceImpl* GetOrCreateGlicInstanceImplForTab(tabs::TabInterface* tab);
  GlicInstanceImpl* GetOrCreateInstanceImplForFloaty();
  GlicInstanceImpl* CreateGlicInstance(
      std::optional<InstanceId> instance_id = std::nullopt);
  std::unique_ptr<GlicInstanceImpl> CreateInstanceImpl(
      std::optional<InstanceId> instance_id = std::nullopt);
  void CreateWarmedInstance();

  // Helper method to get a list of recently active instances sorted by time.
  std::vector<GlicInstanceImpl*> GetSortedRecentInstances(
      size_t limit,
      base::TimeDelta max_time_since_active) const;

  std::vector<GlicInstanceCoordinatorMetrics::DataProvider::InstanceWebContents>
  GetAllUnhibernatedWebContents() override;

  void OnInstanceActuatingChanged(bool actuating);

  // Helper method for toggling the UI open. This should ONLY be used by the
  // toggle flow (ToggleSidePanel, ToggleFloaty) as it bypasses the in-progress
  // invocation check and sets fre_completion_wait_mode to kNever.
  void InvokeAndLogToggle(
      glic::mojom::InvocationSource source,
      Target::Surface surface,
      const EmbedderKey& key,
      std::unique_ptr<GlicWindowInvocationTracker> invocation_tracker);

  // base::MemoryConsumer:
  void OnUpdateMemoryLimit() override;
  void OnReleaseMemory() override;

  // Enforces the maximum awake instances limit (`kGlicMaxAwakeInstances`).
  // If the current count of awake (non-hibernated) instances is at or above the
  // limit, hibernates the oldest eligible candidate(s) to make room before an
  // instance awakens. Note: If all awake instances are currently showing
  // or actuating, they are ineligible for hibernation and the limit may be
  // temporarily exceeded.
  void ApplyMaxAwakeInstancesLimit();

  // Hibernates the oldest idle background instances until the total number of
  // awake (non-hibernated) instances is less than or equal to
  // `target_total_awake_count`. Instances that are currently showing or
  // actuating are not eligible for hibernation, so if they exceed the target,
  // the limit may be temporarily exceeded.
  void TrimAwakeInstancesTo(size_t target_total_awake_count);

  // Returns the current count of unhibernated (awake) Glic instances.
  size_t GetAwakeInstancesCount() const;

  // Computes the target maximum number of awake instances based on current
  // memory pressure (`ScaleAwakeInstancesLimit`).
  size_t ComputeTargetMaxAwakeInstancesLimit() const;

  // Returns the currently enforced maximum number of awake instances allowed.
  // When stateful memory pressure is used (see
  // `base::ShouldUseStatefulMemoryPressure()`), this limit is dynamically
  // scaled down based on the current system memory pressure level.
  size_t GetCurrentMaxAwakeInstancesLimit() const;

  void NotifyActiveInstanceChanged();
  void ComputeContentAccessIndicator();

  // If a side panel instance becomes active, any separate floaty that is
  // currently listening should stop.
  void MaybeStopListeningFloaty(GlicInstanceImpl* active_instance);

  void OnTabsInserted(const TabStripModelChange::Insert* insert);
  void MaybeDaisyChainNewTab(const TabCreationEvent& event);
  void MaybeDaisyChainFromLinkClick(const TabCreationEvent& event);
  void MaybeDaisyChainFromBookmark(const TabCreationEvent& event);

  void OnInvokeHandlerComplete(GlicInstance* instance,
                               GlicInvokeHandler* handler);

  // Returns the in-progress invocation for `instance` that requires a client
  // invoke, or nullptr if there is none. At most one such invocation can be in
  // progress for a given instance.
  GlicInvokeHandler* FindClientInvokeHandler(GlicInstance* instance) const;

  // Removes `handler` from `invoke_handlers_` and returns ownership of it, or
  // nullptr if it isn't tracked.
  std::unique_ptr<GlicInvokeHandler> RemoveInvokeHandler(
      GlicInstance* instance,
      GlicInvokeHandler* handler);

  // Removes all of `instance`'s handlers from `invoke_handlers_` and returns
  // ownership of them. Cancelling a handler re-enters
  // OnInvokeHandlerComplete(), so take them before cancelling.
  std::vector<std::unique_ptr<GlicInvokeHandler>> TakeInvokeHandlers(
      GlicInstance* instance);

  GlicInstanceImpl* GetOrRestoreInstanceImpl(
      const GlicRestoredState::InstanceInfo& instance_info);
  void RestoreTab(content::WebContents* web_contents,
                  const GlicRestoredState& state);

  bool MaybeInvoke(BrowserWindowInterface* bwi, mojom::InvocationSource source);

  // The panel that a toggle would close, along with the embedder to close it
  // through.
  struct ToggleCloseTarget {
    raw_ptr<GlicInstanceImpl> instance;
    EmbedderKey key;
  };

  // Returns the target that a toggle would close now, or nullopt if a toggle
  // would open a panel instead.
  std::optional<ToggleCloseTarget> FindCloseTargetForToggle(
      BrowserWindowInterface* bwi) const;

  bool MaybeCloseForToggle(BrowserWindowInterface* bwi,
                           mojom::InvocationSource source);

  // A unique ID for this coordinator, used to generate unique instance IDs.
  const uint64_t coordinator_uid_;

  const raw_ptr<Profile> profile_;
  raw_ptr<GlicKeyedService> service_;
  raw_ptr<ContextualCueingService> contextual_cueing_service_;

  uint32_t next_instance_index_ = 0;
  std::map<InstanceId, std::unique_ptr<GlicInstanceImpl>> instances_;
  base::flat_map<InstanceId, base::CallbackListSubscription>
      actuating_changed_subscriptions_;

  // In-progress invocations, keyed by the instance they target. An instance
  // may have several simultaneous invocations, but at most one of them
  // requires a client invoke (see
  // `GlicInvokeHandler::RequiresClientInvoke()`).
  std::multimap<GlicInstance*, std::unique_ptr<GlicInvokeHandler>>
      invoke_handlers_;

  raw_ptr<GlicInstanceImpl> active_instance_ = nullptr;
  raw_ptr<GlicInstanceImpl> last_active_instance_ = nullptr;
  // Most recently active instance that had a Floaty (detached) embedder, used
  // for Floaty recency reuse in `GetOrCreateInstanceImplForFloaty()`.
  raw_ptr<GlicInstanceImpl> last_active_floaty_instance_ = nullptr;
  base::RepeatingCallbackList<void(GlicInstance*)>
      active_instance_changed_callback_list_;
  base::RepeatingClosureList global_show_hide_callback_list_;
  base::RepeatingClosureList invoke_finished_callback_list_;
  base::RepeatingCallbackList<void(GlicInstanceImpl*)>
      instance_created_callback_list_;

  std::optional<base::MemoryConsumerRegistration> memory_consumer_registration_;

  // The effective awake limit applied during OnUpdateMemoryLimit() and
  // OnReleaseMemory().
  size_t current_max_awake_limit_ = 0;

  bool warming_enabled_ = true;

  std::unique_ptr<GlicOnboardingTracker> onboarding_tracker_;
  std::unique_ptr<GlicWayfindingController> wayfinding_controller_;

  GlicInstanceCoordinatorMetrics metrics_;

  std::unique_ptr<GlicTabObserver> tab_observer_;
  std::unique_ptr<GlicWebContentsWarmingPool> web_contents_warming_pool_;

  // Tracks whether the profile had a signed-in primary account so
  // `OnProfileReadyStateChanged()` only removes instances on a signed-in ->
  // signed-out transition (preserving sign-in panels for profiles that start
  // signed out, e.g. under `kGlicShowForSignedOut`).
  bool had_primary_account_ = false;
  base::CallbackListSubscription profile_ready_state_subscription_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  std::unique_ptr<InstanceIndependentHotkeyManager> hotkey_manager_;
  std::unique_ptr<GlicActiveInstanceSharingManager>
      active_instance_sharing_manager_;
  base::WeakPtrFactory<GlicInstanceCoordinatorImpl> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_COORDINATOR_IMPL_H_
