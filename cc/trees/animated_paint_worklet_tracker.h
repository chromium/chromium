// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_TREES_ANIMATED_PAINT_WORKLET_TRACKER_H_
#define CC_TREES_ANIMATED_PAINT_WORKLET_TRACKER_H_

#include <memory>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/scoped_refptr.h"
#include "cc/cc_export.h"
#include "cc/paint/discardable_image_map.h"
#include "cc/paint/element_id.h"
#include "cc/paint/paint_worklet_input.h"

namespace cc {

// AnimatedPaintWorkletTracker is responsible for managing the state needed to
// hook up the compositor animation system to PaintWorklets. This allows a
// PaintWorklet to be animated (i.e. have its input values changed) entirely on
// the compositor without requiring a main frame commit.
//
// This class tracks all properties that any PaintWorklet depends on, whether or
// not they are animated by the compositor.
//
// At the current time only custom properties are supported.
class CC_EXPORT AnimatedPaintWorkletTracker {
 public:
  AnimatedPaintWorkletTracker();
  AnimatedPaintWorkletTracker(const AnimatedPaintWorkletTracker&) = delete;
  AnimatedPaintWorkletTracker& operator=(const AnimatedPaintWorkletTracker&) =
      delete;
  ~AnimatedPaintWorkletTracker();

  using PropertyKey = PaintWorkletInput::PropertyKey;
  using PropertyValue = PaintWorkletInput::PropertyValue;
  typedef std::pair<PropertyValue, PropertyValue> PropertyChange;
  typedef base::flat_map<PropertyKey, PropertyChange> PropertyChangeMap;

  // Update the |input_properties_| map, which is a map from a property to all
  // picture layers that have a PaintWorkletInput that depends on the property.
  void UpdatePaintWorkletInputProperties(
      const std::vector<DiscardableImageMap::PaintWorkletInputWithImageId>&
          inputs);

  // Called when the value of a property is changed by the CC animation system.
  // Responsible for updating the property value in |input_properties_|, and
  // marking any relevant PaintWorkletInputs as needs-invalidation. Passing an
  // empty PropertyValue explicitly resets the tracked value (e.g., when a
  // compositor animation is cancelled after main-thread acknowledgement or
  // rewound out of its active interval) so the PaintWorklet falls back to the
  // main thread value.
  void OnCustomPropertyMutated(PropertyKey property_key,
                               PropertyValue property_value);

  // Resets dirty state on all properties that were mutated during a preceding
  // animation update.
  PropertyChangeMap TakeAndResetAnimatedProperties();

  // Given a property, return its latest animated value if the property has been
  // mutated and not reset. Otherwise return a PropertyValue with no value.
  PropertyValue GetPropertyAnimationValue(const PropertyKey& key) const;

  // Called right after Blink commit, clears entries in |input_properties_| that
  // are no longer referenced by any PaintWorkletInput on the sync tree.
  void ClearUnusedInputProperties(base::flat_set<PropertyKey> used_properties);

  bool HasInputPropertiesAnimatedOnImpl() const;

 private:
  // PropertyState contains the state we track for each property that any
  // PaintWorklet depends on. This consists of:
  //
  //   1. The latest animation value if this property has been animated and is
  //      not independently tracked by property trees (i.e. opacity).
  //
  //   2. The previously applied animation value, used to compute change pairs
  //      for PaintWorklet invalidation.
  struct PropertyState {
    PropertyState();
    explicit PropertyState(PropertyValue value);
    PropertyState(const PropertyState&);
    ~PropertyState();

    // The latest value written by CC animations (or empty before the first tick
    // or after an explicit reset). Preserved across commits until a compositor
    // animation explicitly resets or overwrites it, or until no PaintWorklet
    // references the property.
    PropertyValue animation_value;
    // The value last observed by TakeAndResetAnimatedProperties(), matching any
    // cached PaintRecords on the tree.
    PropertyValue last_animation_value;
  };

  // The set of input properties managed by AnimatedPaintWorkletTracker.
  base::flat_map<PropertyKey, PropertyState> input_properties_;

  // Tracks the set of input properties that were invalidated by an animation
  // in the current frame. These are used to invalidate the relevant
  // PaintWorklets after either an impl side invalidation or commit, so that
  // they will be repainted. The set is emptied once all paint worklets have
  // been invalidated.
  base::flat_set<PropertyKey> input_properties_animated_on_impl_;
};

}  // namespace cc

#endif  // CC_TREES_ANIMATED_PAINT_WORKLET_TRACKER_H_
