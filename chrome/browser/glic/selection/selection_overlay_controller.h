// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SELECTION_SELECTION_OVERLAY_CONTROLLER_H_
#define CHROME_BROWSER_GLIC_SELECTION_SELECTION_OVERLAY_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "chrome/browser/glic/host/context/glic_page_context_fetcher.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/selection/selection_overlay.mojom.h"
#include "chrome/browser/glic/selection/selection_overlay_prewarmer.h"
#include "chrome/browser/selection/area_of_interest.h"
#include "chrome/browser/selection/feedback_zip_builder.h"
#include "chrome/browser/selection/metrics_logger.h"
#include "chrome/browser/selection/mojom/action.mojom-forward.h"
#include "chrome/browser/selection/page_context.h"
#include "chrome/browser/selection/prompt_endpoint.h"
#include "chrome/browser/selection/suggestion_service.h"
#include "chrome/browser/ui/lens/overlay_base_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/generic_pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/rect.h"

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "base/scoped_observation.h"
#include "components/enterprise/data_controls/core/browser/rules_service_base.h"
#endif

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace views {
class WebView;
}

class BrowserWindowInterface;

namespace dictation {
enum class DictationStreamEndTrigger;
class SessionController;
enum class SessionState;
}  // namespace dictation

namespace optimization_guide {
enum class PageContextEligibilityStatus;
}  // namespace optimization_guide

namespace glic {

class FocusedTabData;
class GlicSharingManagerInternal;

class SelectionOverlayController
    : public OverlayBaseController,
      public selection::SelectionOverlayPageHandler,
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
      public data_controls::RulesServiceBase::Observer,
#endif
      public TabStripModelObserver {
 public:
  enum class CloseReason {
    kOther,
    kCloseButton,
    kEscapeKeyPress,
    kBackgroundClick,
    kToolbarButton,
  };

  SelectionOverlayController(tabs::TabInterface* tab,
                             PrefService* pref_service);
  ~SelectionOverlayController() override;

  DECLARE_USER_DATA(SelectionOverlayController);

  // A simple utility that gets the SelectionOverlayController TabFeature
  // set by the embedding tab of a overlay WebUI hosted in
  // `overlay_web_contents`. May return nullptr if no SelectionOverlayController
  // TabFeature is associated with `overlay_web_contents`.
  static SelectionOverlayController* FromOverlayWebContents(
      content::WebContents* overlay_web_contents);

  // A simple utility that gets the SelectionOverlayController TabFeature
  // set by the instances of WebContents associated with a tab. May return
  // nullptr if no SelectionOverlayController TabFeature is associated with
  // `tab_web_contents`.
  static SelectionOverlayController* FromTabWebContents(
      content::WebContents* tab_web_contents);

  // Returns the main frame of the overlay WebUI, or null if there's no
  // overlay WebUI.
  content::RenderFrameHost* GetOverlayMainFrame() const;

  size_t GetSelectedRegionCount() const {
    return session_->selected_regions.size();
  }
  std::vector<int> GetPolylineCounts() const;

  // This method is used to set up communication between this instance and the
  // overlay WebUI. This is called by the WebUIController when the WebUI is
  // executing javascript and ready to bind.
  void BindOverlay(
      mojo::PendingReceiver<selection::SelectionOverlayPageHandler> receiver,
      mojo::PendingRemote<selection::SelectionOverlayPage> page);

  static void CaptureRegion(
      tabs::TabInterface* tab,
      GlicSharingManagerInternal& sharing_manager,
      mojo::PendingRemote<mojom::CaptureRegionObserver> observer,
      mojom::TabContextOptionsPtr options,
      bool capture_region_handoff = false);

  // Returns whether a new overlay session can start on the current tab,
  // applying to every entry point.
  bool CanStartSession();

  // Returns whether `tab`'s page is eligible, enterprise screenshot protection
  // allows it, and no actor task acts on it.
  static bool IsTabEligibleForSession(tabs::TabInterface& tab);

  void Show(mojom::TabContextOptionsPtr options,
            ::selection::EntryPoint entry_point);
  // Shows the overlay with a region pre-selected around `selection_bounds`,
  // which is in screen coordinates.
  void ShowWithSelection(content::RenderFrameHost* selected_frame,
                         const gfx::Rect& selection_bounds,
                         selection::InteractionOptionsPtr interaction_options,
                         ::selection::EntryPoint entry_point);
  // Shows the overlay, pre-selecting the tab's current text selection if any.
  void ShowAndPreselectText(::selection::EntryPoint entry_point);
  void Close(CloseReason reason = CloseReason::kOther);
  // Invokes the prompt endpoint identified by `endpoint_id` from a suggestion
  // with `prompt` and any eligible selected regions, closing the overlay if
  // required by the endpoint. When `prompt` is empty, invokes the endpoint
  // without auto-submitting a prompt.
  void InvokeFromSuggestion(std::string prompt,
                            ::selection::mojom::PromptEndpointId endpoint_id);

  base::WeakPtr<SelectionOverlayController> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  // Starts loading the overlay WebUI while idle, so a following
  // `ShowWithSelection()` with the same options can show it without waiting
  // for the WebUI to boot.
  void MaybePrewarmOverlay(
      selection::InteractionOptionsPtr interaction_options);
  void CancelPrewarm();
  selection::InteractionOptionsPtr GetPrewarmInteractionOptions() const;
  bool CanBindOverlay(content::WebContents* overlay_contents);
  // Whether `overlay_contents` is the prewarmed overlay's, whose page handler
  // is bound once a session adopts it.
  bool IsPrewarmedOverlay(content::WebContents* overlay_contents) const;

  using OverlayClosedCallback = base::OnceCallback<void(CloseReason)>;
  base::CallbackListSubscription RegisterOverlayClosedCallback(
      OverlayClosedCallback callback);

  // `selection::SelectionOverlayPageHandler`:
  void DeleteRegion(const base::UnguessableToken& id,
                    bool is_using_keyboard) override;

  using SuggestedActionsCallback = base::RepeatingCallback<void(
      const std::vector<selection::SuggestedActionPtr>&)>;
  void GetSuggestedActionsForTesting(SuggestedActionsCallback callback);
  bool HasPageContextForTesting() const {
    return session_->tab_context && !session_->redacted_screenshot.empty();
  }
  void RegisterPromptEndpoint(
      std::unique_ptr<::selection::PromptEndpoint> endpoint);
  void SetPromptEndpointsForTesting(
      std::vector<std::unique_ptr<::selection::PromptEndpoint>> endpoints);
  std::vector<selection::PromptEndpointInfoPtr>
  GetAvailablePromptEndpointInfosForTesting() const {
    return GetAvailablePromptEndpointInfos();
  }
  std::optional<::selection::mojom::PromptEndpointId>
  GetActivePromptEndpointIdForTesting() const {
    return session_->active_endpoint_id;
  }
  std::optional<base::UnguessableToken> GetActiveRegionIdForTesting() const {
    return session_->active_region_id;
  }
  bool IsVoiceInputActiveForTesting() const;
  dictation::SessionController* GetVoiceInputSessionForTesting() const;

 private:
  class ActiveVoiceSession;
  void WillDiscardContents(tabs::TabInterface* tab,
                           content::WebContents* old_contents,
                           content::WebContents* new_contents);
  void WillDetach(tabs::TabInterface* tab,
                  tabs::TabInterface::DetachReason reason);
  void WillDeactivate(tabs::TabInterface* tab);
  void TabDeactivated(tabs::TabInterface* tab);
  void OnFocusedTabChanged(const FocusedTabData& tab_data);
  // This is the same event that drives `OnFocusedTabChanged()`, but it also
  // fires when no Glic instance is active.
  void OnActiveTabChanged(BrowserWindowInterface* window);
  void UpdateForTabVisibility();
  void ObserveActiveTabChanges();
  void ObserveWindowActivation();
  void OnBrowserDidBecomeInactive(BrowserWindowInterface* window);
  void ObserveDictationAvailability();
  void UpdateVoiceInputAvailability();
  bool IsVoiceInputAvailable() const;
  bool IsVoiceInputActive() const;
  void CancelVoiceInputInternal(bool notify_client,
                                dictation::DictationStreamEndTrigger trigger);
  void OnVoiceInputComplete(base::WeakPtr<ActiveVoiceSession> active_session,
                            std::u16string transcript);
  void OnVoiceSessionStateChanged(
      base::WeakPtr<ActiveVoiceSession> active_session,
      dictation::SessionState state);
  // Subscribes to the Glic side panel state for `tab_` for the length of the
  // session, and forwards changes to the overlay.
  void ObserveSidePanelState();
  // Subscribes to page context eligibility for `tab_` for the length of the
  // session. See `OnPageContextEligibilityChanged()`.
  void ObservePageContextEligibility();
  // Subscribes to enterprise DLP policy updates
  // (`DataProtectionNavigationController` screenshot updates and
  // `DataControlsRules` updates) for `tab_` for the length of the session.
  void ObserveDlpPolicyChanges();
#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
  void OnScreenshotAllowedUpdated(bool allowed);
#endif
  void OnSidePanelStateChanged(GlicSidePanelCoordinator::State state);
  // Binds the web client's end of the session. See
  // `Session::capture_region_observer`.
  void BindCaptureRegionObserver(
      mojo::PendingRemote<mojom::CaptureRegionObserver> observer);
  // Asks the panel's web client to take over a session started from the
  // page, when the panel is open: from `ShowImpl()` if it already is, from
  // `OnSidePanelStateChanged()` if it opens mid-session. The client answers
  // with `CaptureRegion()`, which calls `AdoptSession()`.
  void PostHandSessionToPanel();
  void HandSessionToPanel();
  void OnHandSessionToPanelComplete();
  void AdoptSession(mojo::PendingRemote<mojom::CaptureRegionObserver> observer);
  // What `SelectionOverlayPage::SetSidePanelOpen()` sends: the panel is
  // showing, or backgrounded and comes back with `tab_`.
  bool IsSidePanelOpen() const;
  // Called when the overlay's WebView takes focus, e.g. when the user clicks
  // on it. In a split view the overlay can be rendered over the inactive tab,
  // in which case `tab_` needs to be activated.
  void OnOverlayWebViewFocused(views::WebView* web_view);

  void InitializeOverlay();

  // `TabStripModelObserver`:
  void OnSplitTabChanged(const SplitTabChange& change) override;

  // OverlayBaseController overrides:
  std::unique_ptr<content::WebContents> TakePrewarmedOverlayWebContents()
      override;
  void CloseUI() override;
  void RequestSyncClose(DismissalSource dismissal_source) override;
  void StartScreenshotFlow() override;
  void NotifyOverlayClosing() override;
  bool IsResultsSidePanelShowing() override;
  GURL GetInitialURL() override;
  void NotifyIsOverlayShowing(bool is_showing) override;
  int GetToolResourceId() override;
  ui::ElementIdentifier GetViewContainerId() const override;
  SidePanelType GetSidePanelType() override;
  bool ShouldCloseSidePanel() override;
  bool ShouldShowPreselectionBubble() override;
  bool UseOverlayBlur() override;
  void NotifyPageNavigated() override;
  void NotifyTabForegrounded() override;
  void NotifyTabWillEnterBackground() override;
  PreselectionUIConfig GetPreselectionBubbleConfig() override;
  bool IsOverlayViewShared() const override;
  void ShowPreselectionBubble() override;
  void TabForegrounded(tabs::TabInterface* tab) override;

  // `content::WebContentsObserver`:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // `selection::SelectionOverlayPageHandler`:
  void DismissOverlay(selection::DismissOverlayReason reason) override;
  void AdjustRegion(selection::SelectedRegionPtr target,
                    bool is_using_keyboard) override;
  void ClosePreselectionBubble() override;
  void AddBackgroundBlur() override;
  void SetLiveBlur(bool enabled) override;
  void SetActivePromptEndpoint(
      ::selection::mojom::PromptEndpointId endpoint_id) override;
  void SubmitPrompt(const std::string& prompt) override;
  void StartVoiceInput(
      mojo::PendingReceiver<selection::VoiceInputSession> session_receiver,
      mojo::PendingRemote<selection::VoiceInputClient> client_remote) override;
  void GetSuggestedActions(
      mojo::PendingRemote<selection::SuggestedActionsListener> listener)
      override;
  void ExecuteSuggestedAction(
      const base::UnguessableToken& action_id,
      mojo::GenericPendingAssociatedReceiver channel) override;
  void OpenSettings() override;
  void OpenDogfoodFeedback() override;
  void NotifyOverlayRendered() override;

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  // `data_controls::RulesServiceBase::Observer`:
  void OnRulesUpdated() override;
#endif

 private:
  void OnScreenshotTaken(const SkBitmap& bitmap);
  void OnScreenshotRedacted(const SkBitmap& bitmap);
  void PageContextReady(
      base::expected<glic::mojom::GetContextResultPtr,
                     page_content_annotations::FetchPageContextErrorDetails>
          fetch_result);
  void OnPageContextEligibilityChanged(
      optimization_guide::PageContextEligibilityStatus status);

  void SetScreenshot(const SkBitmap& screenshot, SkBitmap rgb_screenshot);

  // The selected regions that fit in the redacted screenshot, in canvas
  // pixels, in the form the Glic web client takes. Needs the redacted
  // screenshot.
  CapturedRegions GetCapturedRegions() const;
  // Sends the selected regions to the overlay WebUI and to the tab's Glic
  // instance. Nothing goes out until the redacted screenshot is here, and
  // nothing goes to the panel until the page context is; until then the panel
  // send is pending and `SyncRegionsToPanelIfPending()` finishes it.
  void SyncRegions(bool should_focus_panel);
  // The panel half of `SyncRegions()`, for when only the panel is behind.
  void SyncRegionsToPanel(bool should_focus_panel);
  void SyncRegionsToPanelIfPending();
  void SendRegionsToPanel(CapturedRegions captured_regions,
                          bool should_focus_panel);

  // Whether the selected regions are only the text selection the session
  // started on.
  bool HasOnlyTextSelection() const;
  // Whether the regions go in the invoke with the overlay's prompt.
  bool ShouldSendRegionsWithPrompt() const;
  // Whether the page context and the redacted screenshot are both here.
  bool IsPageContextReady() const;
  // Lets the overlay submit prompts once it's initialized and the page context
  // is ready.
  void SendPageContextReceivedIfReady();
  // Invokes the available prompt endpoint identified by `endpoint_id` with
  // `prompt` and any eligible selected regions, closing the overlay if
  // required by the endpoint. When `prompt` is empty, invokes the endpoint
  // without auto-submitting a prompt.
  void InvokeWithPrompt(std::string prompt,
                        ::selection::mojom::PromptEndpointId endpoint_id);
  // Returns whether submitting to `endpoint_id` should close the overlay.
  bool ShouldCloseOnSubmit(
      ::selection::mojom::PromptEndpointId endpoint_id) const;
  bool IsEndpointAllowedForSession(
      ::selection::mojom::PromptEndpointId endpoint_id) const;
  ::selection::PromptEndpoint* FindAvailablePromptEndpoint(
      ::selection::mojom::PromptEndpointId endpoint_id);
  std::optional<::selection::mojom::PromptEndpointId>
  ResolveInitialPromptEndpointId();
  std::vector<selection::PromptEndpointInfoPtr>
  GetAvailablePromptEndpointInfos() const;
  void CancelPendingEndpointRequests();

  struct SelectedRegionData {
    explicit SelectedRegionData(selection::SelectedRegionPtr region);
    SelectedRegionData(SelectedRegionData&&);
    SelectedRegionData& operator=(SelectedRegionData&&);
    ~SelectedRegionData();

    selection::SelectedRegionPtr region;
    // Whether this region is still the text selection the session started on.
    // `GlicSelectionObserver` sends the text to the panel, so this region is
    // not sent as a captured region.
    bool is_text_selection = false;
    // Clears a skipped text selection from `SelectionContextSender` when this
    // region is destroyed or adjusted away from text selection.
    base::ScopedClosureRunner pre_selection;
    std::optional<std::u16string> selected_text;
    std::optional<std::u16string> text_surrounding_selection;
    bool waiting_for_surrounding_text = false;
    std::vector<std::pair<base::UnguessableToken,
                          std::unique_ptr<::selection::Suggestion>>>
        suggestions;
    // Prefix count of `suggestions` already reported via
    // `OnSuggestionPresented()`, so batched arrivals and cached re-fetches
    // notify each chip once when first shown.
    size_t presented_suggestion_count = 0;
    bool suggestions_requested = false;
    bool suggestions_complete = false;
    // The generation of the region. Incremented each time the region is
    // adjusted or re-queried for a new endpoint, and used to invalidate old
    // suggestions.
    uint64_t generation = 0;
  };

  // Builds a `PageContext` snapshot from the current session's redacted
  // screenshot, APC, metadata, and (when `include_submission_data` is true)
  // PDF data and pre-encoded viewport screenshot.
  ::selection::PageContext BuildPageContext(bool include_submission_data) const;
  // Builds an `AreaOfInterest` for `region_data` (may be null). When
  // `include_region_bounds` is true, validates and converts the region's
  // normalized bounds to pixel coordinates on the redacted screenshot.
  ::selection::AreaOfInterest BuildAreaOfInterest(
      const SelectedRegionData* region_data,
      bool include_region_bounds) const;

  // Shows a usable prewarmed overlay while the screenshot is captured, instead
  // of loading a new one once the screenshot is here. Drops it otherwise.
  void MaybeAdoptPrewarmedOverlay();
  // Binds the page handler that the adopted prewarmed page asked for. Returns
  // whether the page had already asked, i.e. it was ready.
  bool BindPendingPageHandler();
  void Reset();
  bool IsBlockedByDlpPolicy() const;
  // Clears any synced panel region context, cancels pending endpoint requests,
  // notifies the capture observer of an error, and closes the overlay. Called
  // when enterprise DLP policy starts blocking the tab during a session.
  void CloseOnDlpBlock();
  void OnTextSurroundingSelectionAvailable(
      const base::UnguessableToken& region_id,
      uint64_t generation,
      const std::u16string& content,
      uint32_t start_offset,
      uint32_t end_offset);
  void GetSuggestedActionsImpl(SuggestedActionsCallback callback);
  void CloseLensOverlayIfNeeded();
  // Callers must check `CanStartSession()` before staging any session state.
  void ShowImpl(mojom::TabContextOptionsPtr options);
  // Replaces any existing selected regions with a single region created from
  // `selection_bounds`, in screen coordinates. If `selected_frame` is live,
  // also requests the text surrounding its selection.
  void SetRegionFromBounds(content::RenderFrameHost* selected_frame,
                           const gfx::Rect& selection_bounds);
  // Pre-selects the tab's current text selection on the staged session.
  void PreselectCurrentTextSelection();
  void RequestNewSuggestions(SelectedRegionData& region_data);
  // Whether the session has what a suggestions request needs: the redacted
  // screenshot, and the page content if the server request includes it.
  bool AreSuggestionInputsReady() const;
  // Requests suggestions for the active region once its surrounding text, the
  // inputs above and a listener are all here. Called by each of them, so the
  // last one to arrive makes the request.
  void MaybeRequestSuggestions();
  void OnSuggestionsReceived(
      const base::UnguessableToken& region_id,
      uint64_t generation,
      bool complete,
      std::vector<std::unique_ptr<::selection::Suggestion>> suggestions,
      ::selection::FeedbackZipBuilder feedback_zip_builder);
  static void NotifySuggestionsPresented(SelectedRegionData& region_data);

  // Everything that belongs to one overlay session. Staged by the entry points
  // before the session starts, and replaced with a fresh one by `Reset()` when
  // it ends, so nothing carries over to the next session.
  struct Session {
    explicit Session(SelectionOverlayController* controller);
    ~Session();

    // Connections to and from the overlay WebUI. Only valid while
    // `OverlayBaseController::overlay_view_` is showing and the underlying
    // renderer is alive.
    mojo::Receiver<selection::SelectionOverlayPageHandler> receiver;
    mojo::Remote<selection::SelectionOverlayPage> page;

    // The web client's end of a session it owns (`owner == kPanel`): errors
    // go to it, and the overlay closes when the client drops it. Not bound
    // for a session the page started, until the panel takes that session
    // over. Use `owner`, not this, to tell the two apart.
    mojo::Remote<mojom::CaptureRegionObserver> capture_region_observer;

    // Who started the session. Set by the entry point; a session the panel
    // adopts after opening mid-session becomes `kPanel` (b/577143587).
    enum class Owner {
      // Started without the web client: `Show()` / `ShowWithSelection()`,
      // from the hotkey, context menu or selection chip while the side panel
      // is closed. Handing off to Glic closes the overlay.
      kDirect,
      // Started by the side panel's web client through `CaptureRegion()`, or
      // handed to it when the panel opened mid-session. The overlay stays up
      // after a hand-off, next to the panel.
      kPanel,
    };
    Owner owner = Owner::kDirect;

    bool screenshot_available = false;
    selection::InteractionOptionsPtr interaction_options =
        selection::InteractionOptions::New();
    // Whether `SyncRegions()` ran before the page context and the redacted
    // screenshot were here, and the panel still has to get the regions.
    bool panel_sync_pending = false;
    SkBitmap initial_rgb_screenshot;
    SkBitmap redacted_screenshot;
    mojom::TabContextResultPtr tab_context;
    mojom::TabContextOptionsPtr options;
    // Caches the user-selected regions and their associated suggestions. To be
    // rendered on top of `initial_rgb_screenshot`.
    base::flat_map<base::UnguessableToken, SelectedRegionData> selected_regions;
    // Whether `PostHandSessionToPanel()` has a hand-off in flight.
    bool handoff_to_panel_pending = false;
    std::optional<base::UnguessableToken> active_region_id;
    ::selection::FeedbackZipBuilder feedback_zip_builder;
    base::OneShotTimer surrounding_text_timer;
    mojo::Remote<selection::SuggestedActionsListener>
        suggested_actions_listener;
    SuggestedActionsCallback suggested_actions_callback_for_testing;
    // Subscription for `OverlayBaseController::overlay_web_view_` taking focus.
    // Scoped to the lifetime of that WebView.
    base::CallbackListSubscription overlay_web_view_focus_subscription;
    // The entry point that started this Smart Selection session.
    std::optional<::selection::EntryPoint> entry_point;
    // Records Smart Selection UMA metrics for prompt-enabled sessions.
    std::optional<::selection::MetricsLogger> metrics_logger;
    std::optional<CloseReason> close_reason;
    // Subscription to the active tab changes of the window that hosts `tab_`.
    base::CallbackListSubscription active_tab_subscription;
    // Subscription to window deactivation for the window that hosts `tab_`.
    base::CallbackListSubscription window_inactive_subscription;
    // Subscription to dictation availability changes for the profile.
    base::CallbackListSubscription dictation_availability_subscription;
    // Observes changes to Dictation onboarding completion for the profile.
    PrefChangeRegistrar dictation_onboarding_pref_registrar;
    // Active voice dictation session for the prompt box, if any.
    std::unique_ptr<ActiveVoiceSession> voice_session;
    // Subscription to the Glic side panel state for `tab_`, so the overlay
    // learns when the panel opens or closes.
    base::CallbackListSubscription side_panel_state_subscription;
    // Closes the session if the page becomes ineligible for context sharing.
    base::CallbackListSubscription eligibility_subscription;
    // True when `ShowImpl()` cleared `FocusManager::stored_focus_view_` during
    // cold screenshot capture and the overlay WebView has not taken focus yet.
    bool cleared_stored_focus = false;
    // When the inline cue click requested the overlay, not when it appeared.
    // The start of the click to overlay rendered latency; null once recorded.
    base::TimeTicks show_requested_time;
    bool prewarm_ready = false;
    // The currently active prompt endpoint ID for this session, or nullopt if
    // no endpoint is available.
    std::optional<::selection::mojom::PromptEndpointId> active_endpoint_id;
#if BUILDFLAG(ENTERPRISE_SCREENSHOT_PROTECTION)
    // Subscription to `DataProtectionNavigationController` screenshot-allowed
    // updates for the active session.
    base::CallbackListSubscription screenshot_allowed_subscription;
#endif
#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
    // Observes live `DataControlsRules` policy updates for the active session.
    base::ScopedObservation<data_controls::RulesServiceBase,
                            data_controls::RulesServiceBase::Observer>
        data_controls_rules_observation;
#endif
  };
  // Never null.
  std::unique_ptr<Session> session_ = std::make_unique<Session>(this);

  // Owned at the controller level so asynchronous endpoint completion callbacks
  // (e.g. Google Search URL creation) outlive `Session` reset on `Close()`.
  std::vector<std::unique_ptr<::selection::PromptEndpoint>> prompt_endpoints_;

  SelectionOverlayPrewarmer prewarmer_;
  // Whether the shown overlay's page has bound its handler. Unlike `session_`,
  // this survives the `Reset()` after a page disconnect, so a reloaded page
  // can't bind to a session whose screenshot callbacks were dropped.
  bool overlay_page_bound_ = false;

  base::OnceCallbackList<void(CloseReason)> overlay_closed_callbacks_;

  ui::ScopedUnownedUserData<SelectionOverlayController>
      scoped_unowned_user_data_;

  // Holds subscriptions for TabInterface callbacks.
  std::vector<base::CallbackListSubscription> tab_subscriptions_;

  // For callbacks that belong to `session_`. Invalidated by `Reset()`.
  base::WeakPtrFactory<SelectionOverlayController> session_weak_factory_{this};
  // Must be the last member.
  base::WeakPtrFactory<SelectionOverlayController> weak_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SELECTION_SELECTION_OVERLAY_CONTROLLER_H_
