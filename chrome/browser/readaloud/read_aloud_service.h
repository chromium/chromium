// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_READALOUD_READ_ALOUD_SERVICE_H_
#define CHROME_BROWSER_READALOUD_READ_ALOUD_SERVICE_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/readaloud/read_aloud_audio_broker.h"
#include "chrome/browser/readaloud/read_aloud_playback_session.h"
#include "chrome/browser/readaloud/read_aloud_voice_catalog.h"
#include "chrome/common/readaloud/read_aloud.mojom.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/web_distiller/core/task_tracker.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/memory/scoped_refptr.h"
#endif

namespace content {
class RenderFrameHost;
class WebContents;
}

namespace feedback {
#if !BUILDFLAG(IS_ANDROID)
class FeedbackData;
#endif
class FeedbackUploader;
}  // namespace feedback

class Profile;

namespace readaloud {

class OverviewGenerationBroker;
class ReadAloudServiceTest;
class SpeechSynthesisBroker;
class VoicePreviewController;

// Central lifecycle and state orchestrator for the Read Aloud feature in
// Chrome, which allows users to listen to web page content.
//
// Manages Read Aloud audio playback of distilled web page content by
// coordinating page distillation (via `WebDistillerService`), audio synthesis
// in the utility process, and UI state synchronization via `Delegate`.
//
// Instantiated per-Profile by `ReadAloudServiceFactory`. Observes the target
// `content::WebContents` during active playback, starting when the user
// requests playback (e.g., tapping "Listen to this page" or the Play button in
// the UI) until playback is `Stop()`ped or the tab is closed. It continues
// tracking the specific `WebContents` on which `Play()` was called even if the
// user switches focus to a different tab.
class ReadAloudService
    : public KeyedService,
      public web_distiller::ViewRequestDelegate,
      public read_aloud::mojom::ReadAloudPlaybackControllerClient,
      public content::WebContentsObserver {
 public:
  // Maximum plausible duration for article playback, used to reject invalid or
  // overflowing progress reports from the utility process.
  static constexpr base::TimeDelta kMaxPlaybackDuration = base::Hours(24);

  enum class PlaybackMode {
    // Unspecified playback mode.
    kUnspecified = 0,
    // Classic mode: reads the full text of the distilled article.
    kClassic = 1,
    // Overview mode: reads a summarized version of the distilled article.
    kOverview = 2,
  };

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ReadAnythingAiPlaybackFeedbackSentiment)
  enum class FeedbackType {
    // No feedback provided.
    kNone = 0,
    // Positive feedback (e.g. thumbs up).
    kPositive = 1,
    // Negative feedback (e.g. thumbs down).
    kNegative = 2,
    kMaxValue = kNegative,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingAiPlaybackFeedbackSentiment,//chrome/browser/readaloud/android/read_aloud_bridge.cc:FromJavaAiPlaybackFeedbackType)

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ReadAnythingAiPlaybackNegativeFeedbackReason)
  enum class NegativeFeedbackReason {
    kNotFactuallyCorrect = 0,
    kBadVoice = 1,
    kNotEngaging = 2,
    kOffensiveContent = 3,
    kTechnicalIssue = 4,
    kOther = 5,
    kMaxValue = kOther,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingAiPlaybackNegativeFeedbackReason,//chrome/browser/readaloud/android/read_aloud_bridge.cc:FromJavaNegativeFeedbackReason)

  using NegativeFeedbackReasons =
      base::EnumSet<NegativeFeedbackReason,
                    NegativeFeedbackReason::kNotFactuallyCorrect,
                    NegativeFeedbackReason::kMaxValue>;

  static constexpr int kMaxFeedbackReportsPerPlayback = 20;

  // Browser-side UI surface; selects the Listnr bucket and URL policy. Never
  // populate from IPC.
  enum class AiPlaybackFeedbackSurface {
    kDesktopReadingMode,
    kAndroidReadAloud,
  };

  // Outcome of overview generation and processing in ReadAloudService.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OverviewOutcome)
  enum class OverviewOutcome {
    kSuccess = 0,
    kGenerationFailed = 1,
    kContentParsingFailed = 2,
    kCancelled = 3,
    kMaxValue = kCancelled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/readaloud/enums.xml:ReadAloudOverviewOutcome)

  // Outcome of standard (Classic mode) playback preparation in
  // ReadAloudService. These values are persisted to logs. Entries should not be
  // renumbered and numeric values should never be reused.
  // LINT.IfChange(StandardPlaybackOutcome)
  enum class StandardPlaybackOutcome {
    kSuccess = 0,
    kDistillationFailed = 1,
    kEmptyContent = 2,
    kInitialSynthesisFailed = 3,
    kPlayOnReadyTimeout = 4,
    kUtilityDisconnected = 5,
    kMaxValue = kUtilityDisconnected,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/readaloud/enums.xml:ReadAloudStandardPlaybackOutcome)

  // Interface for dispatching events from the native service to the UI.
  // State changes are sent to the UI via this delegate.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Called when the article's title and publisher are available.
    virtual void OnMetadataAvailable(std::string_view title,
                                     std::string_view publisher) = 0;

    // Called periodically during playback to update progress bar and time displays.
    virtual void OnPlaybackProgressUpdated(base::TimeDelta elapsed,
                                           base::TimeDelta duration) = 0;

    // Called when playback state changes (e.g. playing, paused, buffering).
    virtual void OnPlaybackStateChanged(
        read_aloud::mojom::PlaybackState playback_state) = 0;

    // Called when the available voices catalog is provided to the UI.
    virtual void OnVoicesAvailable(base::span<const VoiceInfo> voices) = 0;

    // Called when a new word is reached, providing offsets for UI highlighting.
    virtual void OnWordHighlightUpdated(int absolute_start_index,
                                        int absolute_end_index) = 0;

    // Called to notify if word highlighting is supported for the current content.
    virtual void OnHighlightingSupported(bool supported) = 0;

    // Called when playback switches to the on-device system TTS engine.
    virtual void OnFallbackEngaged() = 0;

    // Called when an unrecoverable playback error occurs.
    virtual void OnPlaybackError(std::string_view error_message) = 0;

    // Called when the playback state of a voice preview changes in settings.
    virtual void OnVoicePreviewPlaybackStateChanged(
        std::string_view voice_id,
        read_aloud::mojom::PlaybackState playback_state) = 0;

    // Called with the result of a page readability assessment.
    virtual void OnReadabilityResult(const GURL& url, bool is_readable) = 0;

    // Called immediately before the native service is destroyed.
    virtual void OnNativeDestroyed() = 0;

    // Called when the text content is chunked into sentences by the utility
    // process.
    virtual void OnTextChunked(const std::vector<std::u16string>& chunks) = 0;
  };

  // Callback type used to inject a fake or mock ReadAloudPlaybackController receiver
  // during unit testing without friending test classes or exposing ForTesting methods.
  using PlaybackControllerBinder = base::RepeatingCallback<void(
      mojo::PendingReceiver<read_aloud::mojom::ReadAloudPlaybackController>,
      mojo::PendingRemote<
          read_aloud::mojom::ReadAloudPlaybackControllerClient>)>;

  using FeedbackUploaderGetter =
      base::RepeatingCallback<feedback::FeedbackUploader*()>;

  explicit ReadAloudService(
      Profile* profile,
      PlaybackControllerBinder controller_binder = {},
      ReadAloudAudioBroker::AudioStreamFactoryBinder factory_binder = {},
      ReadAloudPlaybackSession::MediaSessionGetter media_session_getter = {},
      FeedbackUploaderGetter feedback_uploader_getter = {});

  ReadAloudService(const ReadAloudService&) = delete;
  ReadAloudService& operator=(const ReadAloudService&) = delete;

  ~ReadAloudService() override;

  void SetDelegate(std::unique_ptr<Delegate> delegate);
  Delegate* delegate() const { return delegate_.get(); }

  // Playback control commands called by the UI (via the JNI bridge).
  // Starts or resumes audio playback.
  void Play(content::WebContents* new_web_contents);

  // Pauses the current audio playback.
  void Pause();

  // Stops audio playback and releases playback resources.
  void Stop();

  // Seeks to the word at the specified segment index and character offset
  // (e.g., tap-to-seek).
  void SeekToWord(int segment_index, int character_offset);

  // Seeks to a specific absolute time offset from the beginning of the audio.
  void Seek(base::TimeDelta absolute_time);

  // Seeks forward or backward relatively (e.g., for the +10s / -10s skip buttons).
  void SeekRelative(base::TimeDelta offset);

  // Adjusts the audio playback speed (rate multiplier).
  void SetPlaybackRate(float rate);

  // Sets the voice to be used for text-to-speech synthesis.
  void SetVoice(std::string_view voice_id);

  // Sets the target language code for text-to-speech synthesis.
  void SetLanguageCode(std::string_view language_code);

  // Plays or resumes a short audio sample of the specified voice.
  void PreviewVoice(std::string_view voice_id,
                    std::u16string_view preview_text);

  // Pauses the active voice preview playback.
  void PauseVoicePreview();

  // Stops the active voice preview playback.
  void StopVoicePreview();

  // Sets the playback mode (e.g., classic full read or summary overview).
  void SetPlaybackMode(PlaybackMode mode);
  PlaybackMode playback_mode() const { return playback_mode_; }

  // Enables or disables synchronized word highlighting in the UI.
  void SetHighlightingEnabled(bool enabled);

  // Records AI Playback feedback UMA and submits a feedback report for the
  // active Overview playback. Returns true if the report was accepted.
  // `reasons` must be empty for positive feedback. Optional `other_text` is
  // redacted and attached for negative feedback on non-Android platforms
  // (ignored on Android or if empty/invalid). Virtual for testing.
  virtual bool SendAiPlaybackFeedback(content::WebContents* web_contents,
                                      AiPlaybackFeedbackSurface surface,
                                      FeedbackType feedback_type,
                                      NegativeFeedbackReasons reasons,
                                      std::string_view other_text);

  // Initiates an asynchronous check to determine if the URL is readable.
  void CheckReadability(const GURL& url);

  // Initializes and pushes the available synthesis voices to the delegate.
  void InitVoices();

  // Methods called by ReadAloudPlaybackSession:
  void OnSessionSuspended();
  void OnSessionResumed();

  // content::WebContentsObserver:
  void WebContentsDestroyed() override;
  void PrimaryPageChanged(content::Page& page) override;
  void OnFrameAudioStateChanged(content::RenderFrameHost* rfh,
                                bool audible) override;

  // KeyedService:
  void Shutdown() override;

  // Stops any active playback session and restarts the service lifecycle for
  // the given `web_contents`, triggering page distillation and ensuring the
  // utility process is connected. Returns false if `web_contents` is null or
  // its URL is blocked (in which case HandlePlaybackError() is invoked).
  bool Initialize(content::WebContents* web_contents);

  // TODO(b/553612030): Refactor out GetViewerHandleForTesting().
  web_distiller::ViewerHandle* GetViewerHandleForTesting() const {
    return viewer_handle_.get();
  }

  // read_aloud::mojom::ReadAloudPlaybackControllerClient (called by Utility):
  void OnPlaybackStateChanged(read_aloud::mojom::PlaybackState state) override;
  void OnPlaybackProgressChanged(base::TimeDelta elapsed,
                                 base::TimeDelta duration) override;
  void OnWordBoundaryReached(uint32_t start_character_offset,
                             uint32_t end_character_offset) override;
  void OnTextChunked(const std::vector<std::u16string>& chunks) override;
  void OnLanguageDetermined(const std::string& language_code) override;
  void RequestSpeechSynthesis(
      const std::u16string& text_chunk,
      read_aloud::mojom::Speaker speaker,
      uint64_t sequence_id,
      read_aloud::mojom::ReadAloudPlaybackControllerClient::
          RequestSpeechSynthesisCallback callback) override;

 private:
  // Triggers distillation of a webpage using WebDistillerService.
  void DistillPage(content::WebContents* web_contents);

  // web_distiller::ViewRequestDelegate:
  void OnArticleReady(
      const web_distiller::DistilledArticleProto* article_proto) override;
  void OnDistillationFailed(
      web_distiller::DistillationParseResult reason) override;

  // Sends page title and publisher metadata to the UI delegate.
  void ProvideInitialMetadata();
  void EnsurePlaybackControllerConnected();
  void InitializeAudioStream();
  void OnAudioStreamCreated(
      const media::AudioParameters& params,
      mojo::PendingRemote<media::mojom::AudioOutputStream> stream_remote,
      media::mojom::ReadWriteAudioDataPipePtr data_pipe);
  void OnUtilityDisconnect();
  void ResetUtilityConnection();
  // Requests overview script generation from the distilled page texts.
  void RequestOverviewGeneration(
      const std::vector<std::string_view>& page_texts);
  // Called when the request for overview script
  // generation has completed.
  void OnOverviewGenerated(mojo_base::BigBuffer response_bytes, bool success);
  // Called when the utility process has finished
  // parsing the overview generation response.
  void OnOverviewContentSet(bool success, const std::string& title);
  // Returns true if in overview mode and overview content hasn't been set yet.
  bool IsWaitingForOverviewContent() const;
  // Returns true while overview generation or script parsing is in flight.
  bool IsOverviewGenerationInFlight() const;
  // Records `outcome` (and associated duration/time-to-cancel timing if in
  // flight) to UMA and clears overview generation timing state.
  void RecordOverviewOutcome(OverviewOutcome outcome);
  // Cancels any in-flight overview generation and records cancellation metrics.
  void MaybeRecordOverviewCancellation();
  void HandlePlaybackError(std::string_view error_message);
  void NotifyPlaybackStateChanged(read_aloud::mojom::PlaybackState state);
  void OnVoicePreviewStateChanged(std::string_view voice_id,
                                  read_aloud::mojom::PlaybackState state);
  // Stops any active voice preview and tears down preview session resources.
  void ResetVoicePreview();
  // Releases the media session, distillation and utility resources without
  // notifying the delegate.
  void ResetPlayback();
  // Records successful standard playback startup and TTFA to UMA if waiting for
  // the initial audio playback.
  void MaybeRecordStartupSuccess();
  // Records the outcome of the standard playback startup phase to UMA if
  // waiting for the initial audio playback. Clears startup tracking state.
  void MaybeRecordStartupOutcome(StandardPlaybackOutcome outcome);
  // Clears transient startup tracking state. Does not reset
  // `first_audio_emitted_` flag, which should persist across pause/resume.
  void ClearStartupTrackingState();
#if !BUILDFLAG(IS_ANDROID)
  void QueueFeedbackReport(scoped_refptr<feedback::FeedbackData> data,
                           std::string redacted_description);
#endif

  raw_ptr<Profile> profile_;
  PlaybackControllerBinder controller_binder_;
  ReadAloudPlaybackSession::MediaSessionGetter media_session_getter_;
  FeedbackUploaderGetter feedback_uploader_getter_;
  std::unique_ptr<ReadAloudAudioBroker> audio_broker_;
  std::unique_ptr<web_distiller::ViewerHandle> viewer_handle_;
  std::unique_ptr<Delegate> delegate_;
  base::TimeTicks distillation_start_time_;
  base::TimeTicks overview_generation_start_time_;
  std::string article_title_;
  std::string current_publisher_;
  // Length of the highlighter coordinate space for the current document: the
  // sum of (chunk.size() + 1) over the chunks forwarded by `OnTextChunked()`.
  // Used to bounds-check the word offsets reported by the utility process.
  size_t highlight_text_length_ = 0;

  // Connection to the Utility process Factory.
  mojo::Remote<read_aloud::mojom::ReadAloudPlaybackControllerFactory>
      player_factory_;

  // Connections to the Utility process Controller.
  mojo::Remote<read_aloud::mojom::ReadAloudPlaybackController> utility_player_;
  mojo::Receiver<read_aloud::mojom::ReadAloudPlaybackControllerClient>
      utility_observer_receiver_{this};

  std::unique_ptr<ReadAloudPlaybackSession> media_session_;
  std::unique_ptr<SpeechSynthesisBroker> speech_synthesis_broker_;
  std::unique_ptr<OverviewGenerationBroker> overview_generation_broker_;
  std::unique_ptr<VoicePreviewController> voice_preview_controller_;
  PlaybackMode playback_mode_ = PlaybackMode::kClassic;

  // True if the overview script has been generated and set
  // for the utility process.
  bool overview_script_loaded_ = false;

  // Tracks explicit user playback intent in the browser process across
  // asynchronous distillation and overview generation operations.
  bool user_requested_play_ = false;

  // Tracks startup lifecycle (from Play() trigger to first audio rendering).
  // Cleared on first audio chunk or startup error to prevent re-recording
  // across subsequent pause/resume or mid-article buffering events.
  base::TimeTicks standard_playback_start_time_;
  bool waiting_for_first_audio_ = false;
  bool first_audio_emitted_ = false;

  int ai_playback_feedback_reports_ = 0;
  base::WeakPtrFactory<ReadAloudService> weak_factory_{this};
};

}  // namespace readaloud

#endif  // CHROME_BROWSER_READALOUD_READ_ALOUD_SERVICE_H_
