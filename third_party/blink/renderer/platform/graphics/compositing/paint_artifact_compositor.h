// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_COMPOSITING_PAINT_ARTIFACT_COMPOSITOR_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_COMPOSITING_PAINT_ARTIFACT_COMPOSITOR_H_

#include <memory>

#include "base/containers/flat_map.h"
#include "base/dcheck_is_on.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "cc/layers/content_layer_client.h"
#include "cc/layers/layer_collections.h"
#include "cc/layers/picture_layer.h"
#include "cc/paint/deferred_property_key.h"
#include "cc/trees/property_tree.h"
#include "third_party/blink/renderer/platform/graphics/compositing/layers_as_json.h"
#include "third_party/blink/renderer/platform/graphics/compositing/pending_layer.h"
#include "third_party/blink/renderer/platform/graphics/compositing/property_tree_manager.h"
#include "third_party/blink/renderer/platform/graphics/compositing_reasons.h"
#include "third_party/blink/renderer/platform/graphics/lcd_text_preference.h"
#include "third_party/blink/renderer/platform/graphics/paint/geometry_mapper.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_chunk_subset.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_controller.h"
#include "third_party/blink/renderer/platform/graphics/paint/transform_paint_property_node.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace cc {
class ViewTransitionRequest;
}

namespace blink {

class ContentLayerClientImpl;
class JSONObject;

using CompositorScrollCallbacks = cc::ScrollCallbacks;

class LayerListBuilder {
 public:
  void Add(scoped_refptr<cc::Layer>);
  cc::LayerList Finalize();

 private:
  // The list becomes invalid once |Finalize| is called.
  bool list_valid_ = true;
  cc::LayerList list_;
  HashSet<int> layer_ids_;
};

// This class maintains unique stable cc effect IDs (and optionally a persistent
// mask layer) for reuse across compositing cycles. The mask layer paints a
// rounded rect, which is an updatable parameter of the class. The caller is
// responsible for inserting the mask layer into layer list and associating with
// property nodes. The mask layer may be omitted if the caller determines it is
// not necessary (e.g. because there is no content to mask).
//
// The typical application of the mask layer is to create an isolating effect
// node to paint the clipped contents, and at the end draw the mask layer with
// a kDstIn blend effect. This is why two stable cc effect IDs are provided.
// Even if the mask layer is not present, it's important for the isolation
// effect node to be stable, to minimize render surface damage.
class SynthesizedClip : public cc::ContentLayerClient {
 public:
  SynthesizedClip() : layer_(nullptr) {
    mask_isolation_id_ =
        CompositorElementIdFromUniqueObjectId(NewUniqueObjectId());
    mask_effect_id_ =
        CompositorElementIdFromUniqueObjectId(NewUniqueObjectId());
  }
  ~SynthesizedClip() override {
    if (layer_) {
      layer_->ClearClient();
    }
  }

  void UpdateLayer(const ClipPaintPropertyNode&,
                   const TransformPaintPropertyNode&);

  cc::PictureLayer* Layer() { return layer_.get(); }
  CompositorElementId GetMaskIsolationId() const { return mask_isolation_id_; }
  CompositorElementId GetMaskEffectId() const { return mask_effect_id_; }

 private:
  // ContentLayerClient implementation.
  scoped_refptr<cc::DisplayItemList> PaintContentsToDisplayList() final;
  bool FillsBoundsCompletely() const final { return false; }

 private:
  gfx::Transform projection_;
  SkRRect rrect_;
  scoped_refptr<cc::PictureLayer> layer_;
  CompositorElementId mask_isolation_id_;
  CompositorElementId mask_effect_id_;
  std::optional<Path> path_;
  bool rrect_is_local_ = false;
};

// What paint recorded for a deferred property key.
struct PaintedDeferredPropertyKeyInfo {
  DISALLOW_NEW();

  // True if any painted use of the key needs a main-thread repaint.
  bool needs_main_thread_repaint = false;
};

// Maps each painted deferred property key to what paint recorded for it.
using PaintedDeferredPropertyKeys =
    base::flat_map<cc::DeferredPropertyKey, PaintedDeferredPropertyKeyInfo>;

// Responsible for managing compositing in terms of a PaintArtifact.
//
// Owns a subtree of the compositor layer tree, and updates it in response to
// changes in the paint artifact.
class PLATFORM_EXPORT PaintArtifactCompositor final
    : public GarbageCollected<PaintArtifactCompositor>,
      private PropertyTreeManagerClient {
 public:
  PaintArtifactCompositor(
      base::WeakPtr<CompositorScrollCallbacks> scroll_callbacks);
  PaintArtifactCompositor(const PaintArtifactCompositor&) = delete;
  PaintArtifactCompositor& operator=(const PaintArtifactCompositor&) = delete;
  ~PaintArtifactCompositor() override;

  void Trace(Visitor*) const override;

  struct ViewportProperties {
    STACK_ALLOCATED();

   public:
    const TransformPaintPropertyNode* overscroll_elasticity_transform = nullptr;
    const TransformPaintPropertyNode* page_scale = nullptr;
    const TransformPaintPropertyNode* inner_scroll_translation = nullptr;
    const ClipPaintPropertyNode* outer_clip = nullptr;
    const TransformPaintPropertyNode* outer_scroll_translation = nullptr;
  };

  enum class UpdateType : uint8_t {
    kNone,

    // Fast-path update after raster-inducing scroll that don't need repaint or
    // full update. This only updates the old paint chunk info (which may be
    // affected by scroll offsets) in RasterInvalidator.
    kRasterInducingScroll,

    // Fast-path update where the painting of existing composited layers
    // changed, but property trees and compositing decisions remain the same.
    // When this update can be used is tightly coupled with `Update`, see
    // `SetNeedsUpdateAfterRepaint` for details. For example, this update can
    // be used when the color of a display item is updated. This update can not
    // be used if the size of a display item increases because that could
    // require different cc::layers due to changes in overlap. This update also
    // can not be used if property trees change (with the exception of
    // fast-path direct updates that do not change compositing such as
    // |DirectlyUpdateCompositedOpacityValue|) because property tree values in
    // effect and clip nodes create cc::layers (e.g., clip mask layers).
    //
    // This copies over the newly-painted PaintChunks to existing
    // |pending_layers_|, issues raster invalidations, and updates the existing
    // cc::Layer properties such as background color.
    kRepaint,

    // Full update of layers and property trees. See `Update`.
    kFull,
  };

  void SetNeedsUpdate() { SetNeedsUpdateInternal(UpdateType::kFull); }
  void SetNeedsUpdateForRasterInducingScroll() {
    SetNeedsUpdateInternal(UpdateType::kRasterInducingScroll);
  }
  void SetNeedsUpdateAfterRepaint(const PaintArtifact& previous,
                                  const PaintArtifact& repainted);

  UpdateType NeedsUpdate() const { return needs_update_; }
  void ClearNeedsUpdateForTesting() { needs_update_ = UpdateType::kNone; }

  // There is no mechanism for doing a paint lifecycle phase without running
  // PaintArtifactCompositor::Update so this is exposed so tests can check the
  // last update type.
  UpdateType PreviousUpdateForTesting() const {
    return previous_update_for_testing_;
  }
  void ClearPreviousUpdateForTesting() {
    previous_update_for_testing_ = UpdateType::kNone;
  }

  // Try fast-path update (kRasterInducingScroll or kRepaint).
  // Returns true if no further update is needed.
  bool TryFastPathUpdate(const PaintArtifact&);

  // Updates the cc layer list and property trees to match those provided in
  // |paint_chunks|.
  //
  // |scroll_translation_nodes| is the complete set of scroll nodes, including
  // noncomposited nodes, and is used for Scroll Unification to generate scroll
  // nodes for noncomposited scrollers to complete the compositor's scroll
  // property tree.
  void Update(
      const PaintArtifact& artifact,
      const ViewportProperties& viewport_properties,
      const StackTransformPaintPropertyNodeVector& scroll_translation_nodes,
      Vector<std::unique_ptr<cc::ViewTransitionRequest>> requests);

  bool DirectlyUpdateCompositedOpacityValue(const EffectPaintPropertyNode&);
  bool DirectlyUpdateScrollOffsetTransform(const TransformPaintPropertyNode&);
  bool DirectlyUpdateTransform(const TransformPaintPropertyNode&);
  bool DirectlyUpdatePageScaleTransform(const TransformPaintPropertyNode&);
  bool DirectlyUpdateScrollingContentsCullRect(const ScrollPaintPropertyNode&);

  // Directly sets cc::ScrollTree::current_scroll_offset. This doesn't affect
  // cc::TransformNode::scroll_offset (which will be synched with blink
  // transform node in DirectlyUpdateScrollOffsetTransform() or Update()).
  bool DirectlySetScrollOffset(CompositorElementId,
                               const gfx::PointF& scroll_offset);

  void DropCompositorScrollDeltaNextCommit(CompositorElementId);

  cc::MainThreadRepaintReasons GetMainThreadRepaintReasons(
      const ScrollPaintPropertyNode&) const;
  // Returns true if the scroll node is currently composited in cc.
  // TODO(crbug.com/40517276): Remove this function after launching
  // RasterInducingScroll.
  bool UsesCompositedScrolling(const ScrollPaintPropertyNode&) const;
  bool UsesRasterInducingScroll(const ScrollPaintPropertyNode&) const;

  // The root layer of the tree managed by this object.
  cc::Layer* RootLayer() const { return root_layer_.get(); }

  void SetTracksRasterInvalidations(bool);

  using GetCanvasSnapshotCallback =
      base::RepeatingCallback<std::optional<cc::PaintRecord>(DOMNodeId)>;
  void SetGetCanvasSnapshotCallback(GetCanvasSnapshotCallback callback) {
    get_canvas_snapshot_callback_ = std::move(callback);
  }

  std::optional<CanvasDrawablePaintRecord> GetCanvasDrawablePaintRecord(
      DOMNodeId drawable_id) const;
  const CanvasDrawablePaintState* GetCanvasDrawablePaintState(
      DOMNodeId drawable_id) const;

  // Called when the local frame view that owns this compositor is
  // going to be removed from its frame.
  void WillBeRemovedFromFrame();

  std::unique_ptr<JSONArray> GetPendingLayersAsJSON() const;

  std::unique_ptr<JSONObject> GetLayersAsJSON(LayerTreeFlags) const;

#if DCHECK_IS_ON()
  void ShowDebugData();
#endif

  // Returns the ith ContentLayerClientImpl for testing.
  ContentLayerClientImpl* ContentLayerClientForTesting(wtf_size_t i) const;

  void SetLCDTextPreference(LCDTextPreference);
  void SetDevicePixelRatio(float ratio);

  // Returns true if a property tree node associated with |element_id| exists
  // on any of the PropertyTrees constructed by |Update|.
  bool HasComposited(CompositorElementId element_id) const;

  // Returns the deferred property keys that layers painted.
  const PaintedDeferredPropertyKeys& GetDeferredPropertyKeys() const;

  void SetLayerDebugInfoEnabled(bool);

  Vector<cc::Layer*> SynthesizedClipLayersForTesting() const;

  size_t ApproximateUnsharedMemoryUsage() const;

  // Invalidates the scrollbar layer. Returns true if the scrollbar layer is
  // found by `element_id`.
  bool SetScrollbarNeedsDisplay(CompositorElementId element_id);

  bool ShouldAlwaysUpdateOnScroll() const {
    return should_always_update_on_scroll_;
  }

  // This is public for WTF_ALLOW_INIT_WITH_MEM_FUNCTIONS.
  struct SynthesizedClipEntry {
    DISALLOW_NEW();

    Member<const ClipPaintPropertyNode> clip_key;
    std::unique_ptr<SynthesizedClip> synthesized_clip;
    bool in_use;
    // Transform space of the emitted mask layer. The same clip can be
    // re-emitted in a different transform space, so the cache key must
    // include both clip and transform.
    Member<const TransformPaintPropertyNode> transform_key;

    void Trace(Visitor* visitor) const {
      visitor->Trace(clip_key);
      visitor->Trace(transform_key);
    }
  };

 private:
  void SetNeedsUpdateInternal(UpdateType);

  void UpdateCompositorViewportProperties(const ViewportProperties&,
                                          PropertyTreeManager&,
                                          cc::LayerTreeHost*);

  const TransformPaintPropertyNode& ScrollTranslationStateForLayer(
      const PendingLayer&);

  // If `needs_layer` is false, no `cc::Layer` is created or updated for this
  // update, though a reused `SynthesizedClip` may still hold a layer from an
  // earlier update. `mask_isolation_id` and `mask_effect_id` are always set.
  SynthesizedClip& CreateOrReuseSynthesizedClipLayer(
      const ClipPaintPropertyNode&,
      const TransformPaintPropertyNode&,
      bool needs_layer,
      CompositorElementId& mask_isolation_id,
      CompositorElementId& mask_effect_id) final;

  bool NeedsCompositedScrolling(
      const TransformPaintPropertyNode& scroll_translation) const final;
  bool ShouldForceMainThreadRepaint(
      const TransformPaintPropertyNode& scroll_translation) const final;

  bool ComputeNeedsCompositedScrolling(
      const PaintArtifact&,
      PaintChunks::const_iterator chunk_cursor) const;
  void UpdatePaintedScrollTranslationsBeforeLayerization(
      const PaintArtifact&,
      PaintChunks::const_iterator chunk_cursor);
  PendingLayer::CompositingType ChunkCompositingType(const PaintArtifact&,
                                                     const PaintChunk&) const;

  void AddRangeDependentScroll(const PropertyTreeState&);

  bool CanDirectlyUpdateProperties() const;

  CompositingReasons GetCompositingReasons(
      const PendingLayer& layer,
      const PropertyTreeState& previous_layer_state) const;

  void UpdateDebugInfo() const;

  void MergeDeferredPropertyKeys(const PendingLayer&);

  // For notifying blink of composited scrolling.
  base::WeakPtr<CompositorScrollCallbacks> scroll_callbacks_;

  bool tracks_raster_invalidations_;
  bool layer_debug_info_enabled_ = false;
  bool should_always_update_on_scroll_ = false;

  UpdateType needs_update_ = UpdateType::kFull;
  UpdateType previous_update_for_testing_ = UpdateType::kNone;

  LCDTextPreference lcd_text_preference_ = LCDTextPreference::kIgnored;
  float device_pixel_ratio_ = 1.f;

  scoped_refptr<cc::Layer> root_layer_;

  HeapVector<SynthesizedClipEntry> synthesized_clip_cache_;

  class OldPendingLayerMatcher;
  PendingLayers pending_layers_;
  HashMap<DOMNodeId, wtf_size_t> canvas_drawable_layer_map_;
  PaintedDeferredPropertyKeys deferred_property_keys_;
  GetCanvasSnapshotCallback get_canvas_snapshot_callback_;

  class Layerizer;

  struct ScrollTranslationInfo {
    bool is_composited = false;
    bool force_main_thread_repaint = false;
  };
  // Scroll translation nodes associated with content or ScrollHitTest that has
  // been encountered during layerization. This includes every kind of scroll
  // translation, include those for composited scrolling and non-composited
  // scrolling (including raster-inducing and main-thread repainted).
  HeapHashMap<Member<const TransformPaintPropertyNode>, ScrollTranslationInfo>
      painted_scroll_translations_;

  // Scroll nodes whose painted scroll ranges (i.e. scrolling contents cull
  // rects) the last layerization result depended on. We'll need a full update
  // if any of these scroll nodes' scrolling contents cull rects change.
  HeapHashSet<Member<const ScrollPaintPropertyNode>> range_dependent_scrolls_;

  friend class PaintArtifactCompositorTest;
};

}  // namespace blink

WTF_ALLOW_INIT_WITH_MEM_FUNCTIONS(
    blink::PaintArtifactCompositor::SynthesizedClipEntry)

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_COMPOSITING_PAINT_ARTIFACT_COMPOSITOR_H_
