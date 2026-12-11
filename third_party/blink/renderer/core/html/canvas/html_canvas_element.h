/*
 * Copyright (C) 2004, 2006, 2009, 2010 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Alp Toker <alp@atoker.com>
 * Copyright (C) 2010 Torch Mobile (Beijing) Co. Ltd. All rights reserved.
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

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_HTML_CANVAS_ELEMENT_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_HTML_CANVAS_ELEMENT_H_

#include <memory>

#include "base/gtest_prod_util.h"
#include "cc/layers/texture_layer_client.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_blob_callback.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context_host.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_accessibility_manager.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap_source.h"
#include "third_party/blink/renderer/core/page/page_visibility_observer.h"
#include "third_party/blink/renderer/platform/graphics/canvas_resource_dispatcher.h"
#include "third_party/blink/renderer/platform/graphics/graphics_types_3d.h"
#include "third_party/blink/renderer/platform/graphics/offscreen_canvas_placeholder.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/surface_layer_bridge.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"

#define CanvasDefaultInterpolationQuality kInterpolationLow

namespace cc {
class TextureLayer;
}

namespace blink {

class CanvasContextCreationAttributesCore;
class CanvasDrawListener;
class CanvasHighDynamicRangeOptions;
class CanvasPaintEventInit;
class CanvasRenderingContextFactory;
class DOMMatrix;
class Element;
class UpdateElementGeometryOptions;
class ElementImage;
class ElementImageDefaultSize;
class GraphicsContext;
class HTMLCanvasElement;
class ImageBitmapOptions;
class StaticBitmapImageToVideoFrameCopier;
class SharedContextRateLimiter;
class V8UnionElementOrElementImage;

class
    CanvasRenderingContext2DOrWebGLRenderingContextOrWebGL2RenderingContextOrImageBitmapRenderingContextOrGPUCanvasContext;
typedef CanvasRenderingContext2DOrWebGLRenderingContextOrWebGL2RenderingContextOrImageBitmapRenderingContextOrGPUCanvasContext
    RenderingContext;

// This contains the information of HTML Canvas Element,
// There are four different types of rendering context this HTML Canvas can own.
// It can be a 3D Context (WebGL or WebGL2), 2D Context,
// BitmapRenderingContext or it can have no context (Offscreen placeholder).
// To check the no context case is good to check if there is a placeholder.
class CORE_EXPORT HTMLCanvasElement final
    : public HTMLElement,
      public ExecutionContextLifecycleObserver,
      public PageVisibilityObserver,
      public CanvasRenderingContextHost,
      public cc::TextureLayerClient,
      public WebSurfaceLayerBridgeObserver,
      public OffscreenCanvasPlaceholder {
  DEFINE_WRAPPERTYPEINFO();
  USING_PRE_FINALIZER(HTMLCanvasElement, Dispose);

 public:
  using Node::GetExecutionContext;

  explicit HTMLCanvasElement(Document&);
  ~HTMLCanvasElement() override;

  ElementType GetElementType() const final {
    return ElementType::kHTMLCanvasElement;
  }

  // cc::TextureLayerClient implementation.
  bool PrepareTransferableResource(
      viz::TransferableResource* out_resource,
      viz::ReleaseCallback* out_release_callback) override;

  // Attributes and functions exposed to script
  unsigned width() const { return Size().width(); }
  unsigned height() const { return Size().height(); }

  void setWidth(unsigned, ExceptionState&);
  void setHeight(unsigned, ExceptionState&);

  bool IsContentDrawable() const { return is_content_drawable_; }
  DEFINE_ATTRIBUTE_EVENT_LISTENER(paint, kPaint)
  DEFINE_ATTRIBUTE_EVENT_LISTENER(elementgeometryupdate, kElementgeometryupdate)
  void requestPaint();
  void DispatchPaintEvent(CanvasPaintEventInit* init);

  void SetSize(gfx::Size new_size);

  // Called by Document::getCSSCanvasContext as well as above getContext().
  CanvasRenderingContext* GetCanvasRenderingContext(
      ExecutionContext*,
      const String&,
      const CanvasContextCreationAttributesCore&);

  String toDataURL(const String& mime_type,
                   const ScriptValue& quality_argument,
                   ExceptionState&) const;
  String toDataURL(const String& mime_type,
                   ExceptionState& exception_state) const {
    return toDataURL(mime_type, ScriptValue(), exception_state);
  }

  void toBlob(V8BlobCallback*,
              const String& mime_type,
              const ScriptValue& quality_argument,
              ExceptionState&);
  void toBlob(V8BlobCallback* callback,
              const String& mime_type,
              ExceptionState& exception_state) {
    return toBlob(callback, mime_type, ScriptValue(), exception_state);
  }
  void configureHighDynamicRange(const CanvasHighDynamicRangeOptions*,
                                 ExceptionState&);

  bool IsPresentationAttribute(const QualifiedName&) const final;
  void CollectStyleForPresentationAttribute(
      const QualifiedName&,
      const AtomicString&,
      HeapVector<CSSPropertyValue, 8>&) final;

  // Used for canvas capture.
  void AddListener(CanvasDrawListener*);
  void RemoveListener(CanvasDrawListener*);
  // Derived from OffscreenCanvasPlaceholder.
  bool HasCanvasCapture() const final { return !listeners_.empty(); }

  // Used for rendering
  void DidDraw(const gfx::Rect&) override;
  using CanvasRenderingContextHost::DidDraw;

  void Paint(GraphicsContext&,
             const PhysicalRect&,
             bool flatten_composited_layers);

  CanvasRenderingContext* RenderingContext() const override {
    return context_.Get();
  }

  bool OriginClean() const override;
  void SetOriginTainted() override;

  unsigned IncrementFramesSinceLastCommit() {
    return ++frames_since_last_commit_;
  }

  SharedContextRateLimiter* RateLimiter() const;
  void CreateRateLimiter();

  void SetIsDisplayed(bool);
  bool IsDisplayed() const { return is_displayed_; }

  cc::TextureLayer* GetOrCreateCcLayerForCanvas2DIfNeeded();
  cc::TextureLayer* GetCanvas2DCcLayerForTesting() { return cc_layer_.get(); }
  HTMLCanvasAccessibilityManager* GetAccessibilityManagerForTesting() {
    return accessibility_manager_.Get();
  }

  void ClearCanvas2DLayerTexture() override;

  void SetNeedsPushProperties();

  void DiscardResources() override;
  void ClearDirtyRect() override;

  std::optional<CanvasDrawablePaintRecord> GetCanvasDrawablePaintRecord(
      DOMNodeId drawable_id) const override;

  TextDirection GetTextDirection(const ComputedStyle*) override;
  const LayoutLocale* GetLocale() const override;

  UniqueFontSelector* GetFontSelector() override;

  bool ShouldSkipPaintInvalidation() const;

  const AtomicString ImageSourceURL() const override;

  InsertionNotificationRequest InsertedInto(ContainerNode&) override;

  bool IsDirty() { return !dirty_rect_.IsEmpty(); }
  bool IsDispatchingPaintEvent() const { return is_dispatching_paint_event_; }

  // Pushes dirty rects onto the backing cc::TextureLayer for a composited
  // canvas. Returns `true` if any invalidations were actually applied,
  // indicating that layer state must be pushed during commit.
  bool DoDeferredPaintInvalidation();

  void InitializeLayerWithCSSProperties(cc::Layer* layer) override;
  void PostFinalizeFrame(FlushReason) override;

  CanvasResourceDispatcher* GetOrCreateResourceDispatcher() override;
  void DiscardResourceDispatcher() override { frame_dispatcher_ = nullptr; }

  // ExecutionContextLifecycleObserver and PageVisibilityObserver implementation
  void ContextDestroyed() override;

  // PageVisibilityObserver implementation
  void PageVisibilityChanged() override;

  // CanvasImageSource implementation
  scoped_refptr<Image> GetSourceImageForCanvas(SourceImageStatus*,
                                               const gfx::SizeF&) override;
  bool WouldTaintOrigin() const override;
  gfx::SizeF ElementSize(const gfx::SizeF&,
                         const RespectImageOrientationEnum) const override;
  bool IsCanvasElement() const override { return true; }
  bool IsOpaque() const override;

  // SurfaceLayerBridgeObserver implementation
  void OnWebLayerUpdated() override;
  void RegisterContentsLayer(cc::Layer*) override;
  void UnregisterContentsLayer(cc::Layer*) override;

  bool IsPageVisible() const override;

  // CanvasRenderingContextHost implementation
  void NotifyGpuContextLost() override;
  bool IsPrinting() const override;
  bool ShouldAccelerate2dContext() const override;
  bool LowLatencyEnabled() const override;
  UkmParameters GetUkmParameters() override;
  void SetNeedsCompositingUpdate() override;
  void UpdateDrawnElementGeometry(Element&,
                                  const gfx::Transform*,
                                  const FloatClipRect*,
                                  bool update_hit_test_order) override;
  void UpdateDrawnElementGeometry(ElementImage&,
                                  const gfx::Transform*,
                                  const FloatClipRect*,
                                  bool update_hit_test_order) override;
  void ClearDrawnElementGeometry(Element&) override;
  void ClearDrawnElementGeometry(ElementImage&) override;

  // ImageBitmapSource implementation
  ScriptPromise<ImageBitmap> CreateImageBitmap(
      ScriptState*,
      std::optional<gfx::Rect> crop_rect,
      const ImageBitmapOptions*,
      ExceptionState&) override;

  // OffscreenCanvasPlaceholder implementation.
  void SetOffscreenCanvasResource(
      scoped_refptr<ExportedCanvasResource>) override;

  // Accessibility support related functions.
  void OnAxObjectIgnoredStateChanged(bool is_ignored);
  void UpdateAccessibilityHeuristicIfNeeded();
  bool GetNeedsAccessibilitySupportHeuristic();
  void EnsureAccessibilityManager();
  void RecordRenderedText(const String& text,
                          const gfx::RectF& bounds,
                          float font_height) override;
  void ClearRenderedText(const gfx::RectF& rect) override;
  void ClearRenderedText() override;
  bool ShouldCaptureRenderedText() override;
  String CanvasAnnotation() const;
  bool HasRequestedAnnotation() const;
  void ClearHasRequestedAnnotation();

  void Trace(Visitor*) const override;

  static void RegisterRenderingContextFactory(
      std::unique_ptr<CanvasRenderingContextFactory>);

  bool StyleChangeNeedsDidDraw(const ComputedStyle* old_style,
                               const ComputedStyle& new_style);
  void StyleDidChange(const ComputedStyle* old_style,
                      const ComputedStyle& new_style);
  void LayoutObjectDestroyed();
  void LangAttributeChanged() override;

  void NotifyListenersCanvasChanged();

  // For OffscreenCanvas that controls this html canvas element
  ::blink::SurfaceLayerBridge* SurfaceLayerBridge() const {
    return surface_layer_bridge_.get();
  }
  bool CreateLayer();

  void DetachContext() override { context_ = nullptr; }

  ExecutionContext* GetTopExecutionContext() const override {
    return GetDocument().GetExecutionContext();
  }

  const KURL& GetExecutionContextUrl() const override {
    return GetDocument().Url();
  }

  DispatchEventResult HostDispatchEvent(Event* event) override {
    return DispatchEvent(*event);
  }

  void UpdateSuspendOffscreenCanvasAnimation();

  // Gets the settings of this Html Canvas Element. If there is a frame, it will
  // return the settings from the frame. If it is a frameless element it will
  // try to fetch the global dom window and get the settings from there.
  Settings* GetSettings() const;
  bool IsWebGL1Enabled() const override;
  bool IsWebGL2Enabled() const override;
  bool IsWebGLBlocked() const override;
  void SetContextCreationWasBlocked() override;

  bool NeedsUnbufferedInputEvents() const { return needs_unbuffered_input_; }

  void SetNeedsUnbufferedInputEvents(bool value) {
    needs_unbuffered_input_ = value;
  }

  scoped_refptr<StaticBitmapImage> Snapshot(SourceDrawingBuffer) const;

  // Returns the cc layer containing the contents. It's the cc layer of
  // SurfaceLayerBridge() or RenderingContext(), or nullptr if the canvas is not
  // composited.
  cc::Layer* ContentsCcLayer() const;

  // Return the image orientation setting from the layout object, if available.
  // In the absence of a layout object, kRespectImageOrientation will be
  // returned.
  RespectImageOrientationEnum RespectImageOrientation() const;

  bool IsCanvasClear() { return canvas_is_clear_; }

  bool IsPlaceholder() const override { return IsOffscreenCanvasRegistered(); }

  bool CanStartSelection() const override;

  bool ShouldDisableAccelerationBecauseOfReadback() const;
  void OnAccelerationDisabled();

  // Updates the preferred 2D raster mode based on the state of the context and
  // GPU acceleration.
  void UpdatePreferred2DRasterMode();

  void ResetLayer();

  ElementImageDefaultSize* getElementImageDefaultSize(
      const V8UnionElementOrElementImage* element,
      ExceptionState&) const;

  DOMMatrix* getElementTransform(Element* element, ExceptionState&) const;

  bool VerifyDrawElementImageEligibility(Element* element,
                                         const String& func_name,
                                         ExceptionState& exception_state) const;

  bool VerifyDrawElementImageEligibility(
      const V8UnionElementOrElementImage* element,
      const String& func_name,
      ExceptionState& exception_state) const;

  ElementImage* captureElementImage(Element* element, ExceptionState&);
  void updateElementGeometry(const V8UnionElementOrElementImage*,
                             const UpdateElementGeometryOptions*,
                             ExceptionState&);
  void clearElementGeometry(const V8UnionElementOrElementImage*,
                            ExceptionState&);

  // Descendants of this canvas that have been drawn via `drawElementImage()` or
  // added explicitly via a call to `canvas.updateElementGeometry(element)`, in
  // the order they were added. If an element is added twice, the second
  // invocation determines its ordering (i.e., it is moved to the back).
  const HeapLinkedHashSet<WeakMember<Element>>& HitTestableDescendants() const {
    return hit_testable_descendants_;
  }

  void DisposeForTesting() { Dispose(); }

 protected:
  void DidMoveToNewDocument(Document& old_document) override;
  void DidRecalcStyle(const StyleRecalcChange change) override;
  void RemovedFrom(ContainerNode& insertion_point) override;

 private:
  // Notifies the `cc::LayerTreeHost` that a canvas frame was dispatched
  // directly (bypassing the main-thread commit).
  void NotifyOutOfBandFrame();

  void Dispose();

  void ColorSchemeMayHaveChanged();

  void PaintInternal(GraphicsContext&, const PhysicalRect&);

  using ContextFactoryVector =
      Vector<std::unique_ptr<CanvasRenderingContextFactory>>;
  static ContextFactoryVector& RenderingContextFactories();
  static CanvasRenderingContextFactory* GetRenderingContextFactory(int);

  bool ShouldAccelerate() const;
  void ParseAttribute(const AttributeModificationParams&) override;
  void AttributeChanged(const AttributeModificationParams&) override;
  LayoutObject* CreateLayoutObject(const ComputedStyle&) override;

  void OnWidthOrHeightAssigned();

  bool SizeChangesAreAllowed(ExceptionState& exception_state);

  bool PaintsIntoCanvasBuffer() const;

  String ToDataURLInternal(const String& mime_type,
                           const double& quality,
                           SourceDrawingBuffer) const;

  // Returns the transparent image resource for this canvas.
  scoped_refptr<StaticBitmapImage> GetTransparentImage();

  CanvasRenderingContext* GetCanvasRenderingContextInternal(
      ExecutionContext*,
      const String&,
      const CanvasContextCreationAttributesCore&);

  scoped_refptr<StaticBitmapImage> GetSourceImageForCanvasInternal(
      SourceImageStatus*);

  static std::pair<blink::Image*, float> BrokenCanvas(
      float device_scale_factor);

  void ChildrenChanged(const ChildrenChange&) override;

  const CanvasDrawablePaintState* GetCanvasDrawablePaintState(
      DOMNodeId drawable_id) const;
  const CanvasDrawablePaintState* GetCanvasDrawablePaintState(
      const V8UnionElementOrElementImage* element) const;

  FRIEND_TEST_ALL_PREFIXES(HTMLCanvasElementTest, BrokenCanvasHighRes);

  HeapHashSet<WeakMember<CanvasDrawListener>> listeners_;

  Member<CanvasRenderingContext> context_;
  // Used only for WebGL currently.
  bool context_creation_was_blocked_;

  bool disposing_ = false;
  bool canvas_is_clear_ = true;
  bool is_dispatching_paint_event_ = false;

  bool within_set_size_ = false;
  gfx::Rect dirty_rect_;

  scoped_refptr<cc::TextureLayer> cc_layer_;

  bool is_displayed_ = false;
  unsigned frames_since_last_commit_ = 0;
  std::unique_ptr<SharedContextRateLimiter> rate_limiter_;
  gfx::HDRMetadata hdr_metadata_;
  bool origin_clean_;
  bool needs_unbuffered_input_ = false;
  bool style_is_visible_ = false;
  bool is_content_drawable_ = false;

  Member<HTMLCanvasAccessibilityManager> accessibility_manager_;
  // Stores the latest ignored state received from the accessibility tree via
  // OnAxObjectIgnoredStateChanged(). Because ignored canvases do not allocate
  // an HTMLCanvasAccessibilityManager, this state is retained on the element
  // to:
  // 1. Prevent EnsureAccessibilityManager() from speculatively allocating a
  //    manager when text is drawn on a canvas known to be ignored by AX.
  // 2. Supply the true AX ignored state to
  //    GetNeedsAccessibilitySupportHeuristic() when accessibility_manager_ is
  //    null, preventing it from falling back to the non-AX visibility
  //    heuristic approximation.
  std::optional<bool> last_ax_ignored_state_;

  // Used for OffscreenCanvas that controls this HTML canvas element
  // and for low latency mode.
  std::unique_ptr<::blink::SurfaceLayerBridge> surface_layer_bridge_;

  // Used for low latency mode.
  // TODO: rename to CanvasFrameDispatcher.
  std::unique_ptr<CanvasResourceDispatcher> frame_dispatcher_;

  std::unique_ptr<StaticBitmapImageToVideoFrameCopier> copier_;

  bool did_notify_listeners_for_current_frame_ = false;

  scoped_refptr<StaticBitmapImage> transparent_image_;

  // Paint flags set based on CSS properties, which must be propagated to the
  // cc::Layer.
  cc::PaintFlags::FilterQuality filter_quality_ =
      cc::PaintFlags::FilterQuality::kLow;
  cc::PaintFlags::DynamicRangeLimitMixture dynamic_range_limit_;

  HeapLinkedHashSet<WeakMember<Element>> hit_testable_descendants_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_CANVAS_HTML_CANVAS_ELEMENT_H_
