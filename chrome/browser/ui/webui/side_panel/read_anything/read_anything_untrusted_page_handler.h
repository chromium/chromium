// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_UNTRUSTED_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_UNTRUSTED_PAGE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/safe_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_lifecycle_observer.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_translate_observer.h"
#include "chrome/common/read_anything/distillation_evaluator.mojom.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "components/translate/core/browser/translate_client.h"
#include "components/web_distiller/core/task_tracker.h"
#include "content/public/browser/tts_controller.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "pdf/buildflags.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_action_handler_registry.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_updates_and_events.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/public/cpp/session/session_observer.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/chrome_os_extension_wrapper.h"
#include "chromeos/ash/components/language_packs/language_pack_manager.h"
using ash::language_packs::PackResult;
#else
#include "extensions/browser/extension_registry_observer.h"
#endif

using read_anything::mojom::ReadAnythingOpenTrigger;

namespace content {
class NavigationHandle;
class ScopedAccessibilityMode;
}

namespace ui {
class AXNode;
}

class ReadAnythingIphController;
class ReadAnythingUntrustedPageHandler;

// LINT.IfChange(EngineInstallationState)
// Installation state of the TTS engine extension
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class EngineInstallationState {
  kEnabled = 0,
  kDisabled = 1,
  kTerminated = 2,
  kBlocked = 3,
  kReady = 4,
  kInstalling = 5,
  kUnknown = 6,
  kMaxValue = kUnknown,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingExtensionInstallationState)

// LINT.IfChange(ReadAnythingDistillationScheme)
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ReadAnythingDistillationScheme {
  kHttpOrHttps = 0,
  kFile = 1,
  kInternal = 2,
  kAbout = 3,
  kData = 4,
  kExtension = 5,
  kBlob = 6,
  kOther = 7,
  kMaxValue = kOther,
};

// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingDistillationScheme)

// LINT.IfChange(ReadAnythingRendererRequestResult)
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ReadAnythingRendererRequestResult {
  kAllowed = 0,
  kNotObservedTree = 1,
  kDisallowedActionOnPageType = 2,
  kDisallowedActionOnNode = 3,
  kMaxValue = kDisallowedActionOnNode,
};

// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingRendererRequestResult)

enum class ListenToThisPagePlaybackMetricState {
  kInactive = 0,
  kWaitingForAudioStart,
  kWaitingForSustainedPlayback,
};

///////////////////////////////////////////////////////////////////////////////
// ReadAnythingWebContentsObserver
//
//  This class allows the ReadAnythingUntrustedPageHandler to observe multiple
//  web contents at once.
//
class ReadAnythingWebContentsObserver : public content::WebContentsObserver {
 public:
  ReadAnythingWebContentsObserver(
      base::SafeRef<ReadAnythingUntrustedPageHandler> page_handler,
      content::WebContents* web_contents,
      ui::AXMode accessibility_mode);
  ReadAnythingWebContentsObserver(const ReadAnythingWebContentsObserver&) =
      delete;
  ReadAnythingWebContentsObserver& operator=(
      const ReadAnythingWebContentsObserver&) = delete;
  ~ReadAnythingWebContentsObserver() override;

  // content::WebContentsObserver:
  void AccessibilityEventReceived(
      const ui::AXUpdatesAndEvents& details) override;
  void PrimaryPageChanged(content::Page& page) override;
  void WebContentsDestroyed() override;
  void DidStopLoading() override;
  void DidUpdateAudioMutingState(bool muted) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;

  // base::SafeRef used since the lifetime of ReadAnythingWebContentsObserver is
  // completely contained by page_handler_. See
  // ReadAnythingUntrustedPageHandler's destructor.
  base::SafeRef<ReadAnythingUntrustedPageHandler> page_handler_;

 private:
  // Enables the kReadAnythingAXMode accessibility mode flags for the
  // WebContents.
  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;
};

///////////////////////////////////////////////////////////////////////////////
// ReadAnythingUntrustedPageHandler
//
//  A handler of the Read Anything app
//  (chrome/browser/resources/side_panel/read_anything/app/app.ts).
//  This class is created and owned by ReadAnythingUntrustedUI and has the same
//  lifetime as the Side Panel view.
//
class ReadAnythingUntrustedPageHandler :
#if BUILDFLAG(IS_CHROMEOS)
    public ash::SessionObserver,
#else
    public content::UpdateLanguageStatusDelegate,
    public extensions::ExtensionRegistryObserver,
#endif
    public ui::AXActionHandlerObserver,
    public read_anything::mojom::UntrustedPageHandler,
    public ReadAnythingLifecycleObserver,
    public PinnedToolbarActionsModel::Observer {

 public:
  ReadAnythingUntrustedPageHandler(
      mojo::PendingRemote<read_anything::mojom::UntrustedPage> page,
      mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandler>
          receiver,
      content::WebUI* web_ui,
      bool use_screen_ai_service
#if BUILDFLAG(IS_CHROMEOS)
      ,
      std::unique_ptr<ChromeOsExtensionWrapper> extension_wrapper =
          std::make_unique<ChromeOsExtensionWrapper>()
#endif
  );
  ReadAnythingUntrustedPageHandler(const ReadAnythingUntrustedPageHandler&) =
      delete;
  ReadAnythingUntrustedPageHandler& operator=(
      const ReadAnythingUntrustedPageHandler&) = delete;
  ~ReadAnythingUntrustedPageHandler() override;

  const std::optional<std::string>& readability_title() const {
    return readability_title_;
  }
  const std::optional<std::string>& readability_content() const {
    return readability_content_;
  }

  base::TimeTicks readability_distillation_tree_change_start_time() const {
    return readability_distillation_tree_change_start_time_;
  }

  bool ack_timed_out_for_testing() const { return ack_timed_out_for_testing_; }

  static const int kMaxNodesForDistillationQualityEvaluation = 5000;
  static constexpr base::TimeDelta kReadingModeHiddenAckTimeout =
      base::Seconds(2);

  // The maximum amount of time for Read Aloud to start playing audio to
  // consider a successful playback from the "Listen to this page" entry point.
  static constexpr base::TimeDelta kListenToThisPagePlaybackStartupTimeout =
      base::Seconds(5);
  // The minimum amount of time that Read Aloud must play audio to consider a
  // successful playback from the "Listen to this page" entry point.
  static constexpr base::TimeDelta kListenToThisPagePlaybackSustainedDuration =
      base::Seconds(2);

  void AccessibilityEventReceived(const ui::AXUpdatesAndEvents& details);
  void PrimaryPageChanged();
  void DidStopLoading();
  void DidUpdateAudioMutingState(bool muted);
  void WebContentsDestroyed();
  void DidFinishNavigation(content::NavigationHandle* navigation_handle);
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host);
  void OnActiveAXTreeIDChanged();
  // Sends the PDF content frame's tree if it now exists. Returns whether the
  // frame has been found.
  bool CheckForPdfContentFrame();

  // read_anything::mojom::UntrustedPageHandler:
  void OnVoiceChange(const std::string& voice,
                     const std::string& lang) override;
  void OnLanguagePrefChange(const std::string& lang, bool enabled) override;
  void OnReadAloudAudioStateChange(bool playing) override;
  void OnAiPlaybackStateChanged(bool enabled) override;
  void OnAiPlaybackFeedback(
      read_anything::mojom::AiPlaybackFeedbackPtr feedback) override;
  void OnSpeechRateChange(double rate) override;
  void OnImageDataRequested(const ui::AXTreeID& target_tree_id,
                            ui::AXNodeID target_node_id) override;
  void OnLineSpaceChange(
      read_anything::mojom::LineSpacing line_spacing) override;
  void OnLetterSpaceChange(
      read_anything::mojom::LetterSpacing letter_spacing) override;
  void OnFontChange(const std::string& font) override;
  void OnFontSizeChange(double font_size) override;
  void OnLinksEnabledChanged(bool enabled) override;
  void OnTranslationRequested() override;
  void OnSendFeedback() override;
  void OnImagesEnabledChanged(bool enabled) override;
  void OnColorChange(read_anything::mojom::Colors color) override;
  void OnHighlightGranularityChanged(
      read_anything::mojom::HighlightGranularity granularity) override;
  void OnLineFocusChanged(
      read_anything::mojom::LineFocus current_line_focus,
      read_anything::mojom::LineFocus last_non_disabled_line_focus) override;
  void GetVoicePackInfo(const std::string& language) override;
  void InstallVoicePack(const std::string& language) override;
  void UninstallVoice(const std::string& language) override;
  void OnDistillationStatus(read_anything::mojom::DistillationStatus status,
                            int word_count) override;
  void AckReadingModeHidden() override;
  void TogglePinState() override;
  void SendPinStateRequest() override;
  bool immersive_read_anything_pin_state() {
    return immersive_read_anything_pin_state_;
  }
  void OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState new_state) override;
  void OnSpeechEngineStalled() override;
  void RequestReadabilityDistillation(
      read_anything::mojom::ReadabilityDistillationReason reason,
      RequestReadabilityDistillationCallback callback) override;

  // PinnedToolbarModel::Observer
  void OnActionsChanged() override;

  // Checks toolbar pin status to assess whether or not to update the pin status
  // of read anything immersive
  void MaybeUpdateImmersivePinStatus();

  // ReadAnythingLifecycleObserver:
  void OnDestroyed() override;
  void Activate(
      bool active,
      ReadAnythingOpenTrigger open_trigger,
      std::optional<base::TimeDelta> completed_session_duration) override;
  void OnPresentationTransitioned(
      ReadAnythingOpenTrigger open_trigger) override;

  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);

  // Logs the extension installation state. Intended to get more information
  // on system voice usage.
  void LogExtensionState() override;

#if BUILDFLAG(IS_CHROMEOS)
  // ash::SessionObserver
  void OnLockStateChanged(bool locked) override;
#endif

  void RecordListenToThisPagePlaybackMetricForTesting(bool successful_playback);

  bool IsAllowedLinkNodeForTesting(const ui::AXTreeID& tree_id,
                                   ui::AXNodeID node_id) const {
    return IsAllowedLinkNode(tree_id, node_id);
  }

 protected:
  void OnImageDataDownloaded(const ui::AXTreeID& target_tree_id,
                             ui::AXNodeID,
                             int id,
                             int http_status_code,
                             const GURL& image_url,
                             const std::vector<SkBitmap>& bitmaps,
                             const std::vector<gfx::Size>& sizes);
#if BUILDFLAG(ENABLE_PDF)
  void OnPdfImageDataReceived(const ui::AXTreeID& target_tree_id,
                              ui::AXNodeID node_id,
                              const SkBitmap& bitmap);
#endif  // BUILDFLAG(ENABLE_PDF)

 private:
#if !BUILDFLAG(IS_CHROMEOS)
  // content::UpdateLanguageStatusDelegate:
  void OnUpdateLanguageStatus(content::BrowserContext* browser_context,
                              const std::string& lang,
                              content::LanguageInstallStatus install_status,
                              const std::string& error) override;
  // extensions::ExtensionRegistryObserver implementation.

  // OnExtensionReady is called even if the TTS engine was previously installed,
  // which read anything needs to know about to access the new voices.
  void OnExtensionReady(content::BrowserContext* browser_context,
                        const extensions::Extension* extension) override;
#else
  enum LanguageRequestType {
    kInstall,
    kInfo,
  };

  struct LanguageRequest {
    std::string language;
    LanguageRequestType type;
  };

  void SendOrQueueLanguageRequest(LanguageRequest request);
  void SendNextLanguageRequest();
  void OnInstallPackResponse(const PackResult& pack_result);
#endif
  // Callback for when the tab's web contents are discarded.
  void OnTabDiscarded(tabs::TabInterface* tab,
                      content::WebContents* old_contents,
                      content::WebContents* new_contents);

  // Returns whether `tree_id` belongs to a frame whose accessibility data may
  // be sent to, and whose nodes may be acted on by, the Reading Mode page.
  // Allowed frames are:
  //  - the primary main frame of the observed tab;
  //  - subframes of the primary page that are same-origin with the main frame
  //    (not when the main frame's origin is opaque or file://);
  //  - the direct https://www.google.com child of chrome://whats-new;
  //  - for full-page PDFs, the PDF extension host and PDF content frame.
  bool IsObservingTree(const ui::AXTreeID& tree_id) const;

  // Used to verify if an incoming action request (e.g. clicking a link or
  // downloading an image) is allowed on the current tree. Actions are allowed
  // if the page is HTTP/HTTPS or a PDF.
  bool AreActionsAllowedInTree(const ui::AXTreeID& tree_id) const;

  // Returns whether a renderer request (e.g. a link click or image download)
  // targeting `tree_id` may be acted on, i.e. the tree is observed, actions
  // are allowed in it, and `is_allowed_node` is true. Records the result to
  // `histogram_name`. `request_name` describes the request in logs.
  bool CheckAndRecordRendererRequestAllowed(const ui::AXTreeID& tree_id,
                                            std::string_view histogram_name,
                                            std::string_view request_name,
                                            bool is_allowed_node = true) const;

  // Applies `details` to the copy of its tree in `observed_trees_`, so node
  // actions only act on nodes that currently match the expected type.
  void UpdateObservedTree(const ui::AXUpdatesAndEvents& details);
  // Returns `node_id` in the copy of `tree_id` in `observed_trees_`, or null if
  // either is unknown.
  const ui::AXNode* GetObservedNode(const ui::AXTreeID& tree_id,
                                    ui::AXNodeID node_id) const;
  bool IsAllowedLinkNode(const ui::AXTreeID& tree_id,
                         ui::AXNodeID node_id) const;
  bool IsAllowedImageNode(const ui::AXTreeID& tree_id,
                          ui::AXNodeID node_id) const;

  // ui::AXActionHandlerObserver:
  void TreeRemoved(ui::AXTreeID ax_tree_id) override;

  // read_anything::mojom::UntrustedPageHandler:
  void GetDependencyParserModel(
      GetDependencyParserModelCallback callback) override;
  void OnCopy() override;
  void OnLinkClicked(const ui::AXTreeID& target_tree_id,
                     ui::AXNodeID target_node_id) override;
  void ScrollToTargetNode(const ui::AXTreeID& target_tree_id,
                          ui::AXNodeID target_node_id) override;
  void CloseUI() override;
  void TogglePresentation() override;
  void OnSelectionChange(const ui::AXTreeID& target_tree_id,
                         ui::AXNodeID anchor_node_id,
                         int anchor_offset,
                         ui::AXNodeID focus_node_id,
                         int focus_offset,
                         OnSelectionChangeCallback callback) override;
  void OnCollapseSelection(OnCollapseSelectionCallback callback) override;

  void SetDefaultLanguageCode(const std::string& code);

  // Sends the language code of the new page, or the default if a language can't
  // be determined.
  void SetLanguageCode(const std::string& code);

  // Sends whether the tab is currently translated to the page.
  void SendTranslationState(bool is_translated);

  // Triggers the tab's pending PDF translation, if any. A PDF translation
  // requested while Reading Mode was closed stays pending on the tab's
  // ContentTranslateDriver until Reading Mode has distilled the PDF's content,
  // so that the translation applies to the content it displays. It stays
  // pending until it's triggered, Reading Mode is closed, or the page changes.
  void MaybeTriggerPendingPdfTranslation();

  // Tells the page that a translation of the tab failed. Only sent when
  // translate::kEnableTranslatePdf is enabled.
  void SendTranslationFailed();

  void SetUpPdfObserver();
  void CheckIfActiveAXTreeChangedToPdf();

  ReadAnythingController* GetReadAnythingController();

  // Called when reading_mode_hidden_ack_timer_ times out without hearing back
  // from the page_.
  void OnReadingModeHiddenAckTimeout();

  // Starts waiting for Read Aloud to play if Reading Mode was opened from the
  // "Listen to this page" context menu.
  void MaybeStartListenToThisPagePlaybackTimer(
      ReadAnythingOpenTrigger open_trigger);

  void OnGetVoicePackInfo(read_anything::mojom::VoicePackInfoPtr info);

  // Logs the current visual settings values.
  void LogTextStyle();

  void LogDistillationQualityMetrics(
      const reading_mode::mojom::DistillationMetricsPtr& metrics);

  // Restores settings from preferences.
  void RestoreSettingsFromPrefs();

  // Returns false if the target tree has no action handler.
  bool PerformActionInTargetTree(const ui::AXActionData& data);

  bool AreInnerContentsPdfContent(
      std::vector<content::WebContents*> inner_contents);
  bool IsGoogleDocs(const GURL& url) const;

  content::WebContents* GetWebContents() const;

  bool HasTransientUserActivation() const;

  // Consumes transient user activation on the WebUI frame, returning whether
  // activation was active (prevents replaying silent actions on one click).
  [[nodiscard]] bool ConsumeTransientUserActivation();

  void OnScreenAIServiceInitialized(bool successful);

  // Called to notify this instance that the dependency parser loader
  // is available for model requests or is invalidating existing requests
  // specified by "is_available". The "callback" will be either forwarded to a
  // request to get the actual model file or will be run with an empty file if
  // the dependency parser loader is rejecting requests because the pending
  // model request queue is already full (100 requests maximum).
  void OnDependencyParserModelFileAvailabilityChanged(
      GetDependencyParserModelCallback callback,
      bool is_available);

  // Called if IsReadAnythingWithReadabilityEnabled is enabled. Triggers
  // Readability distillation for the current page if eligible. Returns true if
  // distillation was successfully started.
  bool MaybeStartReadabilityDistillation(content::WebContents* contents);

  // Resets the state of the current readability distillation: resolves an
  // outstanding RequestReadabilityDistillation callback with kCancelled and
  // empty strings, cancels the in-flight Readability distillation, if any, and
  // clears the cached article and its timing state.
  void ResetReadabilityState();

  // Called if IsReadAnythingWithReadabilityEnabled is enabled. Records
  // the current url scheme in ReadAnything.DistillationScheme.
  void RecordDistillationSchemeHistogram(const GURL& url) const;

  // Called by the ReadabilityDistillerDelegate with the result of a
  // Readability distillation.
  void ProcessDistilledArticle(
      const web_distiller::DistilledArticleProto* article_proto);

  // Tells the page that Readability distillation produced no content, so it
  // can update from showing loading to showing no content. No-op when
  // IsReadAnythingDistillerRefactorEnabled is enabled.
  void MaybeSendEmptyReadabilityContent();

  void EvaluateDistillationQuality(const std::string& distilled_html);
  void OnQualityMetricsEvaluated(
      base::expected<reading_mode::mojom::DistillationMetricsPtr,
                     reading_mode::mojom::EvaluationStatus> result);
  void OnAXTreeSnapshotReceived(const std::string& distilled_html,
                                ui::AXTreeUpdate& snapshot);

  // Updates the playback state for "Listen to this page" and starts/stops the
  // timer for recording the Listen to this page playback metric.
  void UpdateForListenToThisPage(bool& playing);

  void RecordListenToThisPagePlaybackMetric(bool successful_playback);

  // The Reading Mode controller for both immersive and side-panel reading mode.
  raw_ptr<ReadAnythingController> read_anything_controller_;
  const raw_ptr<Profile> profile_;
  const raw_ptr<content::WebUI> web_ui_;
  raw_ptr<tabs::TabInterface> tab_;

  // Shows and closes Reading Mode's IPH.
  std::unique_ptr<ReadAnythingIphController> iph_controller_;

  std::unique_ptr<ReadAnythingWebContentsObserver> main_observer_;

  // This observer is used when the current page is a pdf. It observes a child
  // (iframe) of the main web contents since that is where the pdf contents is
  // contained.
  std::unique_ptr<ReadAnythingWebContentsObserver> pdf_observer_;

  // Private implementation for web_distiller::ViewRequestDelegate, not part of
  // the public API.
  class ReadabilityDistillerDelegate;
  std::unique_ptr<ReadabilityDistillerDelegate> distiller_delegate_;

  mojo::Receiver<read_anything::mojom::UntrustedPageHandler> receiver_;
  const mojo::Remote<read_anything::mojom::UntrustedPage> page_;

  // The trigger used the last time Reading Mode was shown. Intentionally not
  // reset when Reading Mode is hidden, so that a distillation result arriving
  // after the UI is closed is still attributed to the right entry point.
  // OnDistillationStatus() resets it to kUnknown after logging the omnibox
  // distillation metrics, so they are only recorded once per omnibox open.
  ReadAnythingOpenTrigger last_open_trigger_ =
      ReadAnythingOpenTrigger::kUnknown;

  // Whether the tab is going to detach soon.
  bool tab_will_detach_ = false;

  // The current language being used in the app.
  std::string current_language_code_ = "en-US";
  // The translation state last sent to the page, or nullopt if none has been
  // sent yet.
  std::optional<bool> last_sent_is_translated_;
  const bool use_screen_ai_service_;

#if BUILDFLAG(IS_CHROMEOS)
  // The ChromeOS language pack manager can't handle more than one language
  // request at a time. When we receive requests from the page, queue them up
  // here and only request the next one when we receive the callback for the
  // previous one.
  std::deque<LanguageRequest> queued_language_requests_;
  bool has_pending_language_request_ = false;
  std::unique_ptr<ChromeOsExtensionWrapper> extension_wrapper_;
#endif

  // Observes the AXActionHandlerRegistry for AXTree removals.
  base::ScopedObservation<ui::AXActionHandlerRegistry,
                          ui::AXActionHandlerObserver>
      ax_action_handler_observer_{this};

  // Whether the currently distilled page is recognized as a pdf and the pdf
  // frame has loaded. This allows the page handler to trigger distillation if
  // the page would now be recognized as a pdf after it finishes loading.
  bool is_pdf_with_frame_ = false;

  // IDs of trees whose data has been sent to `page_`, either through
  // AccessibilityEventReceived or OnActiveAXTreeIDChanged. Used to forward
  // only removals of those trees, because AXActionHandlerRegistry reports tree
  // removals for every tree in the browser.
  base::flat_set<ui::AXTreeID> forwarded_tree_ids_;

  // Copies of forwarded accessibility trees, used to check that link clicks
  // and image data requests target a current link or image node. A tree is
  // dropped when it is removed or an update fails to apply.
  base::flat_map<ui::AXTreeID, std::unique_ptr<ui::AXTree>> observed_trees_;

  // Subscription for tab discard events.
  base::CallbackListSubscription tab_discard_subscription_;
  base::CallbackListSubscription tab_detach_subscription_;

  // This manages the life cycle of the pinned toolbar observer. We observe
  // the pinned toolbar to ensure capture user pin changes in the toolbar ui.
  base::ScopedObservation<PinnedToolbarActionsModel,
                          PinnedToolbarActionsModel::Observer>
      pinned_toolbar_actions_observation_{this};
  bool immersive_read_anything_pin_state_ = false;

  // We keep a pointer to the pinned_toolbar to propagate changes to the pin
  // status onto the toolbar.
  raw_ptr<PinnedToolbarActionsModel> pinned_toolbar_;

  base::ScopedClosureRunner audible_closure_;

  // Observes the page's language and translation state.
  ReadAnythingTranslateObserver translate_observer_;

  // Timer used for checking for pdf contents after the page has loaded.
  // Otherwise, it may incorrectly return that the page is not a pdf if
  // reading mode checks if a page is a pdf immediately after loading.
  base::OneShotTimer timer_;
  // Timer for checking that the page_ is still responsive after reading mode
  // is hidden.
  base::OneShotTimer reading_mode_hidden_ack_timer_;
  bool ack_timed_out_for_testing_ = false;

  // Timer for tracking "Listen to this page" startup and sustained playback.
  base::OneShotTimer listen_to_this_page_playback_timer_;
  ListenToThisPagePlaybackMetricState listen_to_this_page_playback_state_ =
      ListenToThisPagePlaybackMetricState::kInactive;

  // Holds Readability distillation results.
  std::optional<std::string> readability_title_;
  std::optional<std::string> readability_content_;

  // Tracks the start time of a readability distillation triggered by an active
  // accessibility tree ID change. This is used to measure readability
  // distillation latency from a tree change event. It is preserved across a
  // renderer request with reason kTreeChanged and cleared for kRedistill
  // (e.g. SPA) requests.
  base::TimeTicks readability_distillation_tree_change_start_time_;

  mojo::Remote<reading_mode::mojom::DistillationEvaluator>
      distillation_evaluator_;

  read_anything::mojom::ReadAnythingDistillationState distillation_state_ =
      read_anything::mojom::ReadAnythingDistillationState::kUndefined;

  // Stores the active callback for a RequestReadabilityDistillation request.
  // Always wrapped with mojo::WrapCallbackWithDefaultInvokeIfNotRun to ensure
  // automatic default invocation on overwrite, early return, or destruction.
  RequestReadabilityDistillationCallback readability_callback_;

  base::WeakPtrFactory<ReadAnythingUntrustedPageHandler> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_UNTRUSTED_PAGE_HANDLER_H_
