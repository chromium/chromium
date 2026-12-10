// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_STACKING_BASELINE_ACCUMULATOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_STACKING_BASELINE_ACCUMULATOR_H_

#include "third_party/blink/renderer/core/layout/grid/grid_layout_utils.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_running_positions.h"
#include "third_party/blink/renderer/platform/fonts/font_baseline.h"

namespace blink {

// Resolves per-track baselines to a single container baseline, preferring
// natural baselines over synthesized ones.
class TrackBaselineResolver {
  STACK_ALLOCATED();

 public:
  enum class BaselineType { kFirst, kLast };

  explicit TrackBaselineResolver(BaselineType type) : type_(type) {}

  static GridLanesRunningPositions::TrackBaseline Compute(
      const LogicalBoxFragment& fragment,
      LayoutUnit block_offset,
      FontBaseline font_baseline,
      std::optional<LayoutUnit> natural_baseline) {
    using TrackBaseline = GridLanesRunningPositions::TrackBaseline;
    if (natural_baseline) {
      return {block_offset + *natural_baseline, TrackBaseline::Type::kNatural};
    }
    return {block_offset + LogicalBoxFragment::SynthesizedBaseline(
                               font_baseline,
                               fragment.GetWritingDirection().IsFlippedLines(),
                               fragment.BlockSize()),
            TrackBaseline::Type::kSynthesized};
  }

  void Accumulate(
      const std::optional<GridLanesRunningPositions::TrackBaseline>& baseline) {
    if (!baseline) {
      return;
    }

    auto& candidate = baseline->IsSynthesized() ? synthesized_ : natural_;
    const LayoutUnit value = baseline->baseline;
    candidate = type_ == BaselineType::kFirst
                    ? std::min(candidate.value_or(value), value)
                    : std::max(candidate.value_or(value), value);
  }

  std::optional<LayoutUnit> Baseline() const {
    return natural_ ? natural_ : synthesized_;
  }

 private:
  const BaselineType type_;
  std::optional<LayoutUnit> natural_;
  std::optional<LayoutUnit> synthesized_;
};

// Handle container baselines in the stacking axis similar to multicolumn
// layout.
class StackingBaselineAccumulator : public BaselineAccumulator {
  STACK_ALLOCATED();

 public:
  explicit StackingBaselineAccumulator(
      GridLanesRunningPositions& running_positions,
      GridTrackSizingDirection grid_axis_direction,
      FontBaseline font_baseline)
      : running_positions_(running_positions),
        grid_axis_direction_(grid_axis_direction),
        font_baseline_(font_baseline),
        first_baseline_(std::nullopt),
        last_baseline_(std::nullopt) {}

  // `item_moved_to_earlier_opening` indicates that dense packing placed this
  // item at a position higher than its original position.
  void Accumulate(const GridItemData& item,
                  const LogicalBoxFragment& fragment,
                  const LayoutUnit block_offset,
                  LayoutUnit item_stacking_position,
                  bool item_moved_to_earlier_opening) override {
    using TrackBaseline = GridLanesRunningPositions::TrackBaseline;
    const auto& span = item.resolved_position.Span(grid_axis_direction_);

    std::optional<TrackBaseline> first_baseline;
    std::optional<TrackBaseline> last_baseline;

    // Select first and last items even when they have no natural baseline.
    for (wtf_size_t track_idx = span.StartLine(); track_idx < span.EndLine();
         ++track_idx) {
      const auto& track_data = running_positions_.GetTrackDataAt(track_idx);

      if (!track_data.first_item_stacking_position ||
          (item_moved_to_earlier_opening &&
           item_stacking_position < *track_data.first_item_stacking_position)) {
        if (!first_baseline) {
          first_baseline = TrackBaselineResolver::Compute(
              fragment, block_offset, font_baseline_, fragment.FirstBaseline());
        }
        running_positions_.SetFirstBaseline(track_idx, item_stacking_position,
                                            *first_baseline);
      }

      if (!track_data.last_item_stacking_position ||
          item_stacking_position >= *track_data.last_item_stacking_position) {
        if (!last_baseline) {
          last_baseline = TrackBaselineResolver::Compute(
              fragment, block_offset, font_baseline_, fragment.LastBaseline());
        }
        running_positions_.SetLastBaseline(track_idx, item_stacking_position,
                                           *last_baseline);
      }
    }
  }

  std::optional<LayoutUnit> FirstBaseline() const override {
    // Take the minimum natural baseline of the first items in each track.
    // Use the minimum synthesized baseline only if none has a natural baseline.
    if (!first_baseline_) {
      TrackBaselineResolver resolver(
          TrackBaselineResolver::BaselineType::kFirst);
      for (wtf_size_t i = 0; i < running_positions_.TrackCount(); ++i) {
        resolver.Accumulate(
            running_positions_.GetTrackDataAt(i).first_baseline);
      }
      first_baseline_ = resolver.Baseline();
    }
    return first_baseline_;
  }

  std::optional<LayoutUnit> LastBaseline() const override {
    // Take the maximum natural baseline of the last items in each track.
    // Use the maximum synthesized baseline only if none has a natural baseline.
    if (!last_baseline_) {
      TrackBaselineResolver resolver(
          TrackBaselineResolver::BaselineType::kLast);
      for (wtf_size_t i = 0; i < running_positions_.TrackCount(); ++i) {
        resolver.Accumulate(running_positions_.GetTrackDataAt(i).last_baseline);
      }
      last_baseline_ = resolver.Baseline();
    }
    return last_baseline_;
  }

 private:
  GridLanesRunningPositions& running_positions_;
  GridTrackSizingDirection grid_axis_direction_;
  FontBaseline font_baseline_;
  mutable std::optional<LayoutUnit> first_baseline_;
  mutable std::optional<LayoutUnit> last_baseline_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_STACKING_BASELINE_ACCUMULATOR_H_
