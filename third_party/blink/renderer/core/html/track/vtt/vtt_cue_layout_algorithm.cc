// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue_layout_algorithm.h"

#include <math.h>

#include <algorithm>

#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/media/media_controls.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue_box.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/layout_inline.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace blink {

namespace {

// We use this helper to make sure all (bounding) boxes used for comparisons
// are relative to the same coordinate space. If we didn't the (bounding) boxes
// could be affect by transforms on an ancestor et.c, which could yield
// incorrect results.
gfx::Rect BorderBoxRelativeToAncestor(const LayoutBox& box,
                                      const LayoutBoxModelObject& ancestor) {
  PhysicalRect border_box = box.PhysicalBorderBoxRect();
  // We pass UseTransforms here primarily because we use a transform for
  // non-snap-to-lines positioning (see vtt_cue.cc.)
  return ToEnclosingRect(box.LocalToAncestorRect(border_box, &ancestor));
}

gfx::Rect ComputeControlsRect(const LayoutObject& container) {
  // Determine the area covered by the media controls, if any. Author CSS on
  // ::-webkit-media-text-track-container (e.g. `column-count`) can insert
  // anonymous layout wrappers such as LayoutFlowThread between VTTCueBox and
  // HTMLMediaElement, so walk up the layout tree to find the owning media
  // element instead of assuming `container.Parent()` is the media element.
  HTMLMediaElement* media_element = nullptr;
  for (const LayoutObject* ancestor = &container; ancestor;
       ancestor = ancestor->Parent()) {
    media_element = DynamicTo<HTMLMediaElement>(ancestor->GetNode());
    if (media_element) {
      break;
    }
  }
  if (!media_element) {
    return gfx::Rect();
  }

  MediaControls* controls = media_element->GetMediaControls();
  if (!controls || !controls->ContainerLayoutObject())
    return gfx::Rect();

  // Only a part of the media controls is used for overlap avoidance.
  const auto* button_panel_layout_object = controls->ButtonPanelLayoutObject();
  const auto* timeline_layout_object = controls->TimelineLayoutObject();

  if (!button_panel_layout_object || !button_panel_layout_object->IsBox() ||
      !timeline_layout_object || !timeline_layout_object->IsBox()) {
    return gfx::Rect();
  }

  const auto& container_box = *To<LayoutBox>(controls->ContainerLayoutObject());
  gfx::Rect button_panel_box = BorderBoxRelativeToAncestor(
      To<LayoutBox>(*button_panel_layout_object), container_box);
  gfx::Rect timeline_box = BorderBoxRelativeToAncestor(
      To<LayoutBox>(*timeline_layout_object), container_box);

  button_panel_box.Union(timeline_box);
  return button_panel_box;
}

}  // namespace

VttCueLayoutAlgorithm::VttCueLayoutAlgorithm(VTTCueBox& cue)
    : cue_(cue), snap_to_lines_position_(cue.SnapToLinesPosition()) {}

void VttCueLayoutAlgorithm::Layout() {
  if (cue_.IsAdjusted() || !cue_.GetLayoutBox())
    return;

  // https://w3c.github.io/webvtt/#apply-webvtt-cue-settings
  // 10. Adjust the positions of boxes according to the appropriate steps
  // from the following list:
  if (isfinite(snap_to_lines_position_)) {
    // ↪ If cue's WebVTT cue snap-to-lines flag is true
    AdjustPositionWithSnapToLines();
  } else {
    // ↪ If cue's WebVTT cue snap-to-lines flag is false
    AdjustPositionWithoutSnapToLines();
  }
}

// static
PhysicalSize VttCueLayoutAlgorithm::FirstInlineBoxSize(
    const LayoutBox& cue_box) {
  InlineCursor cursor(To<LayoutBlockFlow>(cue_box));
  // Avoid NOTREACHED() in MoveToFirstLine(). See crbug.com/514956430.
  if (!cursor.HasRoot()) {
    return {};
  }
  cursor.MoveToFirstLine();
  if (cursor.IsNull())
    return {};
  // The snap-to-lines step is the first line box size, per spec step 2:
  // https://w3c.github.io/webvtt/#apply-webvtt-cue-settings
  //
  // For a single-line cue this equals the VTTCueBox border-box height; for
  // wrapped cues the border box is the sum of all line boxes and the overlap
  // loop will advance by one line at a time. Stepping by this value places
  // adjacent single-line cues exactly touching - which
  // PhysicalRect::Intersects() treats as non-overlapping (it requires a
  // non-zero intersection area). N single-line cues of line-height H therefore
  // pack into exactly H*N pixels without gaps or false overlaps.
  //
  // The VTTCueBackgroundBox kBox fragment may be taller than the line box on
  // some platforms (e.g. font-metrics ink overflow on Linux), but it is an
  // inline element whose block-axis contribution to the line box is its
  // line-height, not its border-box height. Using the kBox size as the step
  // would leave gaps between cues and prevent the maximum number of cues from
  // fitting in the rendering area.
#if DCHECK_IS_ON()
  // The equality "first line box == visual cue row height" holds only while
  // VTTCueBackgroundBox is a non-atomic inline. If the UA style ever makes it
  // an atomic inline (e.g. inline-block), its border box could grow past the
  // line box and adjacent cues would visually overlap at this step size.
  // (Author CSS can still trigger inline-block adjustment when an orthogonal
  // writing-mode is forced on the parent VTTCueBox.)
  if (const LayoutObject* background = cue_box.SlowFirstChild()) {
    DCHECK(!IsA<VTTCueBackgroundBox>(background->GetNode()) ||
           background->IsLayoutInline() ||
           background->Style().GetWritingMode() !=
               cue_box.Style().GetWritingMode());
  }
#endif
  return cursor.CurrentItem()->Size();
}

LayoutUnit VttCueLayoutAlgorithm::ComputeInitialPositionAdjustment(
    LayoutUnit max_dimension,
    const gfx::Rect& controls_rect) {
  DCHECK(isfinite(snap_to_lines_position_));

  // 4. Let line be cue's computed line.
  // 5. Round line to an integer by adding 0.5 and then flooring it.
  float line = floorf(snap_to_lines_position_ + 0.5f);

  // 6. Vertical Growing Left: Add one to line then negate it.
  const auto& cue_box = *cue_.GetLayoutBox();
  if (cue_box.HasFlippedBlocksWritingMode())
    line = -(line + 1);

  // 7. Let position be the result of multiplying step and line offset.
  LayoutUnit position(step_ * line);

  // 8. Vertical Growing Left: Decrease position by the width of the
  // bounding box of the boxes in boxes, then increase position by step.
  if (cue_box.HasFlippedBlocksWritingMode()) {
    position -= cue_box.StitchedSize().width;
    position += step_;
  }

  // 9. If line is less than zero then increase position by max dimension,
  // and negate step.
  if (line < 0) {
    position += max_dimension;
    step_ = -step_;
    if (cue_box.IsHorizontalWritingMode())
      position -= controls_rect.height();
  } else {
    // https://www.w3.org/TR/2017/WD-webvtt1-20170808/#apply-webvtt-cue-settings
    // 11.11. Otherwise, increase position by margin.
    position += margin_;
  }
  return position;
}

// CueBoundingBox() does not return the geometry from LayoutBox as is because
// the resultant rectangle should be:
// - Based on the latest adjusted position even before the box is laid out.
// - Based on the initial position without adjustment if the function is
//   called just after style-recalc.
//
// The exact (LayoutUnit) geometry is returned rather than an enclosing pixel
// rectangle. Pixel-enclosing rounding would inflate the boxes so that cues
// which are exactly adjacent (which is the common case: cues are placed at
// whole multiples of `step_`, the cue line height) would be reported as
// overlapping, incorrectly triggering the overlap-avoidance loop.
//
// static
PhysicalRect VttCueLayoutAlgorithm::CueBoundingBox(const LayoutBox& cue_box) {
  const LayoutBox* container = cue_box.ContainingBlock();
  PhysicalRect border_box =
      cue_box.LocalToAncestorRect(cue_box.PhysicalBorderBoxRect(), container);
  const PhysicalSize size = container->StitchedSize();
  const auto* cue_dom = To<VTTCueBox>(cue_box.GetNode());
  if (cue_box.IsHorizontalWritingMode()) {
    border_box.SetY(cue_dom->AdjustedPosition(size.height, PassKey()));
    if (cue_dom->HasInlineAdjustment()) {
      border_box.SetX(cue_dom->AdjustedInlinePosition(PassKey()));
    }
  } else {
    border_box.SetX(cue_dom->AdjustedPosition(size.width, PassKey()));
    if (cue_dom->HasInlineAdjustment()) {
      border_box.SetY(cue_dom->AdjustedInlinePosition(PassKey()));
    }
  }
  return border_box;
}

bool VttCueLayoutAlgorithm::IsOutside(const PhysicalRect& title_area) const {
  return !title_area.Contains(CueBoundingBox(*cue_.GetLayoutBox()));
}

bool VttCueLayoutAlgorithm::IsOverlapping(
    const gfx::Rect& controls_rect) const {
  PhysicalRect cue_box_rect = CueBoundingBox(*cue_.GetLayoutBox());
  for (const LayoutObject* object = cue_.GetLayoutBox()->PreviousSibling();
       object; object = object->PreviousSibling()) {
    if (const auto* cue = DynamicTo<VTTCueBox>(object->GetNode())) {
      if (cue_box_rect.Intersects(CueBoundingBox(*cue->GetLayoutBox()))) {
        return true;
      }
    }
  }
  return cue_box_rect.Intersects(PhysicalRect(controls_rect));
}

bool VttCueLayoutAlgorithm::ShouldSwitchDirection(
    LayoutUnit cue_block_position,
    LayoutUnit cue_block_size,
    LayoutUnit full_dimension) const {
  // 14. Horizontal: If step is negative and the top of the first line box in
  // boxes is now above the top of the title area, or if step is positive and
  // the bottom of the first line box in boxes is now below the bottom of the
  // title area, jump to the step labeled switch direction.
  //     Vertical: If step is negative and the left edge of ...
  if (step_ < 0 && cue_block_position < margin_)
    return true;
  // In addition to `cue_block_position + cue_block_size + margin_ >
  // full_dimension`, also check the rearranged subtraction form: the spec uses
  // unbounded real numbers, whereas LayoutUnit arithmetic saturates at
  // LayoutUnit::Max(). When `full_dimension` is already LayoutUnit::Max(), the
  // left-hand sum also saturates to LayoutUnit::Max() and `>` would evaluate to
  // false even though the box overflows the title area.
  if (step_ > 0 &&
      (cue_block_position + cue_block_size + margin_ > full_dimension ||
       cue_block_position > full_dimension - margin_ - cue_block_size)) {
    return true;
  }
  return false;
}

void VttCueLayoutAlgorithm::AdjustPositionWithSnapToLines() {
  // 9. If there are no line boxes in boxes, skip the remainder of these
  // substeps for cue. The cue is ignored.
  const LayoutBox& cue_box = *cue_.GetLayoutBox();
  PhysicalSize line_size = FirstInlineBoxSize(cue_box);
  if (line_size.IsEmpty())
    return;

  const bool is_horizontal = cue_box.IsHorizontalWritingMode();
  const LayoutBox& container = *cue_box.ContainingBlock();

  // 1. Horizontal: Let full dimension be the height of video's rendering area.
  //    Vertical: Let full dimension be the width of video's rendering area.
  PhysicalSize container_size = container.StitchedSize();
  const LayoutUnit full_dimension =
      is_horizontal ? container_size.height : container_size.width;

  // https://www.w3.org/TR/2017/WD-webvtt1-20170808/#apply-webvtt-cue-settings
  // 11.1. Horizontal: Let margin be a user-agent-defined vertical length which
  // will be used to define a margin at the top and bottom edges of the video
  // into which cues will not be placed. In situations with overscan, this
  // margin should be sufficient to place all cues within the title-safe area.
  // In the absence of overscan, this value should be picked for aesthetics (to
  // avoid text being aligned precisely on the bottom edge of the video, which
  // can be ugly).
  //       Vertical: Let margin be a user-agent-defined horizontal length ...
  //
  // 11.3. Let max dimension be full dimension - (2 * margin).
  //
  // The latest specification does not have these margin steps, but they
  // cannot simply be removed: Chromecast sets text_track_margin_percentage=5
  // (cast_content_browser_client.cc) for TV title-safe captions; everywhere
  // else the pref defaults to 0 and these steps are no-ops.
  // TODO(crbug.com/1012242): Resolve with Cast owners (move the margin to a
  // Cast-side mechanism, or keep it as the old spec's UA-defined margin).
  const auto* settings = cue_.GetDocument().GetSettings();
  const double margin_ratio =
      settings ? settings->GetTextTrackMarginPercentage() / 100.0 : 0;
  margin_ = LayoutUnit(full_dimension * margin_ratio);
  const LayoutUnit max_dimension = full_dimension - 2 * margin_;

  // 2. Horizontal: Let step be the height of the first line box in boxes.
  //    Vertical: Let step be the width of the first line box in boxes.
  step_ = is_horizontal ? line_size.height : line_size.width;

  // 3. If step is zero, then jump to the step labeled done positioning below.
  if (step_ == LayoutUnit())
    return;

  // Check parents just in case. See crbug.com/1377527.
  if (!cue_box.Parent() || !cue_box.Parent()->Parent())
    return;
  // Step 4-9
  const gfx::Rect controls_rect = ComputeControlsRect(*cue_box.Parent());
  LayoutUnit position =
      ComputeInitialPositionAdjustment(max_dimension, controls_rect);

  // 10. Horizontal: Move all the boxes in boxes down by the distance given
  // by position.
  //     Vertical: Move all the boxes in boxes right ...
  LayoutUnit& adjusted_position = cue_.StartAdjustment(
      cue_.AdjustedPosition(full_dimension, PassKey()) + position, PassKey());

  // 11. Remember the position of all the boxes in boxes as their specified
  // position.
  const LayoutUnit specified_position = adjusted_position;

  bool switched = false;

  // 12. Let title area be a box that covers all of the video's rendering area.
  PhysicalRect title_area = container.PhysicalBorderBoxRect();
  // https://www.w3.org/TR/2017/WD-webvtt1-20170808/#apply-webvtt-cue-settings
  // 11.14. Horizontal: Let title area be a box that covers all of the video's
  // rendering area except for a height of margin at the top of the rendering
  // area and a height of margin at the bottom of the rendering area.
  //        Vertical: Let title area be a box that covers all of the video's
  // rendering area except for a width of margin at the left ...
  // The latest specification does not have margins; kept for Chromecast - see
  // the margin comment in ComputeInitialPositionAdjustment().
  if (is_horizontal) {
    title_area.ContractEdges(margin_, LayoutUnit(), margin_, LayoutUnit());
  } else {
    title_area.ContractEdges(LayoutUnit(), margin_, LayoutUnit(), margin_);
  }

  // 13. Step loop: If none of the boxes in boxes would overlap any of the
  // boxes in output, and all of the boxes in boxes are entirely within the
  // title area box, then jump to the step labeled done positioning below.
  //
  // We also check overlapping with media controls.
  while (IsOutside(title_area) || IsOverlapping(controls_rect)) {
    // Step 14
    if (!ShouldSwitchDirection(adjusted_position, cue_box.LogicalHeight(),
                               full_dimension)) {
      // 15. Horizontal: Move all the boxes in boxes down by the distance
      // given by step.
      //     Vertical: Move all the boxes in boxes right ...
      const LayoutUnit previous_position = adjusted_position;
      adjusted_position += step_;

      // 16. Jump back to the step labeled step loop.
      //
      // Deviate from the spec's unconditional jump if fixed-point LayoutUnit
      // addition saturated at LayoutUnit::Min() or LayoutUnit::Max() and made
      // no progress (`adjusted_position == previous_position`); otherwise the
      // step loop would never terminate. Fall through to step 17 (Switch
      // direction) instead.
      if (adjusted_position != previous_position) {
        continue;
      }
    }

    // 17. Switch direction: If switched is true, then remove all the boxes in
    // boxes, and jump to the step labeled done positioning below.
    if (switched) {
      // Move the cue to the outside of the video rendering area instead of
      // removing the boxes. This makes "RevertAdjustment()" simpler.
      adjusted_position = full_dimension + 1;
      break;
    }

    // 18. Otherwise, move all the boxes in boxes back to their specified
    // position as determined in the earlier step.
    adjusted_position = specified_position;

    // 19. Negate step.
    step_ = -step_;

    // 20. Set switched to true.
    switched = true;

    // 21. Jump back to the step labeled step loop.
  }

  // Set adjusted_position to 'top' or 'left' property as a percentage value,
  // which will work well even if the video rendering area is resized.
  double percentage_position =
      full_dimension ? (adjusted_position * 100 / full_dimension).ToDouble()
                     : 100.0;
  cue_.SetInlineStyleProperty(
      is_horizontal ? CSSPropertyID::kTop : CSSPropertyID::kLeft,
      percentage_position, CSSPrimitiveValue::UnitType::kPercentage);
}

void VttCueLayoutAlgorithm::AdjustPositionWithoutSnapToLines() {
  // https://w3c.github.io/webvtt/#apply-webvtt-cue-settings
  // 10. "If cue's WebVTT cue snap-to-lines flag is false"
  DCHECK(cue_.GetLayoutBox());
  const LayoutBox& cue_box = *cue_.GetLayoutBox();
  if (FirstInlineBoxSize(cue_box).IsEmpty()) {
    return;
  }
  if (!cue_box.Parent() || !cue_box.Parent()->Parent()) {
    return;
  }

  const bool is_horizontal = cue_box.IsHorizontalWritingMode();
  const LayoutBox& container = *cue_box.ContainingBlock();
  const PhysicalRect area(PhysicalOffset(), container.StitchedSize());

  PhysicalRect bounding_box = CueBoundingBox(cue_box);

  // 2. Offset the boxes along the line axis by the line alignment.
  const LayoutUnit block_size =
      is_horizontal ? bounding_box.Height() : bounding_box.Width();
  LayoutUnit alignment_offset;
  switch (cue_.LineAlign()) {
    case LineAlignSetting::kStart:
      break;
    case LineAlignSetting::kCenter:
      alignment_offset = block_size / 2;
      break;
    case LineAlignSetting::kEnd:
      alignment_offset = block_size;
      break;
  }
  if (is_horizontal) {
    bounding_box.offset.top -= alignment_offset;
  } else {
    bounding_box.offset.left -= alignment_offset;
  }
  const PhysicalOffset initial_offset = bounding_box.offset;

  // output: earlier cue boxes and the media controls.
  Vector<PhysicalRect> obstacles;
  for (const LayoutObject* object = cue_box.PreviousSibling(); object;
       object = object->PreviousSibling()) {
    const auto* sibling = DynamicTo<VTTCueBox>(object->GetNode());
    if (sibling && sibling->GetLayoutBox()) {
      obstacles.push_back(CueBoundingBox(*sibling->GetLayoutBox()));
    }
  }
  const gfx::Rect controls_rect = ComputeControlsRect(*cue_box.Parent());
  if (!controls_rect.IsEmpty()) {
    obstacles.push_back(PhysicalRect(controls_rect));
  }

  auto fits = [&](const PhysicalOffset& offset) {
    const PhysicalRect candidate(offset, bounding_box.size);
    if (!area.Contains(candidate)) {
      return false;
    }
    for (const PhysicalRect& obstacle : obstacles) {
      if (candidate.Intersects(obstacle)) {
        return false;
      }
    }
    return true;
  };

  // 3-4. If the boxes overlap output or leave the rendering area, move them to
  // the closest fitting position, preferring the topmost, then leftmost one.
  // The candidates are the clamped initial coordinates and obstacle edges.
  PhysicalOffset chosen = initial_offset;
  if (!fits(initial_offset)) {
    Vector<LayoutUnit> xs;
    Vector<LayoutUnit> ys;
    xs.push_back(std::min(std::max(initial_offset.left, LayoutUnit()),
                          area.Width() - bounding_box.Width()));
    ys.push_back(std::min(std::max(initial_offset.top, LayoutUnit()),
                          area.Height() - bounding_box.Height()));
    for (const PhysicalRect& obstacle : obstacles) {
      xs.push_back(obstacle.X() - bounding_box.Width());
      xs.push_back(obstacle.Right());
      ys.push_back(obstacle.Y() - bounding_box.Height());
      ys.push_back(obstacle.Bottom());
    }
    bool found = false;
    double best_distance_squared = 0;
    for (LayoutUnit x : xs) {
      for (LayoutUnit y : ys) {
        const PhysicalOffset candidate(x, y);
        if (!fits(candidate)) {
          continue;
        }
        const double distance_squared =
            gfx::Vector2dF(candidate - initial_offset).LengthSquared();
        if (!found || distance_squared < best_distance_squared ||
            (distance_squared == best_distance_squared &&
             (y < chosen.top || (y == chosen.top && x < chosen.left)))) {
          chosen = candidate;
          best_distance_squared = distance_squared;
          found = true;
        }
      }
    }
    // 5. Nothing fits: keep the initial position.
    if (!found) {
      chosen = initial_offset;
    }
  }

  cue_.StartAdjustment(is_horizontal ? chosen.top : chosen.left, PassKey());
  cue_.StartInlineAdjustment(is_horizontal ? chosen.left : chosen.top,
                             PassKey());

  cue_.SetInlineStyleProperty(
      CSSPropertyID::kTop,
      area.Height() ? (chosen.top * 100 / area.Height()).ToDouble() : 100.0,
      CSSPrimitiveValue::UnitType::kPercentage);
  cue_.SetInlineStyleProperty(
      CSSPropertyID::kLeft,
      area.Width() ? (chosen.left * 100 / area.Width()).ToDouble() : 100.0,
      CSSPrimitiveValue::UnitType::kPercentage);
}

}  // namespace blink
