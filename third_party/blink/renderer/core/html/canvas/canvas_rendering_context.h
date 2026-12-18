/*
 * Copyright (C) 2009 Apple Inc. All rights reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_CANVAS_RENDERING_CONTEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_CANVAS_RENDERING_CONTEXT_H_

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "third_party/blink/renderer/bindings/core/v8/active_script_wrappable.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_performance_monitor.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context_host.h"
#include "third_party/blink/renderer/platform/graphics/canvas_2d_color_params.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/graphics_types_3d.h"
#include "third_party/blink/renderer/platform/graphics/predefined_color_space.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace base {
struct PendingTask;
}  // namespace base

namespace cc {
class Layer;
}  // namespace cc

namespace gfx {
class ColorSpace;
}  // namespace gfx

namespace media {
class VideoFrame;
}  // namespace media

namespace blink {

class ComputedStyle;
class Document;
class Element;
class ExceptionState;
class ExecutionContext;
class ImageBitmap;
class ScriptState;
class StaticBitmapImage;
class V8RenderingContext;
class V8UnionElementOrElementImage;
class V8OffscreenRenderingContext;
class WebGraphicsContext3DVideoFramePool;

class CORE_EXPORT CanvasRenderingContext
    : public ActiveScriptWrappable<CanvasRenderingContext>,
      public Thread::TaskObserver {
  USING_PRE_FINALIZER(CanvasRenderingContext, Dispose);

 public:
  class [[nodiscard]] RestoreGuard {
    STACK_ALLOCATED();

   public:
    explicit RestoreGuard(CanvasRenderingContext& this_ptr) : this_(this_ptr) {
      this_.is_context_being_restored_ = true;
    }
    ~RestoreGuard() { this_.is_context_being_restored_ = false; }

   private:
    CanvasRenderingContext& this_;
  };

  // Delay for recording UKM metrics to allow text and attributes to settle.
  // This value is chosen arbitrarily and can be subject to optimization.
  static constexpr base::TimeDelta kAccessibilityUkmRecordingDelay =
      base::Seconds(5);

  CanvasRenderingContext(const CanvasRenderingContext&) = delete;
  CanvasRenderingContext& operator=(const CanvasRenderingContext&) = delete;
  ~CanvasRenderingContext() override = default;

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused. CanvasRenderingAPI in
  // tools/metrics/histograms/enums.xml must be updated when making a change to
  // this enum.
  enum class CanvasRenderingAPI {
    kUnknown = -1,  // Not used by histogram.
    k2D = 0,
    kWebgl = 1,
    kWebgl2 = 2,
    kBitmaprenderer = 3,
    kWebgpu = 4,

    kMaxValue = kWebgpu,
  };

  CanvasRenderingAPI GetRenderingAPI() const { return canvas_rendering_type_; }

  bool IsRenderingContext2D() const {
    return canvas_rendering_type_ == CanvasRenderingAPI::k2D;
  }
  bool IsImageBitmapRenderingContext() const {
    return canvas_rendering_type_ == CanvasRenderingAPI::kBitmaprenderer;
  }
  bool IsWebGL() const {
    return canvas_rendering_type_ == CanvasRenderingAPI::kWebgl ||
           canvas_rendering_type_ == CanvasRenderingAPI::kWebgl2;
  }
  bool IsWebGPU() const {
    return canvas_rendering_type_ == CanvasRenderingAPI::kWebgpu;
  }

  // ActiveScriptWrappable
  // As this class inherits from ActiveScriptWrappable, as long as
  // HasPendingActivity returns true, we can ensure that the Garbage Collector
  // won't try to collect this class. This is needed specifically for the
  // offscreencanvas use case.
  bool HasPendingActivity() const override { return false; }
  ExecutionContext* GetExecutionContext() const {
    const CanvasRenderingContextHost* host = Host();
    if (host == nullptr) [[unlikely]] {
      return nullptr;
    }
    return host->GetTopExecutionContext();
  }

  void MaybeRecordUKMCanvasAccessibility();
  void RecordUKMCanvasRenderingAPI();
  void RecordUMACanvasRenderingAPI();

  // This is only used in WebGL
  void RecordUKMCanvasDrawnToRenderingAPI();

  static CanvasRenderingContext* GetEnclosingContextForDrawElement(
      Element* element,
      const String& func_name,
      ExceptionState& exception_state);

  static CanvasRenderingAPI RenderingAPIFromId(const String& id);

  // Guaranteed non-null outside Dispose() (host_ is CHECKed non-null at
  // construction, host and context hold mutually strong Member references, and
  // host_ is cleared only during Oilpan's atomic pre-finalizer sweep).
  // See https://crbug.com/40068895#comment10 if a null-Host() crash ever
  // surfaces.
  CanvasRenderingContextHost* Host() const { return host_.Get(); }

  virtual bool IsOpaque() const = 0;

  virtual scoped_refptr<StaticBitmapImage> GetImage() = 0;
  virtual bool IsComposited() const = 0;

  // Called when the entire tab is backgrounded or unbackgrounded.
  // The page's visibility status can be queried at any time via
  // Host()->IsPageVisible().
  // Some canvas context implementations may aggressively discard
  // when the page is not visible, which is not desired for canvases
  // which are being rendered to, just not being displayed in the
  // page.
  virtual void PageVisibilityChanged() = 0;
  virtual bool isContextLost() const { return true; }
  bool IsContextBeingRestored() const { return is_context_being_restored_; }
  // TODO(fserb): remove AsV8RenderingContext and AsV8OffscreenRenderingContext.
  virtual V8RenderingContext* AsV8RenderingContext() { NOTREACHED(); }
  virtual V8OffscreenRenderingContext* AsV8OffscreenRenderingContext() {
    NOTREACHED();
  }
  virtual bool IsPaintable() const = 0;
  void DidDraw(CanvasPerformanceMonitor::DrawType draw_type) {
    const CanvasRenderingContextHost* const host = Host();
    return DidDraw(host ? gfx::Rect(host->Size()) : gfx::Rect(), draw_type);
  }
  void DidDraw(const gfx::Rect& dirty_rect, CanvasPerformanceMonitor::DrawType);

  // Returns a StaticBitmapImage containing the current content, or nullptr if
  // it was not possible to obtain that content.
  virtual scoped_refptr<StaticBitmapImage> PaintRenderingResultsToSnapshot(
      SourceDrawingBuffer source_buffer) = 0;

  // WebGL-specific methods
  virtual void ClearMarkedCanvasDirty() {}
  virtual scoped_refptr<ExportedCanvasResource> PaintRenderingResultsToResource(
      SourceDrawingBuffer source_buffer,
      FlushReason reason) {
    NOTREACHED();
  }

  // Copy the contents of the rendering context to a media::VideoFrame created
  // using `frame_pool`, with color space specified by `dst_color_space`. If
  // successful, take (using std::move) `callback` and issue it with the
  // resulting frame, once the copy is completed. On failure, do not take
  // `callback`.
  using VideoFrameCopyCompletedCallback =
      base::OnceCallback<void(scoped_refptr<media::VideoFrame>)>;
  virtual bool CopyRenderingResultsToVideoFrame(
      WebGraphicsContext3DVideoFramePool* frame_pool,
      SourceDrawingBuffer,
      const gfx::ColorSpace& dst_color_space,
      VideoFrameCopyCompletedCallback callback) {
    return false;
  }

  virtual cc::Layer* CcLayer() const { return nullptr; }

  enum LostContextMode {
    kNotLostContext,

    // Lost context occurred at the graphics system level.
    kRealLostContext,

    // Lost context provoked by WEBGL_lose_context.
    kWebGLLoseContextLostContext,

    // Lost context occurred due to internal implementation reasons.
    kSyntheticLostContext,

    // Lost because an invalid canvas size was used.
    kInvalidCanvasSize,

    // Lost because the canvas is being disposed.
    kCanvasDisposed,
  };
  virtual void LoseContext(LostContextMode) {}
  virtual void SendContextLostEventIfNeeded() {}

  // These methods get called at the end of script tasks that modified
  // the contents of the canvas (called didDraw). They mark the completion
  // of a presentable frame.
  virtual void FinalizeFrame(FlushReason) {}
  void FinalizeFrame() { return FinalizeFrame(FlushReason::kOther); }

  // Thread::TaskObserver implementation
  void DidProcessTask(const base::PendingTask&) override;
  void WillProcessTask(const base::PendingTask&, bool) final {}

  // Canvas2D-specific interface
  virtual std::optional<cc::PaintRecord> FlushCanvas(FlushReason) {
    NOTREACHED();
  }
  virtual void RestoreFromInvalidSizeIfNeeded() {}
  virtual void StyleDidChange(const ComputedStyle* old_style,
                              const ComputedStyle& new_style) {}
  virtual void LangAttributeChanged() {}
  virtual int LayerCount() const { return 0; }
  virtual void DisableAccelerationForCanvas2D() { NOTREACHED(); }

  virtual const std::optional<cc::PaintRecord>& GetLastRecording() {
    return empty_recording_;
  }
  virtual bool Is2DCanvasAccelerated() const { NOTREACHED(); }

  virtual void setFontForTesting(const String&) { NOTREACHED(); }
  virtual void SetMaxPinnedImageBytesForTesting(size_t) { NOTREACHED(); }
  void RecordUKMCanvasAccessibilityForTesting() {
    RecordUKMCanvasAccessibility();
  }

  // Rasterizes `element` into a new image. The element is rasterized directly
  // into an image with the specified `color_space` and `pixel_format`. These
  // should match the destination that the result will be copied to, so that
  // the element's colors are not limited by the gamut and precision of an
  // intermediate image.
  scoped_refptr<StaticBitmapImage> GetElementImage(
      const V8UnionElementOrElementImage* element,
      std::optional<float> sx,
      std::optional<float> sy,
      std::optional<float> swidth,
      std::optional<float> sheight,
      std::optional<uint32_t> width,
      std::optional<uint32_t> height,
      PredefinedColorSpace color_space,
      CanvasPixelFormat pixel_format,
      gpu::SharedImageUsageSet usage,
      const String& func_name,
      ExceptionState& exception_state);

  // WebGL-specific interface
  virtual void MarkLayerComposited() { NOTREACHED(); }
  virtual scoped_refptr<StaticBitmapImage>
  GetRGBAUnacceleratedStaticBitmapImage(SourceDrawingBuffer source_buffer) {
    NOTREACHED();
  }

  // WebGL & WebGPU-specific interface
  virtual void SetHdrMetadata(const gfx::HDRMetadata& hdr_metadata) {}
  virtual void Reshape(gfx::Size old_size, gfx::Size new_size) {}

  virtual base::ByteSize AllocatedBufferSize() const = 0;

  // OffscreenCanvas-specific methods.
  virtual scoped_refptr<ExportedCanvasResource> GetResourceForPushFrame(
      bool& should_call_push_frame) {
    should_call_push_frame = false;
    return nullptr;
  }
  virtual ImageBitmap* TransferToImageBitmap(ScriptState* script_state,
                                             ExceptionState& exception_state) {
    return nullptr;
  }

  // Notification the color scheme of the HTMLCanvasElement may have changed.
  virtual void ColorSchemeMayHaveChanged() {}

  void DidMoveToNewDocument(Document*);

  void DetachHost() { host_ = nullptr; }

  const CanvasContextCreationAttributesCore& CreationAttributes() const {
    return creation_attributes_;
  }

  // Adjusts a rect for negative width or height to give the bounding rect.
  template <typename T>
  static void AdjustRectForCanvas(T& x, T& y, T& width, T& height);

  // Returns false if any rect parameter is NaN or infiinite; otherwise true.
  template <typename T>
  static bool ValidateRectForCanvas(T x, T y, T width, T height);

  void Trace(Visitor*) const override;
  virtual void Stop() = 0;
  virtual void Dispose();

  static CanvasPerformanceMonitor& GetCanvasPerformanceMonitor();

  bool did_print_in_current_task() const { return did_print_in_current_task_; }
  bool did_draw_text_for_testing() const { return did_draw_text_; }
  void DisposeForTesting() { Dispose(); }

 protected:
  CanvasRenderingContext(CanvasRenderingContextHost*,
                         const CanvasContextCreationAttributesCore&,
                         CanvasRenderingAPI);

  bool IsDrawElementImageEligible(Element* element,
                                  const String& func_name,
                                  ExceptionState& exception_state);

  bool IsDrawElementImageEligible(const V8UnionElementOrElementImage* element,
                                  const String& func_name,
                                  ExceptionState& exception_state);

  std::optional<CanvasDrawablePaintRecord> GetDrawablePaintRecord(
      Element* element);

  std::optional<cc::PaintRecord> empty_recording_;

 private:
  Member<CanvasRenderingContextHost> host_;
  CanvasContextCreationAttributesCore creation_attributes_;

  void RenderTaskEnded();
  bool did_draw_in_current_task_ = false;
  bool did_print_in_current_task_ = false;
  bool should_record_accessibility_ukm_ = true;
  bool did_schedule_accessibility_ukm_recording_ = false;
  bool did_process_task_ = false;
  bool did_draw_text_ = false;

  const CanvasRenderingAPI canvas_rendering_type_;

  bool is_context_being_restored_ = false;

  void RecordUKMCanvasAccessibility();
};

template <typename T>
void CanvasRenderingContext::AdjustRectForCanvas(T& x,
                                                 T& y,
                                                 T& width,
                                                 T& height) {
  if (width < 0) {
    width = -width;
    x -= width;
  }

  if (height < 0) {
    height = -height;
    y -= height;
  }
}

template <typename T>
bool CanvasRenderingContext::ValidateRectForCanvas(T x,
                                                   T y,
                                                   T width,
                                                   T height) {
  return (std::isfinite(x) && std::isfinite(y) && std::isfinite(width) &&
          std::isfinite(height) && (width || height));
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_CANVAS_RENDERING_CONTEXT_H_
