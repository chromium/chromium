// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_HOST_H_
#define CHROME_BROWSER_GLIC_HOST_HOST_H_

#include <deque>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_provider.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

class Profile;
namespace content {
class WebContents;
class RenderProcessHost;
}  // namespace content
namespace glic {
class GlicKeyedService;
class GlicPageHandler;
class GlicWebClientManager;
class GlicWebContentsManager;
class GlicInstanceMetrics;
class GlicInstanceMetricsBackwardsCompatibility;

class GlicActuationLocalityTracker;
class GlicPinCandidateProvider;
class GlicSkillsManager;
class GlicExperimentalTriggeringManager;
class GlicWebClientAccess;
class ScopedModalDialogManagerDelegate;

// The host owns the WebUI that contains the main glic UI and the web client.
// TODO(crbug.com/409332639): Better encapsulate details here.
class Host : public GlicSharingManagerProvider {
 public:
  class EmbedderDelegate {
   public:
    virtual ~EmbedderDelegate() = default;

    // Optional, does nothing by default.
    // If supported, ensure `callback` is invoked after the animation finishes
    // or is destroyed.
    virtual void Resize(const gfx::Size& size,
                        base::TimeDelta duration,
                        base::OnceClosure callback);

    // Allows the user to manually resize the widget by dragging. If the widget
    // hasn't been created yet, apply this setting when it is created. No effect
    // if the widget doesn't exist or the feature flag is disabled.
    virtual void SetDragResizeEnabled(bool enabled);

    // Attaches glic to the last focused Chrome window.
    virtual void Attach() = 0;
    virtual void Detach() = 0;
    virtual void ClosePanel() = 0;
    // Sets the minimum widget size that the widget will allow the user to
    // resize to.
    virtual void SetMinimumWidgetSize(const gfx::Size& size);

    // Returns true if the glic widget is visible.
    virtual bool IsShowing() const = 0;

    virtual void SwitchConversation(
        glic::mojom::ConversationInfoPtr info,
        mojom::WebClientHandler::SwitchConversationCallback callback) = 0;

    // Called when the microphone status changes in the web client.
    virtual void OnMicrophoneStatusChanged(mojom::MicrophoneStatus status) = 0;

    // Returns true if the embedder currently holds focus that should be
    // preserved across `Host::Reload()`.
    virtual bool ShouldRestoreFocusAfterReload();

    // Restores focus onto replacement contents (or parks focus on the panel
    // container while loading) after `Host::Reload()` completes `Awaken()`.
    virtual void RestoreFocusAfterReload();
  };

  // Functions that are on either GlicInstance or GlidKeyedService.
  // Interface for methods that the host can call on an instance.
  // TODO(refactor): This interface should eventually be combined with
  // InstanceInterfaceForMigration.
  class InstanceDelegate {
   public:
    virtual ~InstanceDelegate() = default;
    virtual void CreateTab(
        const ::GURL& url,
        bool open_in_background,
        const std::optional<int32_t>& window_id,
        glic::mojom::WebClientHandler::CreateTabCallback callback,
        bool show_side_panel = true) = 0;

    virtual void FetchZeroStateSuggestions(
        bool is_first_run,
        std::optional<std::vector<std::string>> supported_tools,
        glic::mojom::WebClientHandler::
            GetZeroStateSuggestionsForFocusedTabCallback callback) = 0;

    virtual void CreateZeroStateSuggestionsHandler(
        mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver) = 0;

    virtual void CreateGeminiEnterpriseHandler(
        mojo::PendingReceiver<mojom::GeminiEnterpriseHandler> receiver) = 0;

    virtual void RegisterConversation(
        glic::mojom::ConversationInfoPtr info,
        mojom::WebClientHandler::RegisterConversationCallback callback) = 0;

    virtual void OnConversationStatusChanged(
        mojom::ConversationStatusPtr status) = 0;

    virtual void OnWebClientCleared() = 0;
    virtual void PrepareForOpen() = 0;
    virtual void OnUserInputSubmitted(mojom::WebClientMode mode,
                                      mojom::PromptType prompt_type) = 0;
    virtual void OnResponseStarted() = 0;
    virtual void OnResponseStopped(mojom::ResponseStopCause cause) = 0;

    virtual void OnInteractionModeChange(mojom::WebClientMode new_mode) = 0;
    virtual GlicInstanceMetrics& instance_metrics() = 0;
    virtual GlicInstanceMetricsBackwardsCompatibility&
    instance_metrics_backwards_compatibility() = 0;

    virtual GlicSkillsManager& skills_manager() = 0;

    virtual std::unique_ptr<GlicWebContentsManager>
    CreateWebContentsManager() = 0;
    virtual GlicExperimentalTriggeringManager*
    GetExperimentalTriggeringManager() = 0;

    virtual GlicActuationLocalityTracker& actuation_locality_tracker() = 0;

    // Hibernates the owning instance if it is eligible for background
    // hibernation, deactivating any embedder and cancelling in-flight
    // invocations before hibernating this host. Returns whether hibernation
    // occurred.
    virtual bool HibernateIfEligible() = 0;
  };

  class Observer : public base::CheckedObserver {
   public:
    // Called when Glic is connected to the WebClient.
    virtual void WebClientConnected() {}
    // Called when Glic is disconnected from the WebClient.
    virtual void WebClientDisconnected() {}

    // Called when the web client state changes.
    virtual void WebClientStateChanged(mojom::WebClientState state) {}

    // Called when the client is ready to show, invoked sometime after
    // `Host::PanelWillOpen()` is called.
    virtual void ClientReadyToShow(const mojom::OpenPanelInfo&) {}

    // TODO(b/409332639): These signals are dubious, is this what window
    // controller really wants to know?

    // Called when the web client initialize has failed.
    virtual void WebClientInitializeFailed() {}
    // The webview reached a login page.
    virtual void LoginPageCommitted() {}
    // Called when the active WebContents in the host changes (e.g. in
    // NoWebview mode when swapping between the overlay WebUI and guest).
    virtual void ActiveWebContentsChanged(content::WebContents* new_contents) {}
    // Called after the host creates new contents in `Awaken()` (when waking
    // from hibernation or reloading). Note that active UI embedders
    // (`GlicFloatingUi`, `GlicSidePanelUi`) are constructed after `Awaken()`
    // when waking from hibernation, so they handle initial setup in their
    // constructors and only observe `ContentsCreated()` during `Reload()`.
    virtual void ContentsCreated() {}

    // Called when the WebUI state changes in the glic WebUI.
    // If the glic WebUI is destroyed, the webUI state is returned to
    // kUninitialized.
    virtual void WebUiStateChanged(mojom::WebUiState state) {}

    // Called when the client failed to become usable. Unlike
    // WebUiStateChanged() this describes the cause rather than the panel, and
    // it is reported in both the webview and no-webview worlds.
    virtual void ClientLoadErrorOccurred(ClientLoadErrorReason reason) {}

    // Called when the client load state changes.
    virtual void ClientLoadStateChanged(ClientLoadState state) {}

    // Called when the native loading placeholder visibility changes.
    virtual void NativeLoadingStateChanged(bool is_showing) {}

    virtual void ContextAccessIndicatorChanged(bool enabled) {}

    // Called when the user interacts directly with the Glic panel (guest web
    // contents, overlay WebUI, or native loading placeholder), such as a click,
    // key press, touch, or scroll.
    virtual void PanelUserInteraction() {}
  };

  // When no sharing manager provider is supplied, GlicKeyedService is used.
  explicit Host(Profile* profile,
                GlicSharingManagerProvider* sharing_manager_provider,
                GlicInstance* glic_instance,
                InstanceDelegate* instance_delegate);
  Host(const Host&) = delete;
  ~Host() override;
  Host& operator=(const Host&) = delete;

  Profile* profile() const { return profile_; }
  GlicInstance* glic_instance() const { return glic_instance_; }

  void SetDelegate(EmbedderDelegate* delegate);

  struct PanelWillOpenOptions {
    PanelWillOpenOptions();
    ~PanelWillOpenOptions();
    PanelWillOpenOptions(PanelWillOpenOptions&&);
    PanelWillOpenOptions& operator=(PanelWillOpenOptions&&);

    // The conversation to open. If conversation_id is unset/empty, the web
    // client will open a new conversation.
    glic::mojom::ConversationInfoPtr conversation_info =
        glic::mojom::ConversationInfo::New();
    // If set, the textbox for user input will be populated with the given
    // string before the panel opens.
    std::optional<std::string> prompt_suggestion;
    // If set, the suggested query will be auto-sent after the panel opens.
    bool auto_send = false;
    // Up to 3 most recently active conversations, ordered by most recently
    // active first.
    std::optional<std::vector<glic::mojom::ConversationInfoPtr>>
        recently_active_conversations;
    // An override for the First Run Experience.
    mojom::FreOverride fre_override = mojom::FreOverride::kUnspecified;
  };

  // Sets whether the host is visible in an embedder. This signal is debounced
  // on hide, so it will receive a slightly delayed off signal.
  void SetDebouncedVisibility(bool is_visible);

  void PanelWillOpen(mojom::InvocationSource invocation_source,
                     PanelWillOpenOptions options);

  void PanelWasClosed();

  // Requests the primary web client to stop microphone recording. Virtual for
  // testing.
  virtual void StopMicrophone(base::OnceClosure done);

  void SwitchConversation(
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback);

  // Wakes up the host. When awake, the host will maintain a web client.
  void Awaken();
  // Frees resources, no longer maintaining the web client.
  void Hibernate();
  // Returns true if the host should maintain the web client.
  bool IsAwake() const;

  // The provider change that was pending when this host was created. It's
  // fixed for the host's lifetime, so a provider change never affects an
  // existing instance, even across hibernation or reloads.
  GlicProviderChange pending_provider_change() const {
    return pending_provider_change_;
  }

  // Whether the user had completed the FRE of the latched provider when this
  // host was created, i.e. had already used it. Fixed like
  // `pending_provider_change()`.
  bool onboarded_to_latched_provider() const {
    return onboarded_to_latched_provider_;
  }

  // The provider switch to tell the user about in this host, or `kNone`. Set
  // when the host is created, unless a provider change is pending, and cleared
  // once the user acknowledges it, in this or another instance.
  GlicProviderChange provider_switch_notice() const {
    return provider_switch_notice_;
  }

  // Records that the user acknowledged the provider switch notice, so that
  // it's no longer shown in this or later instances. No-op if this host has no
  // notice.
  void AcknowledgeProviderSwitchNotice();

  // Reload the web contents.
  void Reload();

  // Signals the glic WebUI that the glic window will be shown soon.
  void NotifyWindowIntentToShow();

  // Reloads the client if it is in a recoverable failure/crashed state when
  // the host's active embedder window becomes active again (e.g. returning to
  // Chrome after a background renderer kill).
  void MaybeReloadOnReactivation();

  // Waits for the client load to finish, or runs `callback` immediately if
  // loading has already succeeded or failed.
  void WaitForLoad(base::OnceCallback<void(bool failed)> callback);

  // Signals the glic WebUI to adjust the zoom level of its hosted webview.
  void Zoom(mojom::ZoomAction zoom_action, ZoomSource source);

  // Initiates printing for the active Glic web contents if printing is enabled.
  // Returns true if the print shortcut was handled (even if no new print was
  // started, e.g. when nothing printable is available or a modal dialog is
  // already active); returns false if printing is disabled so the shortcut can
  // fall through.
  bool Print();

  // GlicSharingManagerProvider Implementation.
  GlicSharingManagerInternal& GetSharingManagerInternal() override;

  GlicPinCandidateProvider& pin_candidate_provider() override;

  Host::InstanceDelegate& instance_delegate();

  GlicInstance& instance() { return *glic_instance_; }

  GlicInstanceMetrics& instance_metrics() {
    return instance_delegate().instance_metrics();
  }

  GlicInstanceMetricsBackwardsCompatibility&
  instance_metrics_backwards_compatibility() {
    return instance_delegate().instance_metrics_backwards_compatibility();
  }

  InstanceId GetInstanceId() const;

  void OnGuestWebClientCleared(bool had_web_client);

  GlicWebContentsManager* contents_manager() { return contents_.get(); }
  // Returns the WebUI web contents. May be null.
  content::WebContents* webui_contents() const;

  // Attaches `delegate` to all WebContents managed by this host.
  void AttachModalDialogManagerDelegate(
      ScopedModalDialogManagerDelegate& delegate);

  // Sets the visibility override of the WebUI web contents.
  void SetWebContentsVisibilityOverride(
      std::optional<content::Visibility> visibility_override);
  content::Visibility web_contents_visibility() const {
    return web_contents_visibility_;
  }

  // Returns the WebClient web contents. May be null.
  content::WebContents* web_client_contents() const;

  // Returns whether `contents` is the glic WebUI web contents.
  bool IsGlicWebUi(content::WebContents* contents) const;

  // Returns the guest main frame. May be null and may change over time.
  content::RenderFrameHost* GetGuestMainFrame() const;

  // Returns the list of page handlers for glic WebUI pages.
  std::vector<GlicPageHandler*> GetPageHandlersForTesting();
  GlicPageHandler* GetPrimaryPageHandlerForTesting();
  GlicWebClientManager* GetWebClientManagerForTesting();

  // TODO(b/409332639): Hide direct access to the web client.
  // TODO(harringtond): Rename to GetWebClient() if we can't remove this.
  GlicWebClientAccess* GetPrimaryWebClient() const;

  void CreateWebClient(
      mojo::PendingReceiver<glic::mojom::WebClientHandler> web_client_receiver);

  void ManualResizeChanged(bool resizing);

  // Whether the primary client is alive and has returned from PanelWillOpen().
  // This transitions to false after PanelWasClosed() is called.
  bool IsPrimaryClientOpen() const;

  // The state of the web client, or `kUninitialized` if there is none. This is
  // `kWarmed` between `WebClientCreated()` and `WebClientInitialized()`, while
  // `IsWebClientConnected()` is still false.
  mojom::WebClientState web_client_state() const;

  // What the guest is showing, or `std::nullopt` if the host is hibernated or
  // its contents manager does not track it.
  std::optional<GuestState> GetGuestState() const;

  // Whether the primary web client is connected. Guaranteed not to be true
  // until the initialize() handshake has completed.
  virtual bool IsWebClientConnected() const;
  bool IsContextAccessIndicatorEnabled() const;

  std::optional<mojom::InvocationSource> invocation_source() const {
    return invocation_source_;
  }

  void SetInvocationSource(mojom::InvocationSource invocation_source) {
    invocation_source_ = invocation_source;
  }

  mojom::MicrophoneStatus microphone_status() const {
    return microphone_status_;
  }

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Returns the current WebUI state, or kUninitialized if there is no active
  // glic WebUI.
  const mojom::WebUiState& GetPrimaryWebUiState() const {
    return primary_webui_state_;
  }

  // The load state of the glic client. `kReady` if and only if
  // `web_client_state()` is `kResponsive` or `kUnresponsive`.
  ClientLoadState client_load_state() const { return client_load_state_; }

  // Returns whether the embedder should currently display the native loading
  // placeholder view.
  virtual bool IsShowingNativeLoading() const;

  // The reason for the current client load failure when `client_load_state()`
  // is `ClientLoadState::kError`, or `std::nullopt` when no failure reason has
  // been reported. Set from `ClientLoadErrorOccurred()` or
  // `SetClientLoadFailed()` before `client_load_state()` transitions to
  // `kError`, and cleared by `ClearClientLoadFailed()`, when the client
  // becomes ready, or when the host hibernates, so it never describes an
  // earlier load.
  std::optional<ClientLoadErrorReason> client_load_error_reason() const {
    return client_load_error_reason_;
  }

  // Called by whatever is hosting the client (the glic WebUI, or
  // `GlicNoWebviewContentsManager`) when the client enters or leaves a state
  // it cannot recover from without being reloaded.
  //
  // Hosts report failure only. Readiness is derived here from the web client
  // state machine, so a host cannot claim a client is usable when it is not,
  // and `client_load_state()` is `kError` or `kLoading` only while the client
  // has yet to come up.
  void SetClientLoadFailed(ClientLoadErrorReason error_reason);
  void ClearClientLoadFailed();

  // As above, for reports coming from a WebUI page handler. Ignored unless
  // `page_handler` is the current page handler: the glic window supports
  // right-click->Reload, during which two page handlers briefly coexist, and a
  // late report from the outgoing one must not overwrite the new load's state.
  void SetClientLoadFailed(GlicPageHandler* page_handler,
                           ClientLoadErrorReason error_reason);
  void ClearClientLoadFailed(GlicPageHandler* page_handler);

  void NotifyInstanceActivationChanged(bool is_active);
  void OnActuatingChanged(bool actuating);
  void OnTaskTabsVisibilityChanged(bool has_visible_tab);

  // Notifies observers that the user directly interacted with the Glic panel
  // (guest WebContents, overlay WebUI, or native loading placeholder).
  void OnPanelUserInteraction();

  // Informs the web client that additional context is available.
  void NotifyAdditionalContext(mojom::AdditionalContextPtr context);

  // Informs the web client that a paste or drop into Glic was blocked by
  // product or context eligibility checks.
  void NotifyDataTransferActionsBlocked(
      mojom::DataTransferActionsBlockedNoticePtr notice);

  // Returns the RenderProcessHost for the WebClient, or nullptr if none.
  content::RenderProcessHost* GetWebClientRenderProcessHost() const;

  // Returns the page handler that owns the WebUI web contents.
  GlicPageHandler* FindPageHandlerForWebUiContents(
      const content::WebContents* webui_contents);

  //////////////////////////////////////////////////////////////////////////
  // Methods intended to be used by page handler or web client handler
  //////////////////////////////////////////////////////////////////////////

  // Called when a login page was committed in a glic webview.
  void LoginPageCommitted(GlicPageHandler* page_handler);

  void WebClientInitialized();
  void WebClientInitializeFailed();

  void SetContextAccessIndicator(bool enabled);

  // Informs the host that the WebUi state has changed.
  void WebUiStateChanged(GlicPageHandler* page_handler,
                         mojom::WebUiState new_state);

  // Informs the host that the client failed to become usable, and why.
  // Repeated errors are not deduplicated; an error after a reload is a
  // genuinely new event.
  void ClientLoadErrorOccurred(ClientLoadErrorReason reason);

  // Called when the web client changes its mode.
  void OnInteractionModeChange(mojom::WebClientMode new_mode);

  // Called when the microphone status changes in the web client.
  void OnMicrophoneStatusChanged(mojom::MicrophoneStatus status);

  // Sets the size of the glic window to the specified dimensions. Callback
  // runs when the animation finishes or is destroyed, or soon if the window
  // doesn't exist yet. In this last case `size` will be used for the
  // initial size when creating the widget later.
  void ResizePanel(const gfx::Size& size,
                   base::TimeDelta duration,
                   base::OnceClosure callback);

  // Allows the user to manually resize the widget by dragging. If the widget
  // hasn't been created yet, apply this setting when it is created. No effect
  // if the widget doesn't exist or the feature flag is disabled.
  void SetDragResizeEnabled(bool enabled);
  void HibernateImpl(bool is_destroying);
  void AttachPanel();
  void DetachPanel();
  void ClosePanel();

  // Sets the minimum widget size that the widget will allow the user to resize
  // to.
  void SetMinimumWidgetSize(const gfx::Size& size);

  // Returns true if the widget is visible.
  bool IsWidgetShowing(GlicWebClientAccess* client) const;

  base::WeakPtr<Host> GetWeakPtr() { return weak_ptr_factory_.GetWeakPtr(); }

  void FloatingPanelCanAttachChanged(bool can_attach);

  // Returns if the outer frame matches either the WebUI frame or the guest
  // frame.
  bool IsWebContentPresentAndMatches(content::RenderFrameHost* rfh);

  void NotifyActorTaskListRowClicked(int32_t task_id);

  virtual void Invoke(mojom::InvokeOptionsPtr options,
                      base::OnceClosure callback);
  void InvokeWithAutoSubmit(InvokeWithAutoSubmitPasskey auto_submit_passkey,
                            mojom::InvokeOptionsPtr options,
                            base::OnceClosure callback);

  void WebUIPageHandlerAdded(GlicPageHandler* page_handler);
  void WebUIPageHandlerRemoved(GlicPageHandler* page_handler);

  class Metrics {
   public:
    void OnContentsCreated();
    void OnContentsDestroyed();

   private:
    base::TimeTicks contents_creation_time_;
  };

 private:
  friend class GlicWebClientManager;

  void UnsetWebClient();
  void InvokeInternal(mojom::InvokeOptionsPtr options,
                      base::OnceClosure callback);
  void OnWebClientStateChanged(mojom::WebClientState state);

  GlicKeyedService& glic_service();
  GlicPageHandler* page_handler() const;
  bool IsGlicWebUiHost(content::RenderProcessHost* host) const;

  struct ClientState {
    // True if the response to PanelWillOpen was received. Cleared when
    // PanelWasClosed() is called or when the web client is disconnected.
    bool open_complete = false;
    bool context_access_indicator_enabled = false;
  };

  void PanelWillOpenComplete(GlicWebClientAccess* client,
                             mojom::OpenPanelInfoPtr open_info);
  GlicWebClientManager* web_client_manager();
  const GlicWebClientManager* web_client_manager() const;
  content::Visibility GetExpectedVisibility() const;
  void UpdateVisibility();

  // Recomputes `client_load_state_` from `client_load_failed_` and web client
  // connectivity, notifying observers if it changed.
  void UpdateClientLoadState();

  void UpdateNativeLoadingState();
  bool ComputeIsShowingNativeLoading() const;
  void OnNativeLoadingChanged(bool is_showing);
  void OnGuestNavigationStarted();

  void OnActiveWebContentsChanged(content::WebContents* new_contents);

  // Clears the provider switch notice once it's no longer due, e.g. because
  // the user continued from it in another instance.
  void OnKnownProviderChanged();

  raw_ptr<Profile> profile_;

  const GlicProviderChange pending_provider_change_;
  const bool onboarded_to_latched_provider_;

  GlicProviderChange provider_switch_notice_;
  // Watches the known provider while `provider_switch_notice_` is set.
  PrefChangeRegistrar known_provider_registrar_;

  // The instance that owns this host.
  raw_ptr<InstanceDelegate> instance_delegate_;
  // Never null, GlicInstance owns this.
  raw_ptr<GlicInstance> glic_instance_;

  // Null before `Initialize()` and after `Shutdown()`.
  raw_ptr<EmbedderDelegate> delegate_;
  base::ReentrantObserverList<Observer> observers_;

  // The invocation source if the panel was opened. This remains present even
  // after the panel is closed.
  std::optional<mojom::InvocationSource> invocation_source_;
  bool panel_open_ = false;
  // Whether the host is (or was recently) showing on an embedder.
  bool debounced_visibility_ = false;
  bool is_manually_resizing_ = false;
  std::optional<PanelWillOpenOptions> pending_panel_open_options_;
  base::flat_map<mojom::AdditionalContextSource, mojom::AdditionalContextPtr>
      pending_additional_contexts_;
  mojom::WebUiState primary_webui_state_ = mojom::WebUiState::kUninitialized;
  // Whether the current client load has failed; set by `SetClientLoadFailed()`
  // and cleared by `ClearClientLoadFailed()`.
  bool client_load_failed_ = false;
  // The cause reported for the current failure, if any; see
  // `client_load_error_reason()`.
  std::optional<ClientLoadErrorReason> client_load_error_reason_;
  // Derived from `client_load_failed_` and web client connectivity.
  ClientLoadState client_load_state_ = ClientLoadState::kLoading;
  std::optional<mojom::PanelState> pending_panel_state_;
  ClientState client_state_;
  bool drag_resize_enabled_ = false;

  Metrics metrics_;

  std::unique_ptr<GlicWebContentsManager> contents_;
  base::CallbackListSubscription contents_changed_subscription_;
  base::CallbackListSubscription native_loading_changed_subscription_;
  bool is_showing_native_loading_ = false;
  bool login_page_committed_ = false;
  raw_ptr<GlicPageHandler> page_handler_ = nullptr;

  raw_ptr<GlicSharingManagerProvider> sharing_manager_provider_;

  mojom::MicrophoneStatus microphone_status_ =
      mojom::MicrophoneStatus::kUnknown;
  std::optional<content::Visibility> visibility_override_;
  content::Visibility web_contents_visibility_ = content::Visibility::HIDDEN;
  base::WeakPtrFactory<Host> weak_ptr_factory_{this};
};

// A Host::Delegate which does nothing. For chrome://glic tabs or inactive
// embedders.
class EmptyEmbedderDelegate : public Host::EmbedderDelegate {
 public:
  ~EmptyEmbedderDelegate() override = default;
  void Resize(const gfx::Size& size,
              base::TimeDelta duration,
              base::OnceClosure callback) override;
  void SetDragResizeEnabled(bool enabled) override {}
  void Attach() override {}
  void Detach() override {}
  void ClosePanel() override {}
  void SetMinimumWidgetSize(const gfx::Size& size) override {}
  bool IsShowing() const override;
  void SwitchConversation(
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback) override;
  void OnMicrophoneStatusChanged(mojom::MicrophoneStatus status) override {}

 private:
  mojom::PanelState panel_state_ =
      mojom::PanelState(mojom::PanelStateKind::kDetached, std::nullopt);
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_HOST_H_
