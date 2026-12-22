// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_IMPL_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/client_load_error.h"
#include "chrome/browser/glic/host/context/glic_delegating_sharing_manager.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_coordinator.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_provider.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_window_invocation_tracker.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_native_fre_controller.h"
#include "chrome/browser/glic/service/glic_offscreen_rendering_controller.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/glic_web_host.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"
#endif

class BrowserWindowInterface;
class GlobalBrowserCollection;
class Profile;

namespace base {
class ScopedClosureRunner;
}  // namespace base

namespace tabs {
class TabInterface;
}

namespace glic {
class ContextualCueingService;
class EmptyEmbedderDelegate;
class GlicActuationLocalityTracker;
class GlicExperimentalTriggeringManager;
class GlicGeminiEnterpriseManager;
class GlicInstanceObserver;
class GlicProviderSpec;
class GlicSkillsManagerImpl;
class GlicUiEmbedder;
class GlicWebContentsManager;
class GlicZeroStateSuggestionsManager;

BASE_DECLARE_FEATURE(kGlicRemoveDaisyChainingWhenFreShowing);
BASE_DECLARE_FEATURE(kGlicRemoveBlankInstancesOnClose);
BASE_DECLARE_FEATURE(kGlicPreventHibernationBeforeConversationId);
BASE_DECLARE_FEATURE(kGlicHibernateEmbedderlessInstances);
extern const base::FeatureParam<base::TimeDelta>
    kGlicHibernateEmbedderlessGracePeriod;

struct TabGroupBinding {
  tab_groups::TabGroupId id;
};

// A GlicInstance owns a single host keeping any state that must exist for the
// lifetime of the host. When a host is showing, the GlicInstance creates a
// GlicUiEmbedder to display the webcontents in. An instance (and host) exist
// even if it has no GlicUiEmbedder showing the UI. A host could have many
// different GlicUiEmbedders during its lifetime.
class GlicInstanceImpl : public GlicInstance,
                         public GlicInstanceHelper::Instance,
                         public GlicWebHost::InstanceDelegate,
                         public BrowserCollectionObserver,
                         public Host::InstanceDelegate,
                         public Host::Observer,
                         public GlicSharingManagerProvider,
                         public GlicUiEmbedder::Delegate,
                         public GlicActorTaskManager::Delegate,
                         public GlicNativeFreController::Delegate,
                         public GlicOffscreenRenderingController::Delegate {
 public:
  class InstanceCoordinatorDelegate {
   public:
    virtual ~InstanceCoordinatorDelegate() = default;
    virtual void RemoveInstance(InstanceId id,
                                InstanceRemovalReason reason) = 0;
    // Called by an instance when its visibility state changes.
    virtual void OnInstanceVisibilityChanged(GlicInstanceImpl* instance,
                                             bool is_showing) = 0;
    // Called when an instance's active embedder changes to a new one because
    // its panel was shown, e.g. opened, re-shown on tab activation, moved to
    // another tab or window, or detached. Not called when visibility is
    // re-reported without such a change (e.g. a background tab closes), or when
    // an embedder that was still visible is reactivated automatically after
    // another one closes, or when focusing a window reshows a panel. Such an
    // embedder is reported once a later show of it, such as the reshow for a
    // switch to its tab, isn't one of these.
    virtual void OnPanelNewlyShown() = 0;
    virtual void OnInstanceActivationChanged(GlicInstanceImpl* instance,
                                             bool is_active) = 0;
    virtual void SwitchConversation(
        GlicInstanceImpl& source_instance,
        const ShowOptions& options,
        glic::mojom::ConversationInfoPtr info,
        mojom::WebClientHandler::SwitchConversationCallback callback) = 0;

    virtual void UnbindTabFromAnyInstance(tabs::TabInterface* tab) = 0;
    virtual void UnbindTabGroupFromAnyInstance(
        tab_groups::TabGroupId group_id,
        GlicInstanceImpl* excluding_instance) = 0;

    // Called by an instance when user requests to undock to Floaty.
    virtual void OnWillCreateFloaty() = 0;

    virtual std::vector<glic::mojom::ConversationInfoPtr>
    GetRecentlyActiveConversations(size_t limit) = 0;

    // Called when the context access indicator changes on the instance.
    virtual void ContextAccessIndicatorChanged(
        GlicInstanceImpl& source_instance,
        bool enabled) = 0;

    virtual bool IsInvoking(const GlicInstanceImpl* instance) const = 0;
    virtual void CancelInvoke(GlicInstanceImpl* instance,
                              GlicInvokeError error) = 0;
    // Ends the in-flight invocations on `instance` that cannot proceed once
    // the panel is closed (show-only invocations while the client is still
    // loading, or any invocation still waiting on FRE completion in the panel)
    // with `error`. Invocations that will send something to a consented web
    // client are left running, as the client may still act on them.
    virtual void CancelInvokesOnPanelClose(GlicInstanceImpl* instance,
                                           GlicInvokeError error) = 0;

    virtual void OnInvoked(mojom::InvocationSource source) = 0;
    // Called when the user left one of this instance's panels. See
    // `GlicUiEmbedder::Delegate::OnUserLeftPanel()`.
    virtual void OnUserLeftPanel(BrowserWindowInterface& window,
                                 bool closed_by_user) = 0;

    // Called to create a new web contents for the glic instance.
    virtual std::unique_ptr<GlicWebContentsManager>
    CreateWebContentsManager() = 0;

    // Switches `web_host` to `conversation_id` (or rotates to a new blank
    // zero-state instance if nullopt/empty), calling `web_host.SetInstance()`
    // before any detached blank source cleanup. Returns true on success.
    virtual bool SwitchWebTabConversation(
        GlicInstanceImpl& source_instance,
        GlicWebHost& web_host,
        std::optional<std::string> conversation_id,
        std::optional<std::string> title,
        std::optional<std::string> turn_id) = 0;

    // Registers `conversation_id` on `source_instance` (if blank), or rebinds
    // `web_host` onto an existing owner of `conversation_id`. Returns true on
    // success.
    virtual bool RegisterWebTabConversation(
        GlicInstanceImpl& source_instance,
        GlicWebHost& web_host,
        std::string conversation_id,
        std::optional<std::string> title,
        std::optional<std::string> turn_id) = 0;

    // Returns true if `tab`'s side panel is currently the active embedder of
    // whichever `GlicInstanceImpl` is bound to `tab`.
    virtual bool IsActiveSidePanelShowingForTab(
        const tabs::TabInterface& tab) const = 0;
  };

  GlicInstanceImpl(
      Profile* profile,
      InstanceId instance_id,
      base::WeakPtr<InstanceCoordinatorDelegate> coordinator_delegate,
      ContextualCueingService* contextual_cueing_service);
  ~GlicInstanceImpl() override;

  GlicInstanceImpl(const GlicInstanceImpl&) = delete;
  GlicInstanceImpl& operator=(const GlicInstanceImpl&) = delete;

  void AddObserver(GlicInstanceObserver* observer);
  void RemoveObserver(GlicInstanceObserver* observer);

  Profile* profile() { return profile_; }
  GlicKeyedService* service() { return service_; }

  // Returns whether host's webcontents are focused.
  bool HasFocus();
  GlicUiEmbedder* GetActiveEmbedder();

  // GlicSharingManagerProvider implementation.
  GlicSharingManagerInternal& GetSharingManagerInternal() override;
  GlicPinCandidateProvider& pin_candidate_provider() override;

  void NotifyInstanceActivationChanged(bool is_active);
  base::Time GetLastActivationTimestamp() const override;
  base::TimeDelta GetTimeSinceLastActive() const override;
  base::TimeDelta GetTimeSinceLastPromptSubmission() const override;
  bool IsEligibleForHibernation() const;
  void Hibernate(GlicHibernationReason reason);
  // Outcome returned by `ShowWithResult()`.
  struct ShowResult {
    // True when a non-empty `ShowOptions::turn_id` was included in a
    // `PanelWillOpen` notification (or coalesced into a pending unsent one)
    // during this show.
    bool turn_id_delivered = false;
  };

  void Shutdown();
  void CloseInstanceAndShutdown();
  void UnbindTabGroup();
  std::optional<tab_groups::TabGroupId> GetTabGroup() const;
  void BindTabGroup(tab_groups::TabGroupId group_id);
  ShowResult ShowForTabGroup(tab_groups::TabGroupId group_id,
                             std::optional<ShowOptions> options);
  void OnTabGroupingChanged(tabs::TabInterface* tab, bool is_added);
  void BindTabWithoutShowing(tabs::TabInterface* tab,
                             GlicPinTrigger pin_trigger,
                             bool pin_on_bind);
  void SuppressShowOnNextTabAddedToTask(bool suppress);
  // Initializes the instance for a hidden client and sends `PanelWillOpen`
  // (waking the host if hibernated). Returns whether a non-empty `turn_id` was
  // included in `PanelWillOpen`.
  bool MaybeInitializeHiddenClient(mojom::InvocationSource invocation_source,
                                   mojom::FreOverride fre_override,
                                   std::optional<std::string> turn_id);

  // GlicInstance implementation.
  bool IsShowing() const override;
  gfx::Size GetPanelSize() override;
  Target GetInvokeTarget(Target::Surface fallback_surface) override;
  bool IsActive() override;
  bool IsHibernated() const override;

  bool HasActiveEmbedder() const override;
  bool IsShowingInSidePanel(const tabs::TabInterface& tab) const;
  bool IsDetached();
  bool IsActuating() const override;
  bool HasLiveSurface() const override;
  bool HasActiveExperimentalTriggeringSession() const override;
  bool IsInvoking() const override;
  bool IsLiveMode() const override;

  glic::mojom::ConversationInfoPtr GetConversationInfo() const;

  // These methods should only be called by the GlicInstanceCoordinator.
  // This method will either show an embedder or create an inactive embedder and
  // bind a tab to conversation.
  void Show(ShowOptions options) override;
  ShowResult ShowWithResult(ShowOptions options);

  // Called when a new tab is created from a source tab that is bound to this
  // instance. This attempts to daisy chain the new tab to the same instance.
  void MaybeDaisyChainToTab(tabs::TabInterface* source_tab,
                            tabs::TabInterface* target_tab,
                            DaisyChainSource source);

  // Updates daisy-chaining suppression state for `invocation_source` when
  // showing or explicitly re-invoking this instance.
  void UpdateDaisyChainingSuppressionState(
      mojom::InvocationSource invocation_source);

  // Returns true if this instance was opened by a daisy-chaining-suppressed
  // invocation source and should suppress daisy chaining until the user
  // interacts with the panel, submits a prompt, or explicitly invokes Glic.
  bool ShouldSuppressDaisyChaining() const;

  // Closes the embedder identified by `key`.
  // NOTE: This method may result in the deletion of `this`.
  void Close(EmbedderKey key, const CloseOptions& options = {});

  bool IsActiveEmbedder(EmbedderKey key) const;

  // If this leaves nothing keeping `this` alive, `this` is removed for
  // `removal_reason`.
  // NOTE: This method may result in the deletion of `this`.
  void UnbindEmbedder(
      EmbedderKey key,
      InstanceRemovalReason removal_reason = InstanceRemovalReason::kUnbound);
  void UnbindTab(tabs::TabInterface* tab);
  GlicUiEmbedder* GetEmbedderForTab(tabs::TabInterface* tab);
  bool ContextAccessIndicatorEnabled();
  void CloseAllEmbedders(const CloseOptions& options);
  Host& host() override;

  size_t web_tabs_count() const { return web_tabs_.size(); }
  bool HasEmbedders() const { return !embedders_.empty(); }
  bool IsBlankAndUncommitted() const;
  void CleanupDetachedBlankWebInstance();
  std::vector<raw_ptr<tabs::TabInterface>> GetEmbedderBoundTabs() const;

  // GlicWebHost::InstanceDelegate:
  base::CallbackListSubscription RegisterInstanceWillBeDestroyed(
      base::OnceClosure callback) override;
  void AttachWebTab(WebHostId web_host_id,
                    tabs::TabInterface* tab,
                    bool is_active) override;
  void DetachWebTab(WebHostId web_host_id,
                    GlicWebHost::DetachReason reason) override;
  void SetWebTabActive(WebHostId web_host_id, bool is_active) override;
  bool HasAttachedWebTabs() const override;
  bool HasActiveWebTab() const override;
  std::vector<tabs::TabHandle> GetWebTabHandles() const override;
  bool SwitchWebTabConversation(GlicWebHost& web_host,
                                std::optional<std::string> conversation_id,
                                std::optional<std::string> title,
                                std::optional<std::string> turn_id) override;
  bool RegisterWebTabConversation(GlicWebHost& web_host,
                                  std::string conversation_id,
                                  std::optional<std::string> title,
                                  std::optional<std::string> turn_id) override;
  bool IsActiveSidePanelShowingForTab(
      const tabs::TabInterface& tab) const override;

  // GlicInstance:
  void SendAdditionalContext(mojom::AdditionalContextPtr context) override;
  void NotifyDataTransferActionsBlocked(
      mojom::DataTransferActionsBlockedNoticePtr notice) override;
  void FocusIfActive() override;
  void NotifyActorTaskListRowClicked(int32_t task_id) override;
  const InstanceId& id() const override;
  void SetIdForRestoration(InstanceId id);
  std::optional<std::string> conversation_id() const override;
  std::string conversation_title() const override;
  std::optional<int> task_id() const override;
  std::optional<mojom::InvocationSource> GetInitialInvocationSource()
      const override;
  std::vector<raw_ptr<tabs::TabInterface>> GetBoundTabs() const;

  // If the key corresponds to a tab-associated embedder (such as a side panel),
  // returns the corresponding TabInterface pointer. Otherwise (e.g., a floating
  // UI), returns nullptr.
  tabs::TabInterface* GetTabFromEmbedderKey(const EmbedderKey& key) const;

  std::optional<Target::Surface> GetLastActiveSurface() const;
  // Suppresses automatic embedder activation (`OnBrowserActivated`,
  // `OnBoundTabActivated`, and inactive side-panel state notifications) while
  // the returned runner is alive. Safe if this instance is destroyed before the
  // runner.
  [[nodiscard]] base::ScopedClosureRunner SuppressAutomaticActivation();
  base::CallbackListSubscription AddConversationInfoChangedCallback(
      base::RepeatingCallback<void(const mojom::ConversationInfo&)> callback);
  void CancelTask() override;
  void CancelInvoke() override;
  GlicActorTaskManager* GetActorTaskManager() override;
  GlicExperimentalTriggeringManager* GetExperimentalTriggeringManager()
      override;
  GlicSharingManager* GetSharingManager() override;
  void UpdateSkillPreviews(
      std::optional<tabs::TabInterface*> updated_tab) override;

  // Marks whether a hidden invoke is actively warming up / initializing the
  // client. When running hidden, drives offscreen rendering on Android.
  void SetHiddenInitializing(bool initializing);

  // Called exactly once, right before the instance is destroyed or shut down
  // (whichever comes first), and before its host WebContents are torn down.
  using DestructionCallback = base::OnceCallback<void(GlicInstance*)>;
  base::CallbackListSubscription RegisterWillBeDestroyed(
      DestructionCallback callback) override;

  // Host::InstanceDelegate:
  void CreateTab(const ::GURL& url,
                 bool open_in_background,
                 const std::optional<int32_t>& window_id,
                 glic::mojom::WebClientHandler::CreateTabCallback callback,
                 bool show_side_panel = true) override;
  void FetchZeroStateSuggestions(
      bool is_first_run,
      std::optional<std::vector<std::string>> supported_tools,
      glic::mojom::WebClientHandler::
          GetZeroStateSuggestionsForFocusedTabCallback callback) override;
  void RegisterConversation(
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::RegisterConversationCallback callback) override;
  void OnConversationStatusChanged(
      mojom::ConversationStatusPtr status,
      Host::InstanceDelegate::ConversationStatusSource source) override;

  void OnWebClientCleared() override;
  void PrepareForOpen() override;
  void OnUserInputSubmitted(mojom::WebClientMode mode,
                            mojom::PromptType prompt_type) override;
  void OnResponseStarted() override;
  void OnResponseStopped(mojom::ResponseStopCause cause) override;
  void OnInteractionModeChange(mojom::WebClientMode new_mode) override;
  glic::GlicInstanceMetrics& instance_metrics() override;
  GlicSkillsManager& skills_manager() override;

  std::unique_ptr<GlicWebContentsManager> CreateWebContentsManager() override;
  void CreateZeroStateSuggestionsHandler(
      mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver)
      override;
  void CreateGeminiEnterpriseHandler(
      mojo::PendingReceiver<mojom::GeminiEnterpriseHandler> receiver) override;
  GlicActuationLocalityTracker& actuation_locality_tracker() override;
  bool HibernateIfEligible(GlicHibernationReason reason) override;
  ObservableValueView<bool>& awaiting_response() override;
  // GlicUiEmbedder::Delegate:

  void OnEmbedderWindowActivationChanged(bool has_focus) override;
  void SwitchConversation(
      const ShowOptions& options,
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback) override;
  // Notifies that the embedder has closed. Guaranteed to be called for all
  // close sources.
  void DidCloseFor(EmbedderKey key, EmbedderCloseReason reason) override;
  void OnUserLeftPanel(BrowserWindowInterface& window,
                       bool closed_by_user) override;
  void UpdatePanelState() override;
  // Opens the floating UI for this instance
  void Detach(tabs::TabInterface& tab) override;
  void Attach(tabs::TabHandle tab) override;
  void AcceptNativeFre() override;
  bool IsAutomaticActivationSuppressed() const override;

  // GlicInstance:
  ObservableValueView<mojom::PanelState>& GetPanelState() const override;

  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;

  // Host::Observer
  void ClientReadyToShow(const mojom::OpenPanelInfo& open_info) override;
  void ContentsCreated() override;
  void WebClientDisconnected() override;
  void ClientLoadErrorOccurred(const ClientLoadError& error) override;
  void ContextAccessIndicatorChanged(bool enabled) override;
  void PanelUserInteraction() override;

  // Returns true if `url` is a tutorial or marketing URL eligible to bypass
  // onboarding suppression and auto-peek during daisy chaining.
  static bool IsTutorialMarketingUrl(const GURL& url,
                                     const GlicProviderSpec& provider_spec);

  // Test support.
#if !BUILDFLAG(IS_ANDROID)
  views::View* GetActiveEmbedderGlicViewForTesting();
  class GlicFloatingUi* GetFloatingUiForTesting();
#endif
  tabs::TabInterface* GetActiveEmbedderTabForTesting();
  void SetActiveEmbedderForTesting(std::optional<EmbedderKey> new_key);
  std::string DescribeForTesting();
  bool is_offscreen_rendering_active_for_testing() const {
    return offscreen_rendering_controller_.is_active();
  }
  bool is_foreground_embedder_timer_running_for_testing() const {
    return maybe_activate_foreground_embedder_timer_.IsRunning();
  }

  base::WeakPtr<GlicInstanceImpl> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // GlicActorTaskManager::Delegate:
  void OnTabAddedToTask(actor::TaskId task_id,
                        const tabs::TabInterface::Handle& tab_handle) override;
  void OnTaskIdChanged(std::optional<int> task_id) override;

 private:
  struct EmbedderEntry {
    EmbedderEntry();
    ~EmbedderEntry();
    EmbedderEntry(EmbedderEntry&&);
    EmbedderEntry& operator=(EmbedderEntry&&);

    std::unique_ptr<GlicUiEmbedder> embedder;
    raw_ptr<tabs::TabInterface> tab;
    base::CallbackListSubscription destruction_subscription;
    base::CallbackListSubscription tab_activation_subscription;
    base::CallbackListSubscription tab_deactivation_subscription;
    base::CallbackListSubscription tab_detach_subscription;
    base::Time last_active_time;
    bool had_focus_on_tab_deactivation = false;
  };

  // `notify_panel_newly_shown` is true when a newly active embedder means the
  // panel was shown, rather than visibility being re-reported.
  void NotifyVisibilityChange(bool notify_panel_newly_shown = false);
  void NotifyInstanceChanged();

  // Returns the active embedder if and only if `key` is currently the active
  // embedder key. Useful for re-validating that the target embedder has not
  // been deactivated or destroyed across synchronous observer notifications.
  GlicUiEmbedder* GetActiveEmbedderForKey(EmbedderKey key);
  GlicUiEmbedder* GetEmbedderForKey(EmbedderKey key);
  EmbedderKey GetEmbedderKeyForTab(tabs::TabInterface* tab) const;
  EmbedderEntry* GetEmbedderEntry(EmbedderKey key);
  void DeactivateCurrentEmbedder();
  void OnAllEmbeddersInactive();
  void UpdateActivationState();
  void NotifyWebTabVisibilityChanged();
  GlicUiEmbedder* CreateActiveEmbedder(ShowOptions& options);
  GlicUiEmbedder* CreateActiveEmbedderForSidePanel(
      const SidePanelShowOptions& options);
  GlicUiEmbedder* CreateActiveEmbedderForFloaty(
      const gfx::Rect& initial_bounds,
      tabs::TabInterface::Handle source_tab);
  void ShowInactiveSidePanelEmbedderFor(const SidePanelShowOptions& options);
  void SetActiveEmbedderAndNotifyVisibilityChange(
      std::optional<EmbedderKey> new_key);
  void ClearActiveEmbedderAndNotifyVisibilityChange();
  void CloseInternal(EmbedderKey key,
                     EmbedderEntry& entry,
                     const CloseOptions& options = {});
  bool MaybeShowHostUi(GlicUiEmbedder& embedder,
                       mojom::InvocationSource source,
                       std::optional<std::string> prompt_suggestion,
                       mojom::FreOverride fre_override,
                       std::optional<std::string> turn_id);
  void OnBoundTabDestroyed(tabs::TabInterface* tab);
  void OnBoundTabActivated(tabs::TabInterface* tab);
  void OnBoundTabWillDeactivate(tabs::TabInterface* tab);
  void OnBoundTabActivatedAsync(base::WeakPtr<tabs::TabInterface> tab);
  void ReshowSidePanelForActivatedTab(tabs::TabInterface& tab,
                                      bool prefer_peek,
                                      bool focus_on_show);
  bool ShouldDoAutomaticActivation() const;
  void OnZeroStateSuggestionsFetched(
      mojom::ZeroStateSuggestionsPtr suggestions,
      mojom::WebClientHandler::GetZeroStateSuggestionsForFocusedTabCallback
          callback,
      std::vector<std::string> returned_suggestions);
  void MaybeDeactivateEmbedder(EmbedderKey key);
  void MaybeWarmZeroStateSuggestions(mojom::InvocationSource invocation_source);

  void UpdateLastActiveTime(EmbedderKey key);
  bool ShouldShowInactiveSidePanel(const SidePanelShowOptions& options) const;

  // Idempotency helper: if the instance is hibernated (!host_.IsAwake()),
  // creates the WebContents manager. No-op if contents already exist.
  void EnsureHostAwake();

  tabs::TabInterface* FindForegroundTabToActivate() const;
  void MaybeActivateForegroundEmbedder();
  void MaybeRemoveBlankInstanceOnClose();

  // Checks if the instance is ready to be removed (i.e. it has no embedders
  // and no remaining pinned tabs). If so, posts a task to the
  // coordinator delegate to destroy this instance asynchronously for `reason`.
  void MaybeRemoveInstance(InstanceRemovalReason reason);
  // Executes the asynchronous removal of this instance. Should not be called
  // directly; call MaybeRemoveInstance() instead.
  void ExecuteRemoveInstance(InstanceRemovalReason reason);
  bool CanBeRemoved();
  EmbedderEntry& BindTab(tabs::TabInterface* tab,
                         GlicPinTrigger pin_trigger,
                         bool pin_on_bind);
  // For any pinned tab not already bound to a conversation bind it to this one.
  void OnTabPinningStatusEvent(tabs::TabInterface* tab,
                               GlicPinningStatusEvent event);
  bool NotifyPanelWillOpen(mojom::InvocationSource invocation_source,
                           std::optional<std::string> prompt_suggestion,
                           mojom::FreOverride fre_override,
                           std::optional<std::string> turn_id);

  void MaybeShowShortcutSnoozePromo();
  void MaybeShowCriticalActionFeaturePromo();

  // Updates the floating panel can attach state.
  void UpdateFloatingPanelCanAttach();

  void OnEmbedderClosed(EmbedderKey key);

  mojom::PanelState ComputePanelState();

  void OnActuatingChanged(bool actuating);
  void SetAwaitingResponse(bool awaiting_response);
  void UpdateAwaitingResponseTimeoutTimer();
  void MaybeScheduleEmbedderlessHibernation();
  void OnEmbedderlessHibernationGracePeriodExpired();
  void OnExperimentalTriggeringSessionChanged(bool active);

  // GlicNativeFreController::Delegate:
  bool HasPrimaryWebClient() const override;
  void PromoteActiveEmbedderToNativeFre(
      mojom::InvocationSource invocation_source,
      std::optional<std::string> prompt_suggestion) override;
  void UpdateInactivePendingFreOverride(
      mojom::InvocationSource invocation_source,
      std::optional<std::string> prompt_suggestion,
      mojom::FreOverride fre_override) override;

  // GlicOffscreenRenderingController::Delegate:
  bool IsAwaitingResponse() const override;
  content::WebContents* GetOffscreenRenderingContents() const override;
  content::Visibility GetExpectedVisibility() const override;

  using ConversationInfoChangedCallbackList =
      base::RepeatingCallbackList<void(const mojom::ConversationInfo&)>;
  ConversationInfoChangedCallbackList conversation_info_changed_callback_list_;

  base::OnceCallbackList<void(GlicInstance*)> will_be_destroyed_callbacks_;
  base::ObserverList<GlicInstanceObserver> observers_;

  raw_ptr<Profile> profile_;
  raw_ptr<GlicKeyedService> service_;

  base::WeakPtr<InstanceCoordinatorDelegate> coordinator_delegate_;
  InstanceId id_;

  // The single source of truth for all embedders.
  // A tabs::TabInterface* key is a tab-bound side panel.
  // A FloatingEmbedderKey key is the instance-bound floating panel.
  base::flat_map<EmbedderKey, EmbedderEntry> embedders_;

  // The single, unambiguous source of truth for the active UI.
  std::optional<EmbedderKey> active_embedder_key_;

  // The empty embedder delegate is owned by this instance and its lifetime is
  // guaranteed to be longer than `host_` because it is declared before `host_`.
  glic::EmptyEmbedderDelegate empty_embedder_delegate_;
  // `IsActive` can be called by `host_`, so the member needs to outlive it.
  bool is_active_ = false;
  // True when an active embedder window has focus (or floaty mic is listening).
  // Combined with `HasActiveWebTab()` to compute `is_active_`.
  bool embedder_has_focus_ = false;
  // Declared before `host_` so `host_` (and its `GlicWebClientHandler`
  // callback subscription) is destroyed before the tracker, and after
  // `observers_` so the tracker's `ScopedObservation` unregisters first.
  std::unique_ptr<GlicActuationLocalityTracker> actuation_locality_tracker_;
  Host host_;
  // Never null
  mojom::ConversationInfoPtr conversation_info_ =
      mojom::ConversationInfo::New();

  GlicSharingManagerCoordinator sharing_manager_coordinator_;

  // GlicInstanceMetrics ctor requires the sharing_manager_ above, so it must be
  // declared after it to prevent memory errors.
  GlicInstanceMetrics instance_metrics_;

  mojom::WebClientMode interaction_mode_ = mojom::WebClientMode::kText;

  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  base::ScopedObservation<Host, Host::Observer> host_observation_{this};
  bool zss_warming_enabled_ = true;
  enum class DaisyChainingSuppressionState {
    kDefault,
    kSuppressed,
    kUnlocked,
  };

  DaisyChainingSuppressionState daisy_chaining_suppression_state_ =
      DaisyChainingSuppressionState::kDefault;

  std::unique_ptr<GlicZeroStateSuggestionsManager>
      zero_state_suggestions_manager_;
  std::unique_ptr<GlicSkillsManagerImpl> skills_manager_;
  std::unique_ptr<GlicActorTaskManager> actor_task_manager_;
  std::unique_ptr<GlicGeminiEnterpriseManager> gemini_enterprise_manager_;
  std::unique_ptr<GlicExperimentalTriggeringManager>
      experimental_triggering_manager_;
  base::CallbackListSubscription pinned_tabs_change_subscription_;
  base::CallbackListSubscription actuating_changed_subscription_;
  base::CallbackListSubscription experimental_triggering_session_subscription_;

  base::OneShotTimer inactivity_timer_;
  base::Time last_activation_timestamp_;
  base::TimeTicks last_deactivation_timestamp_;
  ObservableValue<mojom::PanelState> panel_state_;
  base::TimeTicks last_prompt_submission_time_;
  // True if user input has been submitted in the current web client. Reset when
  // the web client disconnects/reloads, the instance hibernates or shuts down,
  // or an in-place conversation switch resets to a blank conversation, so a
  // blank client is not stuck ineligible for hibernation.
  bool has_input_submitted_in_current_web_client_ = false;

  base::OneShotTimer remove_blank_instance_timer_;
  // Grace period before hibernating an awake instance with no bound UI
  // embedders, so quickly switching back to a prior conversation avoids a
  // web-client reload.
  base::OneShotTimer embedderless_hibernation_grace_timer_;
  base::OneShotTimer maybe_activate_foreground_embedder_timer_;
  ObservableValue<bool> awaiting_response_{false};

  // True during the synchronous execution of `CreateTab()`, which is called
  // when the user clicks a link inside the Glic panel.
  bool is_creating_tab_from_glic_panel_link_click_ = false;

  // True while Show() is executing. Used to prevent re-entrant calls to Show()
  // and suppress automatic activations triggered by synchronous side effects
  // (e.g. window activation changes during embedder transitions).
  bool is_in_show_ = false;
  int automatic_activation_suppression_count_ = 0;

  // True while an embedder may be activated without the user showing a panel:
  // MaybeActivateForegroundEmbedder() reactivating one that was still visible,
  // or OnBrowserActivated() reshowing one when its window is focused. Such
  // activations aren't reported as newly active embedders.
  bool suppress_activation_report_ = false;

  // Whether the active embedder's activation was reported to the coordinator.
  // A suppressed activation is reported by the next show of that embedder that
  // isn't suppressed, such as the reshow for a switch to its tab.
  bool active_embedder_activation_reported_ = false;

  // True if we should suppress showing the panel when a tab is added to a task.
  bool suppress_show_on_tab_added_to_task_ = false;

  std::optional<TabGroupBinding> tab_group_binding_;

  struct WebTabEntry {
    tabs::TabHandle tab_handle;
    bool is_active = false;
  };
  base::flat_map<WebHostId, WebTabEntry> web_tabs_;

  GlicNativeFreController native_fre_controller_;

  GlicOffscreenRenderingController offscreen_rendering_controller_{*this};

  base::OneShotTimer awaiting_response_timeout_timer_;

  base::WeakPtrFactory<GlicInstanceImpl> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_INSTANCE_IMPL_H_
