/*
 * Copyright (C) 2007, 2008, 2009, 2010 Apple Inc. All rights reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_VIDEO_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_VIDEO_ELEMENT_H_

#include "base/token.h"
#include "third_party/blink/public/platform/web_media_player.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_image_source.h"
#include "third_party/blink/renderer/core/html/html_image_loader.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap_source.h"
#include "third_party/blink/renderer/platform/graphics/canvas_snapshot_info.h"
#include "third_party/blink/renderer/platform/graphics/video_frame_image_util.h"
#include "third_party/blink/renderer/platform/timer.h"

namespace gfx {
class Size;
}

namespace blink {

class ImageBitmapOptions;
class IntersectionObserverEntry;
class MediaCustomControlsFullscreenDetector;
class MediaVideoVisibilityTracker;
class MediaRemotingInterstitial;
class PictureInPictureInterstitial;
class StaticBitmapImage;
class VideoWakeLock;

class CORE_EXPORT HTMLVideoElement final
    : public HTMLMediaElement,
      public CanvasImageSource,
      public ImageBitmapSource,
      public Supplementable<HTMLVideoElement> {
  DEFINE_WRAPPERTYPEINFO();

 public:
  static const int kNoAlreadyUploadedFrame = -1;

  explicit HTMLVideoElement(Document&);
  void Trace(Visitor*) const override;

  ElementType GetElementType() const final {
    return ElementType::kHTMLVideoElement;
  }

  bool HasPendingActivity() const final;

  // Node override.
  Node::InsertionNotificationRequest InsertedInto(ContainerNode&) override;
  void RemovedFrom(ContainerNode&) override;

  // MediaPlayerClient override.
  void ReadyStateChanged() override;

  // Marks the detected ad media element as a "video ad" if it is connected to
  // the DOM and has reached the `kHaveMetadata` state. This offers better
  // precision than simply relying on the presence of a <video> tag.
  void UpdateVideoAdTaggingIfNeeded();

  unsigned videoWidth() const;
  unsigned videoHeight() const;

  gfx::Size videoVisibleSize() const;

  // Fullscreen
  void EnterFullscreen();
  void DidEnterFullscreen();
  void DidExitFullscreen();

  // Statistics
  unsigned webkitDecodedFrameCount() const;
  unsigned webkitDroppedFrameCount() const;

  // Used by canvas to gain raw pixel access.
  void PaintCurrentFrame(cc::PaintCanvas*,
                         const gfx::Rect&,
                         const cc::PaintFlags&,
                         bool acquire_texture_backing) const;

  bool HasAvailableVideoFrame() const;
  bool HasReadableVideoFrame() const;

  void OnFirstFrame(base::TimeTicks frame_time,
                    size_t bytes_to_first_frame) final;

  KURL PosterImageURL() const override;

  // Returns the default poster image URL for the document, or an empty KURL if
  // none is set.
  // TODO(crbug.com/40174114): Remove this once default poster image URL is
  // removed.
  KURL DefaultPosterImageURL() const;

  // Returns whether the current poster image URL is the default for the
  // document.
  // TODO(crbug.com/40174114): Remove this once default poster image URL is
  // removed.
  bool IsDefaultPosterImageURL() const;

  // Helper for GetSourceImageForCanvas() and other external callers who want a
  // StaticBitmapImage of the current VideoFrame. If `size` is specified, the
  // image will be scaled to it, otherwise the image will be in its natural
  // size. If `reinterpret_as_srgb` is true, then reinterpret the video as
  // though it is in sRGB color space.
  scoped_refptr<StaticBitmapImage> CreateStaticBitmapImage(
      std::optional<gfx::Size> size = std::nullopt,
      bool reinterpret_as_srgb = false,
      RespectImageOrientationEnum respect_orientation =
          kRespectImageOrientation);

  // CanvasImageSource implementation
  scoped_refptr<Image> GetSourceImageForCanvas(SourceImageStatus*,
                                               const gfx::SizeF&) override;
  bool IsVideoElement() const override { return true; }
  bool WouldTaintOrigin() const override;
  gfx::SizeF ElementSize(const gfx::SizeF&,
                         const RespectImageOrientationEnum) const override;
  // Intentionally do not override `SourceURL()`: the data: URL bypass in
  // `WouldTaintCanvasOrigin()` only exists for SVG <foreignObject> images, and
  // `currentSrc()` is not bound to the active `WebMediaPlayer`
  // (crbug.com/590196194).
  bool IsHTMLVideoElement() const override { return true; }
  // Video elements currently always go through RAM when used as a canvas image
  // source.
  bool IsAccelerated() const override { return false; }

  // ImageBitmapSource implementation
  ImageBitmapSourceStatus CheckUsability() const override;
  ScriptPromise<ImageBitmap> CreateImageBitmap(
      ScriptState*,
      std::optional<gfx::Rect> crop_rect,
      const ImageBitmapOptions*,
      ExceptionState&) override;

  // WebMediaPlayerClient implementation.
  void OnRequestVideoFrameCallback() final;
  void SetCcLayer(cc::Layer*) final;
  void StyleDidChange(const ComputedStyle* old_style,
                      const ComputedStyle& new_style);

  bool IsPersistent() const;

  bool IsRemotingInterstitialVisible() const;

  void MediaRemotingStarted(const WebString& remote_device_friendly_name) final;
  void SetMediaRedirectionTargetId(const base::Token& tracked_element_id) final;
  bool SupportsPictureInPicture() const final;
  void MediaRemotingStopped(int error_code) final;
  WebMediaPlayer::DisplayType GetDisplayType() const final;
  bool IsInAutoPIP() const final;

  void UpdateVideoFrameAvailabilityForTest() { UpdateVideoFrameAvailability(); }

  void DidPlayerMediaPositionStateChange(double playback_rate,
                                         base::TimeDelta duration,
                                         base::TimeDelta position,
                                         bool end_of_media) final;
  void OnPictureInPictureStateChange() final;
  void SetPersistentState(bool persistent) final;

  // Used by the PictureInPictureController as callback when the video element
  // enters or exits Picture-in-Picture state.
  void OnEnteredPictureInPicture();
  void OnExitedPictureInPicture();

  void SetIsEffectivelyFullscreen(blink::WebFullscreenVideoStatus);
  void SetIsDominantVisibleContent(bool is_dominant);

  bool IsRichlyEditableForAccessibility() const override { return false; }

  void RecordVideoOcclusionState(std::string_view occlusion_state) const final;

  VideoWakeLock* wake_lock_for_tests() const { return wake_lock_.Get(); }

  MediaVideoVisibilityTracker* visibility_tracker_for_tests() const {
    return visibility_tracker_.Get();
  }

  // HTMLMediaElement overrides.
  void OnCdmAttached(const media::CdmConfig& cdm_config) final;

  void RequestSaveVideoFrame() final;

  bool poster_deferred_for_lazy_load_for_tests() const {
    return poster_deferred_for_lazy_load_;
  }

 protected:
  // EventTarget overrides.
  void AddedEventListener(const AtomicString& event_type,
                          RegisteredEventListener&) override;

  void OnWebMediaPlayerCreated() final;
  void OnWebMediaPlayerCleared() final;

  void AttributeChanged(const AttributeModificationParams& params) override;

 private:
  friend class MediaCustomControlsFullscreenDetectorTest;
  friend class HTMLMediaElementEventListenersTest;
  friend class HTMLVideoElementPersistentTest;
  friend class VideoFillingViewportTest;
  friend class HTMLVideoElementTest;

  // ExecutionContextLifecycleStateObserver functions.
  void ContextDestroyed() final;

  bool LayoutObjectIsNeeded(const DisplayStyle&) const override;
  LayoutObject* CreateLayoutObject(const ComputedStyle&) override;
  void AttachLayoutTree(AttachContext&) override;
  void UpdatePosterImage();
  void UpdatePosterImageInternal();
  void ParseAttribute(const AttributeModificationParams&) override;
  bool IsPresentationAttribute(const QualifiedName&) const override;
  void CollectStyleForPresentationAttribute(
      const QualifiedName&,
      const AtomicString&,
      HeapVector<CSSPropertyValue, 8>&) override;
  bool IsURLAttribute(const Attribute&) const override;
  const AtomicString ImageSourceURL() const override;

  void OnPlay() final;
  void OnLoadStarted() final;
  void OnLoadFinished() final;
  void OnLazyLoadResumed() final;

  // Wrapper for the |MediaVideoVisibilityTracker|
  // |UpdateVisibilityTrackerState| method. |UpdateVisibilityTrackerState| is
  // called only if the |visibility_tracker_| exists.
  void UpdateVideoVisibilityTracker() final;

  // Video-specific overrides for part of the media::mojom::MediaPlayer
  // interface, fully implemented in the parent class HTMLMediaElement.
  void RequestEnterPictureInPicture(
      const std::optional<gfx::Size>& min_size) final;
  void RequestMediaRemoting() final;
  void RequestVisibility(RequestVisibilityCallback request_visibility_cb) final;

  void DidMoveToNewDocument(Document& old_document) override;
  void DidChangeIsInCanvasSubtree(CanvasSubtreePropagation) override;

  void UpdatePictureInPictureAvailability();
  void UpdateVideoFrameAvailability() override;
  void UpdateHardwareSecureVideoState() override;

  void MaybeEnterImmersivePictureInPicture();

  void OnIntersectionChangedForLazyLoad(
      const HeapVector<Member<IntersectionObserverEntry>>& entries);

  void SetPersistentStateInternal(bool persistent);

  // Creates a |MediaVideoVisibilityTracker| if one does not already exist.
  void CreateVisibilityTrackerIfNeeded();

  void ReportVisibility(bool meets_visibility_threshold);

  void OnVisibilityRatioReport(double ratio);

  void ResetCache(TimerBase* = nullptr);

  // Returns the visual size of the video element in DIPs, taking into account
  // page zoom and CSS transforms.
  gfx::Size GetVisualSizeInDIPs() const;

  // Logs UMA metrics for the size constraint check result, and the blocked
  // video size on failure.
  void LogPictureInPictureSizeMetrics(bool meets_constraint) const;

  // Returns true if the video element's visual size in DIPs (as calculated by
  // `GetVisualSizeInDIPs`) meets the optional minimum size requirements
  // for entering Picture-in-Picture. If no constraint is provided
  // (`min_size` is `std::nullopt`), this always returns true.
  bool MeetsRequestEnterPictureInPictureSizeConstraint(
      const std::optional<gfx::Size>& min_size) const;

  Member<HTMLImageLoader> image_loader_;
  Member<MediaCustomControlsFullscreenDetector>
      custom_controls_fullscreen_detector_;
  Member<VideoWakeLock> wake_lock_;

  Member<MediaRemotingInterstitial> remoting_interstitial_;
  Member<PictureInPictureInterstitial> picture_in_picture_interstitial_;
  base::Token pending_media_redirection_target_id_;

  AtomicString default_poster_url_;

  // Tracks visibility of playing videos, taking into account both: viewport
  // intersection and occluding elements.
  Member<MediaVideoVisibilityTracker> visibility_tracker_;

  // Represents whether the video is 'persistent'. It is used for videos with
  // custom controls that are in auto-pip (Android). This boolean is used by a
  // CSS rule.
  bool is_persistent_ : 1 = false;

  // Whether the video is currently in auto-pip (Android). It is not similar to
  // a video being in regular Picture-in-Picture mode.
  bool is_auto_picture_in_picture_ : 1 = false;

  // Whether this element is in overlay fullscreen mode.
  bool in_overlay_fullscreen_video_ : 1 = false;

  // Whether the video element should be considered as fullscreen with regards
  // to display type and other UI features. This does not mean the DOM element
  // is fullscreen.
  bool is_effectively_fullscreen_ : 1 = false;

  bool video_has_played_ : 1 = false;

  // True, if the video element occupies most of the viewport.
  bool mostly_filling_viewport_ : 1 = false;

  // True if poster loading was deferred because loading=lazy.
  bool poster_deferred_for_lazy_load_ : 1 = false;

  bool has_received_first_frame_ : 1 = false;

  // True if the last reported video frame availability was true.
  bool last_reported_video_frame_availability_ : 1 = false;

  // True if the attached CDM uses hardware-secure codecs.
  bool use_hw_secure_codecs_ : 1 = false;

  // True if the last reported hardware-secure video state was true.
  bool last_reported_has_hardware_secure_video_ : 1 = false;

  // Used to fulfill blink::Image requests (CreateImage(),
  // GetSourceImageForCanvas(), etc). Created on demand.
  std::unique_ptr<VideoFrameAcceleratedSnapshotPool> snapshot_pool_;
  std::optional<CanvasSnapshotInfo> cached_draw_info_;
  HeapTaskRunnerTimer<HTMLVideoElement> cache_deleting_timer_;

  // Paint flags set based on CSS properties, which must be propagated to the
  // cc::Layer.
  cc::PaintFlags::FilterQuality filter_quality_ =
      cc::PaintFlags::FilterQuality::kLow;
  cc::PaintFlags::DynamicRangeLimitMixture dynamic_range_limit_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_MEDIA_HTML_VIDEO_ELEMENT_H_
