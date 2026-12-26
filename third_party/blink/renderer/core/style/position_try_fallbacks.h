// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_POSITION_TRY_FALLBACKS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_POSITION_TRY_FALLBACKS_H_

#include <array>

#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/position_area.h"
#include "third_party/blink/renderer/core/style/scoped_css_name.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"

namespace blink {

// https://drafts.csswg.org/css-anchor-position-1/#typedef-position-try-fallbacks-try-tactic
//
// Note that we have to preserve the individual "flips"
// in the order they were specified. Each of the five flips (flip-block,
// flip-inline, flip-start, flip-x and flip-y) can be specified once.
using TryTacticList = std::array<TryTactic, 5>;

static inline constexpr TryTacticList kNoTryTactics = {
    TryTactic::kNone, TryTactic::kNone, TryTactic::kNone, TryTactic::kNone,
    TryTactic::kNone};

// TryTacticList has one slot for each tactic except kNone. Make it bigger when
// a new tactic is added.
static_assert(kNoTryTactics.size() == static_cast<size_t>(TryTactic::kMaxValue),
              "TryTacticList needs room for every tactic except kNone");

class CORE_EXPORT PositionTryFallback {
  DISALLOW_NEW();

 public:
  PositionTryFallback() = default;
  PositionTryFallback(const ScopedCSSName* name, TryTacticList tactic_list)
      : position_try_name_(name), tactic_list_(tactic_list) {}
  explicit PositionTryFallback(PositionArea position_area)
      : tactic_list_(kNoTryTactics), position_area_(position_area) {}

  const TryTacticList& GetTryTactic() const { return tactic_list_; }
  const ScopedCSSName* GetPositionTryName() const { return position_try_name_; }
  const PositionArea& GetPositionArea() const { return position_area_; }

  bool operator==(const PositionTryFallback& other) const;

  // Returns true if this fallback matches 'other' for anchored(fallback)
  // container queries. This differs from operator== in that this method handles
  // tree-scoped names per spec, and does not require the TreeScopes to be the
  // same when matching @position-try names.
  bool Matches(const PositionTryFallback& other) const;

  bool IsNone() const {
    return !position_try_name_ && tactic_list_[0] == TryTactic::kNone &&
           position_area_.IsNone();
  }
  void Trace(Visitor* visitor) const;

 private:
  Member<const ScopedCSSName> position_try_name_;
  TryTacticList tactic_list_ = kNoTryTactics;
  PositionArea position_area_;
};

class CORE_EXPORT PositionTryFallbacks
    : public GarbageCollected<PositionTryFallbacks> {
 public:
  PositionTryFallbacks(HeapVector<PositionTryFallback> fallbacks)
      : fallbacks_(std::move(fallbacks)) {}

  const HeapVector<PositionTryFallback>& GetFallbacks() const {
    return fallbacks_;
  }
  bool operator==(const PositionTryFallbacks& other) const;
  // Returns true if at least one option refers to at least one name in the
  // passed in 'names' set.
  bool HasPositionTryName(const HashSet<AtomicString>& names) const;
  void Trace(Visitor* visitor) const;

 private:
  HeapVector<PositionTryFallback> fallbacks_;
};

template <>
struct VectorTraits<PositionTryFallback>
    : VectorTraitsBase<PositionTryFallback> {
  static const bool kCanClearUnusedSlotsWithMemset = true;
  static const bool kCanInitializeWithMemset = true;
  static const bool kCanMoveWithMemcpy = true;
  static const bool kCanTraceConcurrently = true;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_STYLE_POSITION_TRY_FALLBACKS_H_
