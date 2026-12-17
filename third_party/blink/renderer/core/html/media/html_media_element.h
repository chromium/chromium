/*
 * Copyright (C) 2007, 2008, 2009, 2010, 2011, 2012, 2013 Apple Inc. All rights
 * reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_ELEMENT_H_

#include <limits>
#include <memory>
#include <optional>
#include <variant>

#include "base/memory/raw_ptr.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "media/mojo/mojom/media_player.mojom-blink.h"
#include "media/renderers/remote_playback_client_wrapper.h"
#include "third_party/blink/public/platform/web_audio_source_provider_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/active_script_wrappable.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_state_observer.h"
#include "third_party/blink/renderer/core/frame/frame_visibility_observer.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/media/media_controls.h"
#include "third_party/blink/renderer/core/html/track/track_base.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer.h"
#include "third_party/blink/renderer/platform/audio/audio_source_provider.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/disallow_new_wrapper.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "third_party/blink/renderer/platform/media/media_player_client.h"
#include "third_party/blink/renderer/platform/media/web_audio_source_provider_client.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_receiver_set.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote_set.h"
#include "third_party/blink/renderer/platform/network/mime/mime_type_registry.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cancellable_task.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/timer.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/webrtc_overrides/low_precision_timer.h"

namespace gfx {
class Size;
}

namespace cc {
class Layer;
}

namespace media {
enum class MediaContentType;
}  // namespace media

namespace blink {

class AudioSourceProviderClient;
class AudioTrack;
class AudioTrackList;
class AutoplayPolicy;
class ContentType;
class CueTimeline;
class Event;
class EventQueue;
class ExceptionState;
class HTMLMediaElementControlsList;
class HTMLSourceElement;
class HTMLTrackElement;
class LocalDOMWindow;
class MediaError;
class MediaSourceAttachment;
class MediaSourceHandle;
class MediaSourceTracer;
class MediaStreamDescriptor;
class RemotePlaybackClient;
class ScriptPromiseResolverBase;
class ScriptState;
class TextTrack;
class TextTrackContainer;
class TextTrackList;
class TimeRanges;
class VideoTrack;
class VideoTrackList;
class UIEvent;
class V8CanPlayTypeResult;
class V8TextTrackKind;

class CORE_EXPORT HTMLMediaElement
    : public HTMLElement,
      public Supplementable<HTMLMediaElement>,
      public ActiveScriptWrappable<HTMLMediaElement>,
      public ExecutionContextLifecycleStateObserver,
      public FrameVisibilityObserver,
      public LocalFrameView::LifecycleNotificationObserver,
      public media::mojom::blink::MediaPlayer,
      public media::RemotePlaybackClientWrapper,
      private MediaPlayerClient {
  DEFINE_WRAPPERTYPEINFO();
  USING_PRE_FINALIZER(HTMLMediaElement, Dispose);

 public:
  // Limits the range of media playback rate.
  static constexpr double kMinPlaybackRate = 0.0625;
  static constexpr double kMaxPlaybackRate = 16.0;

  enum class PlayPromiseError {
    kNotSupported,
    kPaused_PauseCalled,
    kPaused_EndOfPlayback,
    kPaused_RemovedFromDocument,
    kPaused_AutoplayAutoPause,
    kPaused_PageHidden,
    kPaused_SuspendedPlayerIdleTimeout,
    kPaused_RemotePlayStateChange,
    kPaused_PauseRequestedByUser,
    kPaused_PauseRequestedInternally,
    kPaused_FrameFrozen,
    kPaused_FrameHidden,
  };

  bool IsMediaElement() const override { return true; }

  static MIMETypeRegistry::SupportsType GetSupportsType(const ContentType&);

  static bool IsHLSURL(const KURL&);

  // Notify the HTMLMediaElement that the media controls settings have changed
  // for the given document.
  static void OnMediaControlsEnabledChange(Document*);

  // Binds |pending_receiver| and adds it to |media_player_receiver_set_|. Also
  // called from other Blink classes (e.g. PictureInPictureControllerImpl).
  void BindMediaPlayerReceiver(
      mojo::PendingAssociatedReceiver<media::mojom::blink::MediaPlayer>
          pending_receiver);

  void Trace(Visitor*) const override;

  WebMediaPlayer* GetWebMediaPlayer() const { return web_media_player_.get(); }

  // Returns true if the loaded media has a video track.
  // Note that even an audio element can have video track in cases such as
  // <audio src="video.webm">, in which case this function will return true.
  bool HasVideo() const;

  // Returns true if loaded media has an audio track.
  bool HasAudio() const;

  // Whether the media element has encrypted audio or video streams.
  bool IsEncrypted() const;

  bool SupportsSave() const;
  bool SupportsLoop() const;

  cc::Layer* CcLayer() const;

  enum DelayedActionType { kLoadMediaResource = 1 << 0 };
  void ScheduleAutomaticTextTrackSelection();

  // error state
  MediaError* error() const;

  // network state
  void SetSrc(const AtomicString&);
  const KURL& currentSrc() const { return current_src_.GetSourceIfVisible(); }

  // Return the URL to be used for downloading the media.
  const KURL& downloadURL() const {
    // If we didn't get a redirected URL from the player, then use the original.
    if (current_src_after_redirects_.IsNull() ||
        current_src_after_redirects_.IsEmpty()) {
      return currentSrc();
    }
    return current_src_after_redirects_;
  }

  using SrcObjectVariant =
      std::variant<MediaStreamDescriptor*, MediaSourceHandle*>;
  void SetSrcObjectVariant(SrcObjectVariant src_object_variant);
  SrcObjectVariant GetSrcObjectVariant() const;
  bool HasSrcObject() const {
    return src_object_stream_descriptor_ || src_object_media_source_handle_;
  }

  enum NetworkState {
    kNetworkEmpty,
    kNetworkIdle,
    kNetworkLoading,
    kNetworkNoSource
  };
  NetworkState getNetworkState() const;

  String preload() const;
  void setPreload(const AtomicString&);
  WebMediaPlayer::Preload PreloadType() const;
  String EffectivePreload() const;
  WebMediaPlayer::Preload EffectivePreloadType() const;

  // Lazy loading support.
  bool HasLazyLoadingAttribute() const;
  bool IsLazyLoadDeferred() const;
  bool IsLazyLoadResumed() const;
  void LoadDeferredMediaIfNeeded();
  void LoadDeferredTracks();

  // Returns true if the element has a src attribute, srcObject, or <source>
  // child elements that could provide media.
  bool HasMediaSources() const;

  WebTimeRanges BufferedInternal() const;
  TimeRanges* buffered() const;
  void load();
  V8CanPlayTypeResult canPlayType(const String& mime_type) const;

  // ready state
  enum ReadyState {
    kHaveNothing,
    kHaveMetadata,
    kHaveCurrentData,
    kHaveFutureData,
    kHaveEnoughData
  };
  ReadyState getReadyState() const;
  bool seeking() const;
  void SetSeeking(bool);

  // playback state
  double currentTime() const;
  void setCurrentTime(double);
  double duration() const;
  bool paused() const;
  void SetPaused(bool);
  double defaultPlaybackRate() const;
  void setDefaultPlaybackRate(double);
  double playbackRate() const;
  void setPlaybackRate(double, ExceptionState& = ASSERT_NO_EXCEPTION);
  TimeRanges* played();
  WebTimeRanges SeekableInternal() const;
  TimeRanges* seekable() const;
  bool CanSeekTo(double time) const;
  bool ended() const;
  bool Autoplay() const;
  bool Loop() const;
  void SetLoop(bool);
  ScriptPromise<IDLUndefined> playForBindings(ScriptState*);
  std::optional<DOMExceptionCode> Play();

  void pause();
  double latencyHint() const;
  void setLatencyHint(double);
  bool preservesPitch() const;
  void setPreservesPitch(bool);
  void FlingingStarted();
  void FlingingStopped();

  // statistics
  uint64_t webkitAudioDecodedByteCount() const;
  uint64_t webkitVideoDecodedByteCount() const;

  // media source extensions
  void CloseMediaSource();
  void DurationChanged(double duration, bool request_seek);

  // controls
  bool ShouldShowControls() const;
  bool ShouldShowAllControls() const;
  DOMTokenList* controlsList() const;
  HTMLMediaElementControlsList* ControlsListInternal() const;
  double volume() const;
  void setVolume(double, ExceptionState& = ASSERT_NO_EXCEPTION);
  bool muted() const;
  void setMuted(bool);
  virtual bool SupportsPictureInPicture() const { return false; }
  void SetUserWantsControlsVisible(bool visible);
  bool UserWantsControlsVisible() const;

  void TogglePlayState();

  AudioTrackList& audioTracks();
  void AudioTrackChanged(AudioTrack*, TrackBase::ChangeSource);

  VideoTrackList& videoTracks();
  void SelectedVideoTrackChanged(VideoTrack*, TrackBase::ChangeSource);

  TextTrack* addTextTrack(const V8TextTrackKind& kind,
                          const AtomicString& label,
                          const AtomicString& language,
                          ExceptionState&);

  TextTrackList* textTracks();
  CueTimeline& GetCueTimeline();

  // Implements the "forget the media element's media-resource-specific tracks"
  // algorithm in the HTML5 spec.
  void ForgetResourceSpecificTracks();

  void DidAddTrackElement(HTMLTrackElement*);
  void DidRemoveTrackElement(HTMLTrackElement*);

  void HonorUserPreferencesForAutomaticTextTrackSelection();

  // Implements the "populate the list of pending text tracks" step of the
  // resource selection algorithm. Idempotently adds non-disabled,
  // still-loading tracks to the snapshot used by TextTracksAreReady().
  void AddPendingTextTracksFromCurrentList();

  bool TextTracksAreReady() const;
  void ConfigureTextTrackDisplay();
  void UpdateTextTrackDisplay();

  double LastSeekTime() const { return last_seek_time_; }
  void TextTrackReadyStateChanged(TextTrack*);

  void TextTrackModeChanged(TextTrack*);
  void TextTrackKindChanged(TextTrack*);
  void DisableAutomaticTextTrackSelection();

  // EventTarget function.
  // Both Node (via HTMLElement) and ExecutionContextLifecycleStateObserver
  // define this method, which causes an ambiguity error at compile time. This
  // class's constructor ensures that both implementations return document, so
  // return the result of one of them here.
  using HTMLElement::GetExecutionContext;

  bool IsFullscreen() const;

  bool HasClosedCaptions() const;
  bool TextTracksVisible() const;

  static void SetTextTrackKindUserPreferenceForAllMediaElements(Document*);
  void AutomaticTrackSelectionForUpdatedUserPreference();

  // Returns the MediaControls, or null if they have not been added yet.
  // Note that this can be non-null even if there is no controls attribute.
  MediaControls* GetMediaControls() const;

  // Notifies the media element that the media controls became visible, so
  // that text track layout may be updated to avoid overlapping them.
  void MediaControlsDidBecomeVisible();
  // Notifies the media element that the media controls became hidden, so
  // that text track layout may be updated to reclaim the freed space.
  void MediaControlsDidBecomeHidden();

  void SourceWasRemoved(HTMLSourceElement*);
  void SourceWasAdded(HTMLSourceElement*);

  // ScriptWrappable functions.
  bool HasPendingActivity() const override;

  AudioSourceProviderClient* AudioSourceNode() {
    return audio_source_node_.Get();
  }
  void SetAudioSourceNode(AudioSourceProviderClient*);

  AudioSourceProvider& GetAudioSourceProvider() {
    return audio_source_provider_;
  }

  enum InvalidURLAction { kDoNothing, kComplain };
  bool IsSafeToLoadURL(const KURL&, InvalidURLAction);

  // Checks to see if current media data is CORS-same-origin.
  bool IsMediaDataCorsSameOrigin() const;

  void ScheduleEvent(Event*);

  // Returns the "effective media volume" value as specified in the HTML5 spec.
  double EffectiveMediaVolume() const;

  // Multiplier applied to the volume by the player, combining media session
  // ducking with content-visibility muting.
  double ComputeVolumeMultiplier() const;

  // Predicates also used when dispatching wrapper creation (cf.
  // [SpecialWrapFor] IDL attribute usage.)
  virtual bool IsHTMLAudioElement() const { return false; }
  virtual bool IsHTMLVideoElement() const { return false; }

  // Predicates for CSS pseudo-classes that have non-trivial conditions or that
  // aren't exposed by any other method. (Simple pseudos like :paused don't have
  // dedicated helpers.)
  bool MatchesBufferingPseudo() const;
  bool MatchesStalledPseudo() const;

  void VideoWillBeDrawnToCanvas() const;

  const AutoplayPolicy& GetAutoplayPolicy() const { return *autoplay_policy_; }

  WebMediaPlayer::LoadType GetLoadType() const;

  bool HasMediaSource() const { return media_source_attachment_.get(); }

  void DidAudioOutputSinkChanged(const String& hashed_device_id);

  void SetCcLayerForTesting(cc::Layer* layer) { SetCcLayer(layer); }
  void SetIsEncryptedForTesting(bool is_encrypted) {
    is_encrypted_media_ = is_encrypted;
  }
  void AddTrackForTesting(const media::MediaTrack& t) { AddTrack(t); }
  void SetTrackStateForTesting(const media::MediaTrack& t,
                               media::MediaTrack::State s) {
    SetTrackState(t, s);
  }

  // This should be called directly after creation.
  void SetMediaPlayerHostForTesting(
      mojo::PendingAssociatedRemote<media::mojom::blink::MediaPlayerHost> host);

  bool IsShowPosterFlagSet() const { return show_poster_flag_; }

  // What LocalFrame should own our player?  Normally, players are tied to their
  // HTMLMediaElement's LocalFrame for metrics, network fetch, etc.  This has
  // the side-effect of requiring that a player is destroyed when the element's
  // frame changes.  That causes playback to be user-visibly interrupted,
  // potentially for multiple seconds.
  //
  // In some very restricted cases, related to picture-in-picture playback, it
  // is okay to keep the player even when the element is moved to a new
  // document.  It requires that everything is same-origin, and that lifetimes
  // are looked after carefully so that the player does not outlive the frame
  // that owns it.  However, it permits seamless playback when transitioning to
  // picture in picture.  In this case, this function will return a different
  // frame than our own.
  //
  // Note that new players can be created in this frame as well, so that a
  // transfer back to the original opener frame when picture in picture is
  // closed can be seamless too, even if the player was recreated for some
  // reason while in picture in picture mode.
  LocalFrame* LocalFrameForPlayer();

  bool IsValidBuiltinCommand(HTMLElement& invoker,
                             CommandEventType command) override;
  bool HandleCommandInternal(HTMLElement& invoker,
                             CommandEventType command,
                             UIEvent* activate_event) override;

  // media::RemotePlaybackClientWrapper overrides:
  std::string GetActivePresentationId() override;

  // LocalFrameView::LifecycleNotificationObserver implementation.
  void DidFinishPostLifecycleSteps(const LocalFrameView&) override;
  void DisplayLockedStateChanged(const LocalFrameView&) override;

  // Returns the execution context for player creation. When associated with an
  // opener window (e.g. after moving into a Document Picture-in-Picture
  // window), returns that opener window's execution context (or nullptr if
  // destroyed or in back/forward cache); otherwise returns the execution
  // context of the current document.
  //
  // Used by `StartPlayerLoad()` to validate context liveness and by
  // `ModulesInitializer` to route media DevTools logs through the player's
  // owning execution context.
  ExecutionContext* GetExecutionContextForPlayer() const;

 protected:
  // Assert the correct order of the children in shadow dom when DCHECK is on.
  static void AssertShadowRootChildren(ShadowRoot&);

  HTMLMediaElement(const QualifiedName&, Document&);
  ~HTMLMediaElement() override;
  void Dispose();
  bool IsDisposing() const { return is_disposing_; }

  // Returns a constant reference to the HeapMojoAssociatedRemoteSet holding all
  // the bound remotes for the media::mojom::blink::MediaPlayerObserver
  // interface. Needed to allow sending messages directly from
  // HTMLMediaElement's subclasses.
  const HeapMojoAssociatedRemoteSet<media::mojom::blink::MediaPlayerObserver>&
  GetMediaPlayerObserverRemoteSet() {
    return media_player_observer_remote_set_->Value();
  }

  void ParseAttribute(const AttributeModificationParams&) override;
  void FinishParsingChildren() final;
  bool IsURLAttribute(const Attribute&) const override;
  void AttachLayoutTree(AttachContext&) override;
  void CloneNonAttributePropertiesFrom(const Element&,
                                       NodeCloningData&) override;

  InsertionNotificationRequest InsertedInto(ContainerNode&) override;
  void RemovedFrom(ContainerNode&) override;

  // Return true if media is cross origin from the current document
  // and has not passed a cors check, meaning that we should return
  // as little information as possible about it.
  bool MediaShouldBeOpaque() const;

  // Return true if MediaError.message must be omitted to avoid leaking details
  // of a cross-origin, non-CORS media resource (including after HAVE_METADATA).
  bool ErrorMessageShouldBeOpaque() const;

  void DidMoveToNewDocument(Document& old_document) override;
  virtual KURL PosterImageURL() const { return KURL(); }

  // Called after the creation of |web_media_player_|.
  virtual void OnWebMediaPlayerCreated() {}
  virtual void OnWebMediaPlayerCleared() {}

  void UpdateLayoutObject();
  void UpdateContentVisibilityState();

  virtual void RecordVideoOcclusionState(
      std::string_view occlusion_state) const {}

  // "Lazy loading" state (for loading=lazy).
  enum class LazyMediaLoadState {
    // Not using lazy loading.
    kNone,
    // Deferred, waiting for viewport intersection.
    kDeferred,
    // Full media loading initiated.
    kFullMedia,
  };
  void SetLazyMediaLoadState(LazyMediaLoadState state) {
    lazy_media_load_state_ = state;
  }
  LazyMediaLoadState GetLazyMediaLoadState() const {
    return lazy_media_load_state_;
  }
  bool LoadIsDeferred() const;

 private:
  // Friend class for testing.
  friend class ContextMenuControllerTest;
  friend class HTMLMediaElementTestBase;
  friend class PictureInPictureControllerTestWithWidget;
  friend class VideoWakeLockTest;

  void LoadDeferredMediaIfNeededInternal();

  class SourceMetadata {
    DISALLOW_NEW();

   public:
    enum class SourceVisibility { kVisibleToApp, kInvisibleToApp };
    SourceMetadata() = default;
    void SetSource(const KURL& src, SourceVisibility visibility) {
      src_ = src;
      invisible_to_app_ = visibility == SourceVisibility::kInvisibleToApp;
    }
    const KURL& GetSourceIfVisible() const {
      return invisible_to_app_ ? NullUrl() : src_;
    }
    const KURL& GetSource() const { return src_; }

   private:
    KURL src_;

    // If true, then |current_src| is used only for internal loading and safety
    // checks, and for logging that is not visible to apps, either. For example,
    // when loading from a MediaSourceHandle as srcObject, this would be true.
    bool invisible_to_app_ = false;
  };

  bool HasPendingActivityInternal() const;

  void ResetMediaPlayerAndMediaSource();

  bool AlwaysCreateUserAgentShadowRoot() const final { return true; }

  FocusableState SupportsFocus(UpdateBehavior update_behavior) const final;
  FocusableState IsFocusableState(UpdateBehavior update_behavior) const final;
  int DefaultTabIndex() const final;
  bool LayoutObjectIsNeeded(const DisplayStyle&) const override;
  LayoutObject* CreateLayoutObject(const ComputedStyle&) override;
  void DidNotifySubtreeInsertionsToDocument() override;
  void DidRecalcStyle(const StyleRecalcChange) final;

  bool CanStartSelection() const override { return false; }

  bool IsInteractiveContent() const final;
  FocusgroupFlags NativeArrowKeyAxes() const final;

  // ExecutionContextLifecycleStateObserver functions.
  void ContextLifecycleStateChanged(mojom::blink::FrameLifecycleState) override;
  void ContextDestroyed() override;

  virtual void OnPlay() {}
  virtual void OnLoadStarted() {}
  virtual void OnLoadFinished() {}
  virtual void OnLazyLoadResumed() {}

  // Updates the `MediaVideoVisibilityTracker` state whenever the media play
  // state is updated. This is typically handled during `UpdatePlayState`.
  virtual void UpdateVideoVisibilityTracker() {}

  void SetShowPosterFlag(bool value);

  void SetReadyState(ReadyState);
  void SetNetworkState(WebMediaPlayer::NetworkState);

  // WebMediaPlayerClient implementation.
  void NetworkStateChanged() final;
  void ReadyStateChanged() override;
  void TimeChanged() final;
  void Repaint() final;
  void DurationChanged() final;
  void SizeChanged() final;
  void OnFirstFrame(base::TimeTicks frame_time,
                    size_t bytes_to_first_frame) override {}

  int GetElementId() override { return GetDomNodeId(); }

  void SetCcLayer(cc::Layer*) override;

  void AddTrack(const media::MediaTrack&) final;
  void RemoveTrack(const media::MediaTrack&) final;
  void SetTrackState(const media::MediaTrack&, media::MediaTrack::State) final;

  void MediaSourceOpened(std::unique_ptr<WebMediaSource>) final;
  void RemotePlaybackCompatibilityChanged(const KURL&,
                                          bool is_compatible) final;
  bool HasSelectedVideoTrack() final;
  WebMediaPlayer::TrackId GetSelectedVideoTrackId() final;
  bool WasAlwaysMuted() final;
  bool HasNativeControls() final;
  bool IsAudioElement() final;
  WebMediaPlayer::DisplayType GetDisplayType() const override;
  media::RemotePlaybackClientWrapper* RemotePlaybackClientWrapper() final {
    return this;
  }
  gfx::ColorSpace TargetColorSpace() override;
  bool WasAutoplayInitiated() override;
  bool IsInAutoPIP() const override { return false; }
  void ResumePlayback() final;
  void PausePlayback(WebMediaPlayer::PauseReason) final;
  void DidPlayerStartPlaying() override;
  void DidPlayerPaused(bool stream_ended) override;
  void DidPlayerMutedStatusChange(bool muted) override;
  void DidMediaMetadataChange(bool has_audio,
                              bool has_video,
                              media::AudioCodec audio_codec,
                              media::VideoCodec video_codec,
                              media::MediaContentType media_content_type,
                              bool is_encrypted_media) override;
  void DidPlayerMediaPositionStateChange(double playback_rate,
                                         base::TimeDelta duration,
                                         base::TimeDelta position,
                                         bool end_of_media) override;
  void DidDisableAudioOutputSinkChanges() override;
  void DidUseAudioServiceChange(bool uses_audio_service) override;
  void DidPlayerSizeChange(const gfx::Size& size) override;
  void OnRemotePlaybackDisabled(bool disabled) override;
  void OnCdmAttached(const media::CdmConfig& cdm_config) override;

  // FrameVisibilityObserver implementation.
  void OnFrameHidden() override;
  void OnFrameShown() override;

  // Returns a reference to the mojo remote for the MediaPlayerHost interface,
  // requesting it first from the BrowserInterfaceBroker if needed. It is an
  // error to call this method before having access to the document's frame.
  media::mojom::blink::MediaPlayerHost& GetMediaPlayerHostRemote();

  // media::mojom::MediaPlayer  implementation.
  void RequestPlay(bool triggered_by_user) override;
  void RequestPause(bool triggered_by_user) override;
  void RequestSeekForward(base::TimeDelta seek_time) override;
  void RequestSeekBackward(base::TimeDelta seek_time) override;
  void RequestSeekTo(base::TimeDelta seek_time) override;
  void RequestEnterPictureInPicture(
      const std::optional<gfx::Size>& min_size) override {}
  void RequestMute(bool mute) override;
  void SetVolumeMultiplier(double multiplier) override;
  void SetPersistentState(bool persistent) override {}
  void SetPowerExperimentState(bool enabled) override;
  void SetAudioSinkId(const String&) override;
  void SuspendForFrameClosed() override;
  void RequestMediaRemoting() override {}
  void RequestVisibility(
      RequestVisibilityCallback request_visibility_cb) override {}
  void RecordAutoPictureInPictureInfo(
      const media::PictureInPictureEventsInfo::AutoPipInfo&
          auto_picture_in_picture_info) override;
  void RequestSaveVideoFrame() override;

  void LoadTimerFired(TimerBase*);
  void ProgressEventTimerFired();
  void PlaybackProgressTimerFired();
  void ScheduleTimeupdateEvent(bool periodic_event);
  void UpdateVolumeMultiplier();
  void StartPlaybackProgressTimer();
  void StartProgressEventTimer();
  void StopPeriodicTimers();

  void Seek(double time);
  void FinishSeek();
  void AddPlayedRange(double start, double end);

  void ScheduleNamedEvent(const AtomicString& event_name);

  // loading
  void InvokeLoadAlgorithm();
  void InvokeResourceSelectionAlgorithm();
  void LoadInternal();
  void SelectMediaResource();
  void LoadResource(const WebMediaPlayerSource&, const String& content_type);
  void StartPlayerLoad();
  void SetPlayerPreload();
  void ScheduleNextSourceChild();
  void LoadSourceFromObject();
  void LoadSourceFromAttribute();
  void LoadNextSourceChild();
  void ClearMediaPlayer();
  void ClearMediaPlayerAndAudioSourceProviderClientWithoutLocking();
  void ResetActiveLoadIfNeeded();
  bool HavePotentialSourceChild();
  void NoneSupported(const String&);
  void MediaEngineError(MediaError*);
  void CancelPendingEventsAndCallbacks();
  void WaitForSourceChange();
  void SetIgnorePreloadNone();

  KURL SelectNextSourceChild(String* content_type, InvalidURLAction);

  void MediaLoadingFailed(WebMediaPlayer::NetworkState, const String&);

  // deferred loading (preload=none)
  void DeferLoad();
  void CancelDeferredLoad();
  void StartDeferredLoad();
  void ExecuteDeferredLoad();
  void DeferredLoadTimerFired(TimerBase*);

  void MarkCaptionAndSubtitleTracksAsUnconfigured();

  // This does not check user gesture restrictions.
  void PlayInternal();

  // Processes queued play requests using the current playback policy.
  void ProcessDeferredPlay();

  void RegisterPrerenderActivationForPlay();
  void OnPrerenderActivationForPlay(const Document*);

  // Returns the error message for a rejected promise `play()` promise.
  String GetPlayErrorMessage(DOMExceptionCode code) const;

  // This does not stop autoplay visibility observation.
  // By default, will pause the video and speech.
  void PauseInternal(WebMediaPlayer::PauseReason pause_reason);

  // By default, will pause the video and speech.
  void UpdatePlayState(
      std::optional<WebMediaPlayer::PauseReason> pause_reason = std::nullopt);

  bool PotentiallyPlaying() const;
  bool StoppedDueToErrors() const;
  bool CouldPlayIfEnoughData() const override;

  // Generally the presence of the loop attribute should be considered to mean
  // playback has not "ended", as "ended" and "looping" are mutually exclusive.
  // See
  // https://html.spec.whatwg.org/C/#ended-playback
  enum class LoopCondition { kIncluded, kIgnored };
  bool EndedPlayback(LoopCondition = LoopCondition::kIncluded) const;

  void SetShouldDelayLoadEvent(bool);

  double EarliestPossiblePosition() const;
  double CurrentPlaybackPosition() const;
  double OfficialPlaybackPosition() const;
  void SetOfficialPlaybackPosition(double) const;
  void RequireOfficialPlaybackPositionUpdate() const;

  void UpdateControlsVisibility();
  virtual void UpdateVideoFrameAvailability() {}
  virtual void UpdateHardwareSecureVideoState() {}

  TextTrackContainer& EnsureTextTrackContainer();
  void UpdateTextTrackStyleRegistration(TextTrack&);
  void AddRenderedTextTracksToStyleEngine();
  void RemoveAllTextTracksFromStyleEngine(Document&);

  void ChangeNetworkStateFromLoadingToIdle();

  WebMediaPlayer::CorsMode CorsMode() const;

  // Returns the "direction of playback" value as specified in the HTML5 spec.
  enum DirectionOfPlayback { kBackward, kForward };
  DirectionOfPlayback GetDirectionOfPlayback() const;

  // Creates placeholder AudioTrack and/or VideoTrack objects when
  // WebMediaPlayer objects advertise they have audio and/or video, but don't
  // explicitly signal them via addAudioTrack() and addVideoTrack().
  // FIXME: Remove this once all WebMediaPlayer implementations properly report
  // their track info.
  void CreatePlaceholderTracksIfNecessary();

  void SetNetworkState(NetworkState, bool update_media_controls = true);

  void AudioTracksTimerFired(TimerBase*);

  void ScheduleResolvePlayPromises();
  void ScheduleRejectPlayPromises(PlayPromiseError);
  void ScheduleNotifyPlaying();
  void ResolveScheduledPlayPromises();
  void RejectScheduledPlayPromises();
  void RejectPlayPromises(DOMExceptionCode, const String&);
  void RejectDeferredPlayPromises(DOMExceptionCode, const String&);
  void RejectPlayPromisesInternal(DOMExceptionCode, const String&);

  void OnRemovedFromDocumentTimerFired(TimerBase*);

  // Checks whether the muted content attribute is present but muted_ is false,
  // and triggers a use counter if that is the case.
  void CheckMutedAttributeWouldMute();
  void MaybeReportAudioSourceNodeWithCdm();

  void SetError(MediaError* error);
  void ReportCurrentTimeToMediaSource();

  void ResetMojoState();
  void OnRemotePlaybackMetadataChange();

  // Determine if we should reuse the player when moving the element from
  // |old_document| to |new_document|
  bool ShouldReusePlayer(Document& old_document, Document& new_document) const;

  // Returns whether the media-playback-while-not-visible permission policy
  // allows this media element to play while not visible.
  bool CanPlayWhileHidden() const;

  // Returns true if the iframe containing the media element is not rendered.
  // This can happen for example when the iframe's "visibility" or "display" CSS
  // properties are respectively set to "hidden" or "none". This can also happen
  // if the iframe's area is zero(width or height is zero).
  bool IsFrameHidden() const { return is_frame_hidden_.value_or(false); }

  // Adds a new MediaPlayerObserver remote that will be notified about media
  // player events and returns a receiver that an observer implementation can
  // bind to.
  mojo::PendingAssociatedReceiver<media::mojom::blink::MediaPlayerObserver>
  AddMediaPlayerObserverAndPassReceiver();

  // Timers used to schedule one-shot tasks with no delay.
  HeapTaskRunnerTimer<HTMLMediaElement> load_timer_;
  HeapTaskRunnerTimer<HTMLMediaElement> audio_tracks_timer_;
  HeapTaskRunnerTimer<HTMLMediaElement> removed_from_document_timer_;
  // Use a low precision timer for repeating tasks to avoid excessive Idle Wake
  // Up frequency, especially when WebRTC is used and the page contains many
  // HTMLMediaElements.
  LowPrecisionTimer progress_event_timer_;
  LowPrecisionTimer playback_progress_timer_;

  Member<TimeRanges> played_time_ranges_;
  Member<EventQueue> async_event_queue_;

  double playback_rate_ = 1.0;
  double default_playback_rate_ = 1.0;
  NetworkState network_state_ = kNetworkEmpty;
  NetworkState network_state_maximum_ = kNetworkEmpty;
  ReadyState ready_state_ = kHaveNothing;
  ReadyState ready_state_maximum_ = kHaveNothing;

  SourceMetadata current_src_;
  KURL current_src_after_redirects_;

  Member<MediaStreamDescriptor> src_object_stream_descriptor_;
  Member<MediaSourceHandle> src_object_media_source_handle_;

  // To prevent potential regression when extended by the MSE API, do not set
  // |error_| outside of constructor and SetError().
  Member<MediaError> error_;

  double volume_ = 1.0;
  double volume_multiplier_ = 1.0;
  double last_seek_time_ = 0;

  std::optional<base::ElapsedTimer> previous_progress_time_;

  // Cached duration to suppress duplicate events if duration unchanged.
  double duration_ = std::numeric_limits<double>::quiet_NaN();

  // The last time a timeupdate event was sent in movie time.
  double last_time_update_event_media_time_ =
      std::numeric_limits<double>::quiet_NaN();

  // The default playback start position.
  double default_playback_start_position_ = 0;

  // Loading state.
  enum LoadState {
    kWaitingForSource,
    kLoadingFromSrcObject,
    kLoadingFromSrcAttr,
    kLoadingFromSourceElement
  };
  LoadState load_state_ = kWaitingForSource;
  Member<HTMLSourceElement> current_source_node_;
  Member<Node> next_child_node_to_consider_;

  // "Deferred loading" state (for preload=none).
  enum DeferredLoadState {
    // The load is not deferred.
    kNotDeferred,
    // The load is deferred, and waiting for the task to set the
    // delaying-the-load-event flag (to false).
    kWaitingForStopDelayingLoadEventTask,
    // The load is the deferred, and waiting for a triggering event.
    kWaitingForTrigger,
    // The load is deferred, and waiting for the task to set the
    // delaying-the-load-event flag, after which the load will be executed.
    kExecuteOnStopDelayingLoadEventTask
  };
  DeferredLoadState deferred_load_state_ = kNotDeferred;
  HeapTaskRunnerTimer<HTMLMediaElement> deferred_load_timer_;

  LazyMediaLoadState lazy_media_load_state_ = LazyMediaLoadState::kNone;

  std::unique_ptr<WebMediaPlayer> web_media_player_;
  raw_ptr<cc::Layer, UnprotectedInRelease | DanglingUntriaged> cc_layer_ =
      nullptr;

  // These two fields must be carefully set and reset: the actual derived type
  // of the attachment (same-thread vs cross-thread, for instance) must be the
  // same semantic as the actual derived type of the tracer. Further, if there
  // is no attachment, then there must be no tracer that's tracking an active
  // attachment. Note that some kinds of attachments do not require a tracer;
  // see MediaSourceAttachment::StartAttachingToMediaElement() for details.
  scoped_refptr<MediaSourceAttachment> media_source_attachment_;
  Member<MediaSourceTracer> media_source_tracer_;

  // Stores "official playback position", updated periodically from "current
  // playback position". Official playback position should not change while
  // scripts are running. See setOfficialPlaybackPosition().
  mutable double official_playback_position_ = 0;
  mutable bool official_playback_position_needs_update_ = true;

  double fragment_end_time_ = std::numeric_limits<double>::quiet_NaN();

  typedef unsigned PendingActionFlags;
  PendingActionFlags pending_action_flags_ = 0;

  // FIXME: HTMLMediaElement has way too many state bits.
  bool playing_ : 1 = false;
  bool should_delay_load_event_ : 1 = false;
  bool have_fired_loaded_data_ : 1 = false;
  bool can_autoplay_ : 1 = true;
  bool muted_is_default_ : 1 = true;
  bool muted_ : 1 = false;
  bool muted_by_content_visibility_ : 1 = false;
  bool paused_ : 1 = true;
  bool seeking_ : 1 = false;
  bool show_poster_flag_ : 1 = true;

  // data has not been loaded since sending a "stalled" event
  bool sent_stalled_event_ : 1 = false;

  bool ignore_preload_none_ : 1 = false;

  bool text_tracks_visible_ : 1 = false;
  bool should_perform_automatic_track_selection_ : 1 = true;

  bool tracks_are_ready_ : 1 = true;
  bool processing_preference_change_ : 1 = false;

  bool was_always_muted_ : 1 = true;

  // Whether a CDM has been set on the current player.
  bool has_cdm_attached_ : 1 = false;

  // Set if the user has used the context menu to set the visibility of the
  // controls.
  std::optional<bool> user_wants_controls_visible_;

  // Whether or not |web_media_player_| should apply pitch adjustments at
  // playback raters other than 1.0.
  bool preserves_pitch_ = true;

  // Whether the player disables the Remote Playback feature.
  bool is_remote_playback_disabled_ = false;
  // Whether the player is rendering remotely.
  bool is_remote_rendering_ = false;
  // Whether the media content is encrypted.
  bool is_encrypted_media_ = false;

  // Whether the frame containing the media element is hidden. This is nullopt
  // if the visibility state of the frame is not yet known - e.g. during frame
  // initialization.
  std::optional<bool> is_frame_hidden_;

  // Play requests waiting for frame visibility (when
  // media-playback-while-not-visible is active and visibility is unknown) or
  // prerender activation (when the initial autoplay restriction is active).
  // Non-null |prerender_play_document_| means queued requests are waiting for
  // that document's prerender activation before visibility or policy checks.
  // |registered_prerender_activation_document_| tracks the document that
  // already has a pending OnPrerenderActivationForPlay callback, avoiding
  // duplicate callbacks across play/pause/load cycles.
  HeapVector<Member<ScriptPromiseResolverBase>>
      deferred_play_promise_resolvers_;
  WeakMember<Document> prerender_play_document_;
  WeakMember<Document> registered_prerender_activation_document_;

  WebString remote_device_friendly_name_;
  std::optional<media::AudioCodec> audio_codec_;
  std::optional<media::VideoCodec> video_codec_;

  Member<AudioTrackList> audio_tracks_;
  Member<VideoTrackList> video_tracks_;
  Member<TextTrackList> text_tracks_;
  HeapVector<Member<TextTrack>> text_tracks_when_resource_selection_began_;

  Member<CueTimeline> cue_timeline_;

  HeapVector<Member<ScriptPromiseResolverBase>> play_promise_resolvers_;
  TaskHandle play_promise_resolve_task_handle_;
  TaskHandle play_promise_reject_task_handle_;
  // Coalesces automatic text track selection into a single task; see
  // ScheduleAutomaticTextTrackSelection().
  TaskHandle text_track_selection_task_handle_;
  HeapVector<Member<ScriptPromiseResolverBase>> play_promise_resolve_list_;
  HeapVector<Member<ScriptPromiseResolverBase>> play_promise_reject_list_;
  PlayPromiseError play_promise_error_code_ = PlayPromiseError::kNotSupported;

  // HTMLMediaElement and its MediaElementAudioSourceNode in case it is provided
  // die together.
  Member<AudioSourceProviderClient> audio_source_node_;


  // AudioClientImpl wraps an AudioSourceProviderClient.
  // When the audio format is known, Chromium calls setFormat().
  class AudioClientImpl final : public GarbageCollected<AudioClientImpl>,
                                public WebAudioSourceProviderClient {
   public:
    explicit AudioClientImpl(AudioSourceProviderClient* client)
        : client_(client) {}

    ~AudioClientImpl() override = default;

    // WebAudioSourceProviderClient
    void SetFormat(uint32_t number_of_channels, float sample_rate) override;

    void Trace(Visitor*) const;

   private:
    Member<AudioSourceProviderClient> client_;
  };

  // AudioSourceProviderImpl wraps a WebAudioSourceProvider.
  // provideInput() calls into Chromium to get a rendered audio stream.
  class CORE_EXPORT AudioSourceProviderImpl final : public AudioSourceProvider {
    DISALLOW_NEW();

   public:
    AudioSourceProviderImpl() = default;
    ~AudioSourceProviderImpl() override = default;

    // Wraps the given WebAudioSourceProvider.
    void Wrap(scoped_refptr<WebAudioSourceProviderImpl>);

    // AudioSourceProvider
    void SetClient(AudioSourceProviderClient*) override;
    void ProvideInput(AudioBus*, int frames_to_process) override;

    void Trace(Visitor*) const;

   private:
    base::Lock provide_input_lock;
    scoped_refptr<WebAudioSourceProviderImpl> web_audio_source_provider_
        GUARDED_BY(provide_input_lock);

    Member<AudioClientImpl> client_;
  };

  AudioSourceProviderImpl audio_source_provider_;

  // Notify HTMLMediaElement when an opener window's ExecutionContext is
  // destroyed, allowing us to disconnect from the opener's frame and window if
  // we were using them to support our WebMediaPlayer rather than our current
  // frame.
  class OpenerContextObserver final
      : public GarbageCollected<OpenerContextObserver>,
        public ExecutionContextLifecycleObserver {
   public:
    OpenerContextObserver(HTMLMediaElement* element,
                          LocalDOMWindow* opener_window);
    ~OpenerContextObserver() final;

    // Stops observing the opener context and clears `element_`. Skips
    // unregistering from the opener context if its observer list is currently
    // being iterated, relying on the cleared `element_` to make any subsequent
    // callbacks a no-op.
    void Detach();

    void Trace(Visitor* visitor) const final;

   protected:
    void ContextDestroyed() final;

   private:
    Member<HTMLMediaElement> element_;
  };

  // Returns the opener window backing this element's player while it is in a
  // Document Picture-in-Picture window, or nullptr if none is observed or that
  // window is destroyed or in the back/forward cache.
  LocalDOMWindow* OpenerWindow() const;

  // Clean up things that are tied to any previous frame, including the player
  // and mojo interfaces, when we switch to a new frame.
  void AttachToNewFrame();

  Member<OpenerContextObserver> opener_context_observer_;

  friend class AutoplayPolicy;
  friend class AutoplayUmaHelperTest;
  friend class Internals;
  friend class MediaControlsImplTest;
  friend class HTMLMediaElementTestBase;
  friend class HTMLMediaElementEventListenersTest;
  friend class HTMLVideoElement;
  friend class MediaControlInputElementTest;
  friend class MediaControlsOrientationLockDelegateTest;
  friend class MediaControlsRotateToFullscreenDelegateTest;
  friend class MediaControlLoadingPanelElementTest;
  friend class ContextMenuControllerTest;
  friend class HTMLVideoElementTest;

  Member<AutoplayPolicy> autoplay_policy_;

  Member<RemotePlaybackClient> remote_playback_client_;

  Member<MediaControls> media_controls_;
  Member<HTMLMediaElementControlsList> controls_list_;

  // Used by WebMediaPlayer's lazy load to notify when the element becomes
  // visible. Distinct from LazyLoadMediaObserver which handles loading=lazy.
  Member<IntersectionObserver> player_lazy_load_intersection_observer_;

  Member<DisallowNewWrapper<
      HeapMojoAssociatedRemote<media::mojom::blink::MediaPlayerHost>>>
      media_player_host_remote_;

  // Note: There's only ever one entry in this set.
  Member<DisallowNewWrapper<
      HeapMojoAssociatedRemoteSet<media::mojom::blink::MediaPlayerObserver>>>
      media_player_observer_remote_set_;

  // A receiver set is needed here as there will be different objects in the
  // browser communicating with this object. This is done this way to avoid
  // routing everything through a single class (e.g. RFHI) and to keep this
  // logic contained inside MediaPlayer-related classes.
  Member<DisallowNewWrapper<
      HeapMojoAssociatedReceiverSet<media::mojom::blink::MediaPlayer,
                                    HTMLMediaElement>>>
      media_player_receiver_set_;

  bool is_disposing_ = false;
};

template <>
struct DowncastTraits<HTMLMediaElement> {
  static bool AllowFrom(const Node& node) {
    const ElementType type = node.GetElementType();
    return type == ElementType::kHTMLAudioElement ||
           type == ElementType::kHTMLVideoElement;
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_MEDIA_ELEMENT_H_
