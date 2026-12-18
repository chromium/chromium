// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/event_timing/interaction_id_tracker.h"

#include <optional>

#include "base/check.h"
#include "base/check_op.h"
#include "base/notreached.h"
// Required by pointer_event_factory.h for inline PointerTarget::Trace.
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/pointer_event_factory.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/performance_timeline_entry_id_generator.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

namespace {

bool IsEventTypeForInteractionId(const AtomicString& type) {
  return type == event_type_names::kPointercancel ||
         type == event_type_names::kContextmenu ||
         type == event_type_names::kPointerdown ||
         type == event_type_names::kPointerup ||
         type == event_type_names::kClick ||
         type == event_type_names::kKeydown ||
         type == event_type_names::kKeypress ||
         type == event_type_names::kKeyup ||
         type == event_type_names::kCompositionstart ||
         type == event_type_names::kCompositionupdate ||
         type == event_type_names::kCompositionend ||
         type == event_type_names::kInput ||
         type == event_type_names::kNavigate ||
         type == event_type_names::kPopstate ||
         type == event_type_names::kHashchange;
}

void SetInteractionId(PerformanceEventTiming* entry,
                      PerformanceTimelineEntryIdInfo id) {
  CHECK(entry);
  entry->SetInteractionIdInfo(id);
}

}  // namespace

InteractionIdTracker::InteractionIdTracker() = default;

InteractionIdTracker::~InteractionIdTracker() = default;

void InteractionIdTracker::TryAssignInteractionId(
    PerformanceEventTiming* entry,
    const PerformanceEventTiming* top_most_entry) {
  CHECK(entry);
  CHECK(!entry->HasInteractionId());

  const AtomicString& event_type = entry->name();
  if (!IsEventTypeForInteractionId(event_type)) {
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  const auto& reporting_info = *entry->GetEventTimingReportingInfo();

  // 1. Composition events and Input events always use the composition handler.
  if (event_type == event_type_names::kCompositionstart ||
      event_type == event_type_names::kCompositionupdate ||
      event_type == event_type_names::kCompositionend ||
      event_type == event_type_names::kInput) {
    HandleCompositionInteraction(entry);
    return;
  }

  // 2. Keyboard events use composition handler if active, else standard
  // keyboard handler.
  if (reporting_info.key_code.has_value()) {
    if (composition_state_ != CompositionState::kNonComposition) {
      HandleCompositionInteraction(entry);
    } else {
      HandleKeyboardInteraction(entry);
    }
    return;
  }

  // 3. Pointer and Click events always use the pointer handler, even if the
  // click results from a keyboard interaction, for example.
  if (reporting_info.pointer_id.has_value() ||
      event_type == event_type_names::kClick) {
    HandlePointerInteraction(entry, top_most_entry);
    return;
  }

  // 4. Navigate, Popstate, and Hashchange events use the navigate handler.
  if (event_type == event_type_names::kNavigate ||
      event_type == event_type_names::kPopstate ||
      event_type == event_type_names::kHashchange) {
    HandleNavigationInteraction(entry, top_most_entry);
    return;
  }

  // All known events and dispatch flows should be handled by one of the
  // pathways above.
  NOTREACHED();
}

void InteractionIdTracker::HandleKeyboardInteraction(
    PerformanceEventTiming* entry) {
  CHECK(entry);
  const AtomicString& event_type = entry->name();
  const int key_code = entry->GetEventTimingReportingInfo()->key_code.value();

  PerformanceTimelineEntryIdInfo interaction_id_for_keycode =
      PerformanceTimelineEntryIdInfo::kNone;

  if (event_type == event_type_names::kKeydown) {
    interaction_id_for_keycode = AssignNewKeyboardInteractionId(key_code);
    SetInteractionId(entry, interaction_id_for_keycode);
    return;
  }

  auto it = keycode_to_interactionid_.find(key_code);
  if (it != keycode_to_interactionid_.end()) {
    interaction_id_for_keycode = it->value;
  }

  // At this point, |keydown_interaction_id| may still be |kNone| if there was
  // no recent |keydown| for this keyCode.  We can unconditionally assign to the
  // next key events to match this interactionId (none or not-none).

  if (event_type == event_type_names::kKeyup) {
    SetInteractionId(entry, interaction_id_for_keycode);
    // Clear the keycode map, but not |last_keydown_interaction_id_|, because
    // a click event may follow with |kReservedNonPointerId| and the only way
    // to match is using the most recent keydown event.
    if (it != keycode_to_interactionid_.end()) {
      keycode_to_interactionid_.erase(it);
    }
    return;
  }

  if (event_type == event_type_names::kKeypress) {
    // TODO(crbug.com/490481909): This is needed because keypress events always
    // use the uppercase version of the keycode. The `keycode_to_interactionid_`
    // should be changed to use the physical key.
    if (last_keydown_interaction_id_) {
      interaction_id_for_keycode = *last_keydown_interaction_id_;
    }
    SetInteractionId(entry, interaction_id_for_keycode);
    return;
  }

  // All known events and dispatch flows should be handled by one of the
  // pathways above.
  NOTREACHED();
}

void InteractionIdTracker::HandleNavigationInteraction(
    PerformanceEventTiming* entry,
    const PerformanceEventTiming* top_most_entry) {
  CHECK(entry);
  const AtomicString& event_type = entry->name();

  // We expect to observe a `navigate` event for every new user initiated same
  // document navigation (see some exceptions, below, with popstate event).
  //
  // Three things may follow:
  // - Navigation is *not* intercepted, and default actions continue
  // - Navigation is intercepted, and committed synchronously
  // - Navigation is intercepted, and committed async (precommit handler)
  //
  // For either synchronous case, we save `last_navigate_interaction_id_` here
  // right now at dispatch time (for any subsequent popstate/hashchange events).
  // For async commit, we expect a call to `WillNavigateEventCommitNow()`.
  if (event_type == event_type_names::kNavigate) {
    // If this navigation related event is perfectly nested inside another
    // interaction we simply reuse its interactionId (e.g. clicks).
    if (top_most_entry && top_most_entry->IsInteraction()) {
      SetInteractionId(entry, *top_most_entry->GetInteractionIdInfo());
    } else {
      SetInteractionId(entry, AssignNewNavigationInteractionId());
    }
    last_navigate_interaction_id_ = *entry->GetInteractionIdInfo();
    return;
  }

  // `popstate` and `hashchange` events *usually* come immediately after a
  // `navigate` event, and so will reuse its interaction id.  However, they may
  // not (e.g. because the Navigation API is disabled in the document, like an
  // initial empty document or opaque origin). See
  // `NavigationApi::HasEntriesAndEventsDisabled()`.  In such cases, we don't
  // measure these at all.
  // Note about `hashchange` specifically: this event is enqueued into a
  // separate task for dispatch.  This means it is possible to have multiple
  // same document navigations in a row that enqueue multiple `hashchange`
  // events, and thus the committed navigation (interactionID, and document URL)
  // can already have changed. Today, this also causes such delayed events to
  // share the same final interactionId, rather than sharing the id of the
  // original navigate event.
  if (event_type == event_type_names::kPopstate ||
      event_type == event_type_names::kHashchange) {
    if (last_navigate_interaction_id_ ==
        PerformanceTimelineEntryIdInfo::kNone) {
      // If we don't have a navigation id, check if we are perfectly nested
      // within another interaction event, in case this is triggered by a click.
      if (top_most_entry && top_most_entry->IsInteraction()) {
        last_navigate_interaction_id_ = *top_most_entry->GetInteractionIdInfo();
      }
      // Rare: Otherwise, we leave the last navigate interaction id |kNone|.
      // We don't need to report these events in this trailing cases.
    }
    SetInteractionId(entry, last_navigate_interaction_id_);
    return;
  }

  NOTREACHED();
}

PerformanceTimelineEntryIdInfo
InteractionIdTracker::AssignNewNavigationInteractionId() {
  navigation_interaction_count_++;
  return interaction_id_generator_.IncrementId();
}

void InteractionIdTracker::HandleCompositionInteraction(
    PerformanceEventTiming* entry) {
  CHECK(entry);
  const AtomicString& event_type = entry->name();

  // If we aren't already in composition mode, event must be compositionstart.
  if (composition_state_ == CompositionState::kNonComposition &&
      event_type != event_type_names::kCompositionstart) {
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  if (event_type == event_type_names::kCompositionstart) {
    // Apparently we can get multiple compositionstart in some tests.
    // This seems to happen when you move the IME input to another part of
    // layout, so maybe compositionstart without compositionend is a type of
    // "restart" notification.
    // The state machine supports this, just don't expect to CHECK() the current
    // composition state.
    composition_state_ = CompositionState::kCompositionActive;
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  // TODO(crbug.com/491152223): Handling these two events before the
  // |kCompositionEndOnKeyup| case below matters, because these two events will
  // not have a |key_code| and should not go to |HandleKeyboardInteraction|.
  // Ideally, we replace the need to handle these and just use the |isComposing|
  // property of events directly.
  if (event_type == event_type_names::kCompositionupdate) {
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }
  if (event_type == event_type_names::kCompositionend) {
    composition_state_ = CompositionState::kCompositionEndOnKeyup;
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  // Immediately after compositionend we treat the next input & keyup as the
  // last composition related events-- otherwise we reset to non-composition
  // mode, and move to the keyboard handler.
  if (composition_state_ == CompositionState::kCompositionEndOnKeyup &&
      event_type != event_type_names::kInput &&
      event_type != event_type_names::kKeyup) {
    composition_state_ = CompositionState::kNonComposition;
    CHECK(entry->GetEventTimingReportingInfo()->key_code.has_value());
    HandleKeyboardInteraction(entry);
    return;
  }

  if (event_type == event_type_names::kKeydown) {
    CHECK_EQ(composition_state_, CompositionState::kCompositionActive);
    last_keydown_interaction_id_ = AssignNewKeyboardInteractionId(
        entry->GetEventTimingReportingInfo()->key_code.value());
    SetInteractionId(entry, *last_keydown_interaction_id_);
    return;
  }

  if (event_type == event_type_names::kKeypress) {
    CHECK_EQ(composition_state_, CompositionState::kCompositionActive);
    SetInteractionId(entry, interaction_id_generator_.GetValue());
    return;
  }

  if (event_type == event_type_names::kKeyup) {
    // This should be equivalent to `last_keydown_interaction_id_` but input
    // events currently clear this value.
    SetInteractionId(entry, interaction_id_generator_.GetValue());
    if (composition_state_ == CompositionState::kCompositionEndOnKeyup) {
      composition_state_ = CompositionState::kNonComposition;
    }
    last_keydown_interaction_id_ = std::nullopt;
    return;
  }

  if (event_type == event_type_names::kInput) {
    if (last_keydown_interaction_id_) {
      SetInteractionId(entry, *last_keydown_interaction_id_);
    } else {
      SetInteractionId(entry, interaction_id_generator_.IncrementId());
    }
    last_keydown_interaction_id_ = std::nullopt;
    return;
  }

  // All known events and dispatch flows should be handled by one of the
  // pathways above.
  NOTREACHED();
}

void InteractionIdTracker::HandlePointerInteraction(
    PerformanceEventTiming* entry,
    const PerformanceEventTiming* top_most_entry) {
  CHECK(entry);
  const AtomicString& event_type = entry->name();

  const std::optional<PointerId> opt_pointer_id =
      entry->GetEventTimingReportingInfo()->pointer_id;
  CHECK(opt_pointer_id.has_value());
  PointerId pointer_id = *opt_pointer_id;

  PerformanceEventTiming* pending_pointerdown_entry = nullptr;
  std::optional<PerformanceTimelineEntryIdInfo> interaction_id_for_pointerid;

  // Per spec, only contextmenu and click events triggered by keyboard can have
  // |kReservedNonPointerId| pointerid value-- and so they cannot be in the map.
  // But we cannot do lookup in the map for -1, since that is a reserved value.
  if (pointer_id != PointerEventFactory::kReservedNonPointerId) {
    if (auto it = pending_pointerdown_entries_.find(pointer_id);
        it != pending_pointerdown_entries_.end()) {
      // Found a pending pointerdown.  We cannot have a known interaction id for
      // this pointer id in our map.
      CHECK(!pointerid_to_interactionid_.Contains(pointer_id));
      pending_pointerdown_entry = it->value.Get();
    } else if (auto id_it = pointerid_to_interactionid_.find(pointer_id);
               id_it != pointerid_to_interactionid_.end()) {
      // We no longer have a pending pointerdown, but we do have a known
      // interaction id for this pointer id in our map.
      interaction_id_for_pointerid = id_it->value;
    }
  }

  if (event_type == event_type_names::kPointerdown) {
    if (pending_pointerdown_entry) {
      // "Cancel" any pending pointerdown for this same pointer id.
      SetInteractionId(pending_pointerdown_entry,
                       PerformanceTimelineEntryIdInfo::kNone);
    }
    CHECK(pointer_id != PointerEventFactory::kReservedNonPointerId);
    pending_pointerdown_entries_.Set(pointer_id, entry);
    pointerid_to_interactionid_.erase(pointer_id);
    return;
  }

  if (event_type == event_type_names::kPointerup) {
    if (pending_pointerdown_entry) {
      interaction_id_for_pointerid = AssignNewPointerInteractionId(pointer_id);
      SetInteractionId(pending_pointerdown_entry,
                       *interaction_id_for_pointerid);
      pending_pointerdown_entries_.erase(pointer_id);
    }
    // Pointerup without Pointerdown gets 0 id.
    SetInteractionId(entry, interaction_id_for_pointerid.value_or(
                                PerformanceTimelineEntryIdInfo::kNone));
    return;
  }

  if (event_type == event_type_names::kContextmenu) {
    if (pending_pointerdown_entry) {
      interaction_id_for_pointerid = AssignNewPointerInteractionId(pointer_id);
      SetInteractionId(pending_pointerdown_entry,
                       *interaction_id_for_pointerid);
      pending_pointerdown_entries_.erase(pointer_id);
    }
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  if (event_type == event_type_names::kClick) {
    // Uncommon: Non-pointer click events (keyboard or accessibility devices).
    if (pointer_id == PointerEventFactory::kReservedNonPointerId &&
        last_keydown_interaction_id_) {
      SetInteractionId(entry, *last_keydown_interaction_id_);
      last_keydown_interaction_id_ = std::nullopt;
      return;
    }
    // Common: Pointer click following pointer events.
    if (interaction_id_for_pointerid) {
      SetInteractionId(entry, *interaction_id_for_pointerid);
      pointerid_to_interactionid_.erase(pointer_id);
      return;
    }
    // Very Rare: Pointerdown -> Click without pointerup.
    if (pending_pointerdown_entry) {
      interaction_id_for_pointerid = AssignNewPointerInteractionId(pointer_id);
      SetInteractionId(pending_pointerdown_entry,
                       *interaction_id_for_pointerid);
      SetInteractionId(entry, *interaction_id_for_pointerid);
      pending_pointerdown_entries_.erase(pointer_id);
      return;
    }
    // Uncommon: Click event is nested in another click event. This happens when
    // clicking on the label of a labeled form control, which forwards the event
    // to the control. This gets an id of 0. Note: the duration is also
    // attributed to the outermost event.
    if (top_most_entry && top_most_entry->IsInteraction() &&
        top_most_entry->name() == event_type_names::kClick) {
      SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
      return;
    }
    // Uncommon: Click event all on its own. Still gets a new id.
    SetInteractionId(entry, interaction_id_generator_.IncrementId());
    return;
  }

  if (event_type == event_type_names::kPointercancel) {
    if (pending_pointerdown_entry) {
      SetInteractionId(pending_pointerdown_entry,
                       PerformanceTimelineEntryIdInfo::kNone);
      pending_pointerdown_entries_.erase(pointer_id);
    }
    // We erase this here, but a pointerup will follow.  It will get id of 0,
    // so its fine, but we could also just leave this in the map.
    pointerid_to_interactionid_.erase(pointer_id);
    SetInteractionId(entry, PerformanceTimelineEntryIdInfo::kNone);
    return;
  }

  // All known events and dispatch flows should be handled by one of the
  // pathways above.
  NOTREACHED();
}

PerformanceTimelineEntryIdInfo
InteractionIdTracker::AssignNewKeyboardInteractionId(int key_code) {
  PerformanceTimelineEntryIdInfo id = interaction_id_generator_.IncrementId();
  keycode_to_interactionid_.Set(key_code, id);
  last_keydown_interaction_id_ = id;
  return id;
}

PerformanceTimelineEntryIdInfo
InteractionIdTracker::AssignNewPointerInteractionId(PointerId pointer_id) {
  PerformanceTimelineEntryIdInfo id = interaction_id_generator_.IncrementId();
  pointerid_to_interactionid_.Set(pointer_id, id);
  return id;
}

void InteractionIdTracker::CommitAllPendingPointerdowns() {
  for (auto& entry : pending_pointerdown_entries_.Values()) {
    PointerId pointer_id =
        entry->GetEventTimingReportingInfo()->pointer_id.value();
    SetInteractionId(entry, AssignNewPointerInteractionId(pointer_id));
  }
  // This leaves all the known pointerid -> interactionid in the map of ids.
  // Arguably, if we are forcing / flushing all of these, we could also drop
  // all those values instead.
  pending_pointerdown_entries_.clear();
}

void InteractionIdTracker::FlushAllEvents() {
  CommitAllPendingPointerdowns();
  composition_state_ = CompositionState::kNonComposition;
  keycode_to_interactionid_.clear();
  pointerid_to_interactionid_.clear();
  last_keydown_interaction_id_ = std::nullopt;
  last_navigate_interaction_id_ = PerformanceTimelineEntryIdInfo::kNone;
}

uint64_t InteractionIdTracker::GetInteractionCount() const {
  // The generator starts at non_web_exposed_id = 1 and calls IncrementId()
  // before assigning the ID to each new interaction so that GetValue() always
  // reflects the most recent interaction ID (used in composition events).
  // Therefore, the total number of interactions is the current ordinal minus 1
  // because the initial generator value is skipped.
  // TODO(crbug.com/488319885): Stop relying on the global GetValue() in
  // composition handling by simplifying the state machine. Then, we won't have
  // to skip using the initial InteractionId, by treating the generator as
  // producing the *next* value, rather than holding the *current* value, which
  // is what it is designed for.
  auto interaction_count =
      interaction_id_generator_.GetValue().non_web_exposed_id - 1;
  if (!RuntimeEnabledFeatures::NavigationEventTimingEnabled()) {
    interaction_count -= navigation_interaction_count_;
  }
  return interaction_count;
}

void InteractionIdTracker::Trace(Visitor* visitor) const {
  visitor->Trace(pending_pointerdown_entries_);
}

}  // namespace blink
