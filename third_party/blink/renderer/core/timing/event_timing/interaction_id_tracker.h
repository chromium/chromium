// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_INTERACTION_ID_TRACKER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_INTERACTION_ID_TRACKER_H_

#include <cstdint>
#include <optional>

#include "third_party/blink/public/common/input/pointer_id.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"

namespace blink {

class PerformanceEventTiming;

// InteractionIdTracker manages the lifecycle of logical user interactions by
// grouping related discrete DOM events (e.g. pointerdown, pointerup, click)
// and assigning them a shared interactionId.
class CORE_EXPORT InteractionIdTracker
    : public GarbageCollected<InteractionIdTracker> {
 public:
  InteractionIdTracker();
  ~InteractionIdTracker();

  // Assigns an interactionId to the entry based on current interaction state.
  // This is called during the processing phase of an event. `entry` must not
  // be null. `top_most_entry` is the outermost currently-active event timing
  // entry (if any), used for grouping nested events. Note that for some
  // entries, specifically pointerdown, the ID cannot be assigned right away
  // and will be assigned when a subsequent pointerup, pointercancel,
  // contextmenu, or click (etc) occurs.
  void TryAssignInteractionId(PerformanceEventTiming* entry,
                              const PerformanceEventTiming* top_most_entry);

  void FlushAllEvents();
  uint64_t GetInteractionCount() const;

  // The `navigate` event dispatches during a pre-commit phase of navigations
  // and can defer actual commit until a promise resolves.
  // `popstate` and `hashchange` will not dispatch until this deferred commit.
  // This method is called from `NavigateEvent::CommitNow` to restore a navigate
  // events' interaction id when this happens.
  // The secondary value for this is to reset `last_navigate_interaction_id_`
  // every time a non userInitiated navigation is committed.  Though we
  // shouldn't observe those event timings, anyway.
  void WillNavigateEventCommitNow(PerformanceTimelineEntryIdInfo id) {
    last_navigate_interaction_id_ = id;
  }

  void Trace(Visitor*) const;

 private:
  // Categorical handlers for different interaction types.
  void HandleKeyboardInteraction(PerformanceEventTiming* entry);
  void HandlePointerInteraction(PerformanceEventTiming* entry,
                                const PerformanceEventTiming* top_most_entry);
  void HandleNavigationInteraction(
      PerformanceEventTiming* entry,
      const PerformanceEventTiming* top_most_entry);
  void HandleCompositionInteraction(PerformanceEventTiming* entry);

  // ID Management
  // Assigns a new interaction ID for a keyboard interaction and updates the
  // associated maps. Returns the new ID.
  PerformanceTimelineEntryIdInfo AssignNewKeyboardInteractionId(int key_code);
  // Assigns a new interaction ID for a pointer interaction and updates the
  // associated maps. Returns the new ID.
  PerformanceTimelineEntryIdInfo AssignNewPointerInteractionId(
      PointerId pointer_id);
  // Assigns a new interaction ID for a navigation interaction and updates the
  // associated maps. Returns the new ID.
  PerformanceTimelineEntryIdInfo AssignNewNavigationInteractionId();

  void CommitAllPendingPointerdowns();

  // Keyboard and Composition State
  enum class CompositionState : uint8_t {
    // Not in an active IME composition.
    kNonComposition,
    // Inside an active IME composition (after compositionstart).
    kCompositionActive,
    // compositionend received; the trailing input and keyup still belong to
    // the composition before returning to kNonComposition.
    kCompositionEndOnKeyup,
  };

  // Matches the `keyCode()` return type, widened to 64 bits so that arbitrary
  // `int` values (including `INT_MAX` and `INT_MAX - 1`) cannot collide with
  // the `IntWithZeroKeyHashTraits` empty/deleted sentinel keys.
  using KeydownKeyType = int64_t;
  static_assert(sizeof(int) < sizeof(KeydownKeyType));
  // Map from keyCodes to the last keydown interaction ID.
  HashMap<KeydownKeyType,
          PerformanceTimelineEntryIdInfo,
          IntWithZeroKeyHashTraits<KeydownKeyType>>
      keycode_to_interactionid_;

  // During non-composition or for simulated clicks, we sometimes just match to
  // most recent keydown.
  //
  // TODO(crbug.com/490481909): This is also used to assign the interaction id
  // for (non-composition) keypress events. Those should be able to use
  // `keycode_to_interactionid_`, but keypress events always use the uppercase
  // version of the keycode, so there can be a mismatch. This map should be
  // changed to use the physical key.
  std::optional<PerformanceTimelineEntryIdInfo> last_keydown_interaction_id_;

  // Popstate and hashchange events can reuse the most recent navigate
  // interaction ID.  This value is updated with each new navigation that is
  // started (for sync commit), and updated when that navigation is actually
  // committed (for deferred commit).
  PerformanceTimelineEntryIdInfo last_navigate_interaction_id_ =
      PerformanceTimelineEntryIdInfo::kNone;

  // Ideally this type would be `PointerID` type, but that is signed value and
  // might take on -1 (for |kReservedNonPointerId|) or
  // std::numeric_limits<int>::max() (for |kMousePointerId|), so we cannot use
  // PointerID as the map key.  Using 64bit values to accommodate this, but it
  // may be possible to just carefully handle these special values.
  // Same solution as |PointerEventFactory::pointer_id_to_attributes_|.
  // Unfortunate.
  using PointerDownKeyType = int64_t;
  // Map from pointerId to the pending pointerdown event entry. Entries are
  // moved from here to the `pointerdown_ids_` map once the interaction ID is
  // assigned.
  HeapHashMap<PointerDownKeyType,
              Member<PerformanceEventTiming>,
              IntWithZeroKeyHashTraits<PointerDownKeyType>>
      pending_pointerdown_entries_;

  // Map from pointerId to the assigned interaction ID of the last pointerdown.
  // This is used to ensure subsequent events in the same interaction (e.g.
  // pointerup, click) get the same ID. Entries are removed once the
  // interaction is considered complete (on click or pointercancel).
  HashMap<PointerDownKeyType,
          PerformanceTimelineEntryIdInfo,
          IntWithZeroKeyHashTraits<PointerDownKeyType>>
      pointerid_to_interactionid_;

  PerformanceTimelineEntryIdGenerator interaction_id_generator_;

  uint32_t navigation_interaction_count_ = 0;
  CompositionState composition_state_ = CompositionState::kNonComposition;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_INTERACTION_ID_TRACKER_H_
