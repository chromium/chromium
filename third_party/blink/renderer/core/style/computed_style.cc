/*
 * Copyright (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2010 Apple Inc. All rights
 * reserved.
 * Copyright (C) 2011 Adobe Systems Incorporated. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "third_party/blink/renderer/core/style/computed_style.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/debug/alias.h"
#include "base/memory/values_equivalent.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/clamped_math.h"
#include "build/build_config.h"
#include "cc/input/overscroll_behavior.h"
#include "cc/paint/paint_flags.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom-blink.h"
#include "third_party/blink/renderer/core/animation/css/css_animation_data.h"
#include "third_party/blink/renderer/core/animation/css/css_transition_data.h"
#include "third_party/blink/renderer/core/css/css_paint_value.h"
#include "third_party/blink/renderer/core/css/css_primitive_value.h"
#include "third_party/blink/renderer/core/css/css_private_bindings.h"
#include "third_party/blink/renderer/core/css/css_property_equality.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/properties/css_unresolved_property.h"
#include "third_party/blink/renderer/core/css/properties/longhand.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_li_element.h"
#include "third_party/blink/renderer/core/html/html_progress_element.h"
#include "third_party/blink/renderer/core/layout/custom/layout_worklet.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_text_combine.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/layout/map_coordinates_flags.h"
#include "third_party/blink/renderer/core/paint/compositing/compositing_reason_finder.h"
#include "third_party/blink/renderer/core/paint/contoured_border_geometry.h"
#include "third_party/blink/renderer/core/style/animated_color.h"
#include "third_party/blink/renderer/core/style/applied_text_decoration.h"
#include "third_party/blink/renderer/core/style/basic_shapes.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/computed_style_initial_values.h"
#include "third_party/blink/renderer/core/style/content_data.h"
#include "third_party/blink/renderer/core/style/coord_box_offset_path_operation.h"
#include "third_party/blink/renderer/core/style/cursor_data.h"
#include "third_party/blink/renderer/core/style/gap_data.h"
#include "third_party/blink/renderer/core/style/reference_offset_path_operation.h"
#include "third_party/blink/renderer/core/style/shadow_list.h"
#include "third_party/blink/renderer/core/style/shape_offset_path_operation.h"
#include "third_party/blink/renderer/core/style/style_difference.h"
#include "third_party/blink/renderer/core/style/style_generated_image.h"
#include "third_party/blink/renderer/core/style/style_image.h"
#include "third_party/blink/renderer/core/style/style_inherited_variables.h"
#include "third_party/blink/renderer/core/style/style_non_inherited_variables.h"
#include "third_party/blink/renderer/core/style/style_ray.h"
#include "third_party/blink/renderer/core/style/style_shape.h"
#include "third_party/blink/renderer/core/style/superellipse.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_geometry_element.h"
#include "third_party/blink/renderer/core/svg/svg_length_functions.h"
#include "third_party/blink/renderer/platform/fonts/font.h"
#include "third_party/blink/renderer/platform/fonts/font_data_lookup.h"
#include "third_party/blink/renderer/platform/fonts/font_selector.h"
#include "third_party/blink/renderer/platform/geometry/contoured_rect.h"
#include "third_party/blink/renderer/platform/geometry/float_rounded_rect.h"
#include "third_party/blink/renderer/platform/geometry/length_functions.h"
#include "third_party/blink/renderer/platform/geometry/path.h"
#include "third_party/blink/renderer/platform/geometry/path_builder.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/capitalize.h"
#include "third_party/blink/renderer/platform/text/character.h"
#include "third_party/blink/renderer/platform/text/layout_locale.h"
#include "third_party/blink/renderer/platform/text/quotes_data.h"
#include "third_party/blink/renderer/platform/transforms/rotate_transform_operation.h"
#include "third_party/blink/renderer/platform/transforms/scale_transform_operation.h"
#include "third_party/blink/renderer/platform/transforms/translate_transform_operation.h"
#include "third_party/blink/renderer/platform/wtf/assertions.h"
#include "third_party/blink/renderer/platform/wtf/leak_annotations.h"
#include "third_party/blink/renderer/platform/wtf/math_extras.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/text/case_map.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"
#include "third_party/blink/renderer/platform/wtf/text/code_point_iterator.h"
#include "third_party/blink/renderer/platform/wtf/text/math_transform.h"
#include "third_party/blink/renderer/platform/wtf/text/text_offset_map.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "third_party/blink/renderer/platform/wtf/thread_specific.h"
#include "third_party/skia/include/pathops/SkPathOps.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/point_f.h"

namespace blink {

// Since different compilers/architectures pack ComputedStyle differently,
// re-create the same structure for an accurate size comparison.
//
// Keep a separate struct for ComputedStyleBase so that we can recreate the
// inheritance structure. Make sure the fields have the same access specifiers
// as in the "real" class since it can affect the layout. Reference the fields
// so that they are not seen as unused (-Wunused-private-field).
struct SameSizeAsComputedStyleBase
    : public GarbageCollected<SameSizeAsComputedStyleBase> {
  SameSizeAsComputedStyleBase() {
    base::debug::Alias(&pointers);
    base::debug::Alias(&bitfields);
  }

 private:
  Member<void*> pointers[10];
  // NOTE: Don't change the size of this without consulting style-dev@
  unsigned bitfields[5];
};

struct SameSizeAsComputedStyle : public SameSizeAsComputedStyleBase {
  SameSizeAsComputedStyle() { base::debug::Alias(&own_ptrs); }

 private:
  Member<void*> own_ptrs[1];
};

// If this assert fails, it means that size of ComputedStyle has changed. Please
// check that you really *do* want to increase the size of ComputedStyle, then
// update the SameSizeAsComputedStyle struct to match the updated storage of
// ComputedStyle.
ASSERT_SIZE(ComputedStyle, SameSizeAsComputedStyle);

StyleCachedData& ComputedStyle::EnsureCachedData() const {
  if (!cached_data_) {
    cached_data_ = MakeGarbageCollected<StyleCachedData>();
  }
  return *cached_data_;
}

bool ComputedStyle::HasCachedPseudoElementStyles() const {
  return cached_data_ && cached_data_->pseudo_element_styles_ &&
         cached_data_->pseudo_element_styles_->size();
}

PseudoElementStyleCache* ComputedStyle::GetPseudoElementStyleCache() const {
  if (cached_data_) {
    return cached_data_->pseudo_element_styles_.Get();
  }
  return nullptr;
}

PseudoElementStyleCache& ComputedStyle::EnsurePseudoElementStyleCache() const {
  if (!cached_data_ || !cached_data_->pseudo_element_styles_) {
    EnsureCachedData().pseudo_element_styles_ =
        MakeGarbageCollected<PseudoElementStyleCache>();
  }
  return *cached_data_->pseudo_element_styles_;
}

const ComputedStyle& ComputedStyle::GetInitialStyleSingleton() {
  static base::NoDestructor<ThreadSpecific<Persistent<const ComputedStyle>>>
      thread_specific_initial_style;
  Persistent<const ComputedStyle>& persistent = **thread_specific_initial_style;
  if (!persistent) [[unlikely]] {
    persistent = MakeGarbageCollected<ComputedStyle>(PassKey());
    LEAK_SANITIZER_IGNORE_OBJECT(&persistent);
  }
  return *persistent;
}

Vector<AtomicString>* ComputedStyle::GetVariableNamesCache() const {
  if (cached_data_) {
    return cached_data_->variable_names_.get();
  }
  return nullptr;
}

Vector<AtomicString>& ComputedStyle::EnsureVariableNamesCache() const {
  if (!cached_data_ || !cached_data_->variable_names_) {
    EnsureCachedData().variable_names_ =
        std::make_unique<Vector<AtomicString>>();
  }
  return *cached_data_->variable_names_;
}

ALWAYS_INLINE ComputedStyle::ComputedStyle() = default;

ALWAYS_INLINE ComputedStyle::ComputedStyle(const ComputedStyle& initial_style)
    : ComputedStyleBase(initial_style) {}

ALWAYS_INLINE ComputedStyle::ComputedStyle(const ComputedStyleBuilder& builder)
    : ComputedStyleBase(builder) {}

ALWAYS_INLINE ComputedStyle::ComputedStyle(PassKey key) : ComputedStyle() {}

ALWAYS_INLINE ComputedStyle::ComputedStyle(BuilderPassKey key,
                                           const ComputedStyle& initial_style)
    : ComputedStyle(initial_style) {}

ALWAYS_INLINE ComputedStyle::ComputedStyle(BuilderPassKey key,
                                           const ComputedStyleBuilder& builder)
    : ComputedStyle(builder) {}

static bool PseudoElementStylesEqual(const ComputedStyle& old_style,
                                     const ComputedStyle& new_style) {
  if (!old_style.HasAnyPseudoElementStyles() &&
      !new_style.HasAnyPseudoElementStyles()) {
    return true;
  }
  for (PseudoId pseudo_id = kFirstPublicPseudoId;
       pseudo_id <= kLastTrackedPublicPseudoId;
       pseudo_id = static_cast<PseudoId>(pseudo_id + 1)) {
    if (!old_style.HasPseudoElementStyle(pseudo_id) &&
        !new_style.HasPseudoElementStyle(pseudo_id)) {
      continue;
    }
    // Highlight pseudo styles are stored in StyleHighlightData, and compared
    // like any other inherited field, yielding Difference::kInherited.
    if (IsHighlightPseudoElement(pseudo_id)) {
      continue;
    }
    const ComputedStyle* new_pseudo_style =
        new_style.GetCachedPseudoElementStyle(pseudo_id);
    if (!new_pseudo_style) {
      return false;
    }
    const ComputedStyle* old_pseudo_style =
        old_style.GetCachedPseudoElementStyle(pseudo_id);
    if (old_pseudo_style && *old_pseudo_style != *new_pseudo_style) {
      return false;
    }
  }
  return true;
}

bool ComputedStyle::DiffAffectsContainerQueries(
    const ComputedStyle* old_style,
    const ComputedStyle* new_style) {
  if (!old_style || !new_style) {
    return false;
  }
  if (old_style->ContainerName() != new_style->ContainerName() ||
      old_style->ContainerType() != new_style->ContainerType()) {
    return true;
  }
  if (!old_style->IsContainerForSizeContainerQueries() &&
      !new_style->IsContainerForSizeContainerQueries() &&
      !old_style->IsContainerForScrollStateContainerQueries() &&
      !new_style->IsContainerForScrollStateContainerQueries()) {
    return false;
  }
  if (new_style->Display() != old_style->Display()) {
    if (new_style->Display() == EDisplay::kNone ||
        new_style->Display() == EDisplay::kContents) {
      return true;
    }
  }
  return false;
}

static bool DiffAffectsScrollAnimations(const ComputedStyle& old_style,
                                        const ComputedStyle& new_style) {
  if (!base::ValuesEquivalent(old_style.ScrollTimelineName(),
                              new_style.ScrollTimelineName()) ||
      (old_style.ScrollTimelineAxis() != new_style.ScrollTimelineAxis())) {
    return true;
  }
  if (!base::ValuesEquivalent(old_style.ViewTimelineName(),
                              new_style.ViewTimelineName()) ||
      (old_style.ViewTimelineAxis() != new_style.ViewTimelineAxis()) ||
      (old_style.ViewTimelineInset() != new_style.ViewTimelineInset())) {
    return true;
  }
  if (old_style.TimelineScope() != new_style.TimelineScope()) {
    return true;
  }
  return false;
}

static bool DiffNeedsFullLayoutForAnimationTriggers(
    const ComputedStyle& old_style,
    const ComputedStyle& new_style) {
  const CSSAnimationData* old_animations = old_style.Animations();
  const CSSAnimationData* new_animations = new_style.Animations();
  return CSSAnimationData::TimelineTriggerDataChanged(old_animations,
                                                      new_animations);
}

bool ComputedStyle::NeedsReattachLayoutTree(const Element& element,
                                            const ComputedStyle* old_style,
                                            const ComputedStyle* new_style) {
  if (old_style == new_style) {
    return false;
  }
  if (!old_style || !new_style) {
    return true;
  }
  if (old_style->Display() != new_style->Display()) {
    return true;
  }
  if (old_style->HasPseudoElementStyle(kPseudoIdFirstLetter) !=
      new_style->HasPseudoElementStyle(kPseudoIdFirstLetter)) {
    return true;
  }
  if (!old_style->ContentDataEquivalent(*new_style)) {
    return true;
  }
  if (old_style->HasTextCombine() != new_style->HasTextCombine()) {
    return true;
  }
  if (!old_style->ScrollMarkerGroupEqual(*new_style)) {
    return true;
  }
  if (!old_style->ScrollMarkerGroupNone() &&
      old_style->IsScrollContainer() != new_style->IsScrollContainer()) {
    return true;
  }
  // Only the first body element may propagate its overflow to the viewport, in
  // which case it is not a scroll container. See also
  // StyleEngine::ViewportDefiningElementDidChange().
  if (!old_style->ScrollMarkerGroupNone() &&
      old_style->IsSecondaryBodyElement() !=
          new_style->IsSecondaryBodyElement()) {
    return true;
  }
  if (old_style->EffectiveOverscrollContainerType() !=
      new_style->EffectiveOverscrollContainerType()) {
    return true;
  }
  // We need to perform a reattach if a "display: layout(foo)" has changed to a
  // "display: layout(bar)". This is because one custom layout could be
  // registered and the other may not, affecting the box-tree construction.
  if (old_style->DisplayLayoutCustomName() !=
      new_style->DisplayLayoutCustomName()) {
    return true;
  }
  if (old_style->HasEffectiveAppearance() !=
          new_style->HasEffectiveAppearance() &&
      IsA<HTMLProgressElement>(element)) {
    // HTMLProgressElement::CreateLayoutObject creates different LayoutObjects
    // based on appearance.
    return true;
  }

  if (element.SupportsBaseAppearance(old_style->EffectiveAppearance()) !=
      element.SupportsBaseAppearance(new_style->EffectiveAppearance())) {
    return true;
  }

  // LayoutObject tree structure for <legend> depends on whether it's a
  // rendered legend or not.
  if (IsA<HTMLLegendElement>(element) &&
      (old_style->IsFloating() != new_style->IsFloating() ||
       old_style->HasOutOfFlowPosition() != new_style->HasOutOfFlowPosition()))
      [[unlikely]] {
    return true;
  }

  // We use LayoutTextCombine only for vertical typographic mode.
  if (new_style->HasTextCombine() &&
      LayoutTextCombine::IsSupportedMode(old_style->GetWritingMode()) !=
          LayoutTextCombine::IsSupportedMode(new_style->GetWritingMode())) {
    DCHECK_EQ(old_style->HasTextCombine(), new_style->HasTextCombine());
    return true;
  }

  // LayoutNG needs an anonymous inline wrapper if ::first-line is applied.
  // Also see |LayoutBlockFlow::NeedsAnonymousInlineWrapper()|.
  if (new_style->HasPseudoElementStyle(kPseudoIdFirstLine) &&
      !old_style->HasPseudoElementStyle(kPseudoIdFirstLine)) {
    return true;
  }

  if (old_style->Overlay() != new_style->Overlay()) {
    return true;
  }
  if (old_style->ListStylePosition() != new_style->ListStylePosition()) {
    return true;
  }
  return false;
}

bool ComputedStyle::NeedsReinsertLayoutTree(const ComputedStyle& old_style,
                                            const ComputedStyle& new_style) {
  if (old_style.HasOutOfFlowPosition() != new_style.HasOutOfFlowPosition()) {
    return true;
  }

  // If we are OOF-positioned a change in float status will have no effect.
  if (!new_style.HasOutOfFlowPosition() &&
      (old_style.IsFloating() != new_style.IsFloating())) {
    return true;
  }

  return false;
}

ComputedStyle::Difference ComputedStyle::ComputeDifference(
    const ComputedStyle* old_style,
    const ComputedStyle* new_style) {
  if (old_style == new_style) {
    return Difference::kEqual;
  }
  if (!old_style || !new_style) {
    return Difference::kInherited;
  }

  // For inline elements, the new computed first line style will be |new_style|
  // inheriting from the parent's first line style. If |new_style| is different
  // from |old_style|'s cached inherited first line style, the new computed
  // first line style may be different from the old even if |new_style| and
  // |old_style| equal. Especially if the difference is on inherited properties,
  // we need to propagate the difference to descendants.
  // See external/wpt/css/css-pseudo/first-line-change-inline-color*.html.
  auto inherited_first_line_style_diff = Difference::kEqual;
  if (const ComputedStyle* cached_inherited_first_line_style =
          old_style->GetCachedPseudoElementStyle(kPseudoIdFirstLineInherited)) {
    DCHECK(
        !new_style->GetCachedPseudoElementStyle(kPseudoIdFirstLineInherited));
    inherited_first_line_style_diff =
        ComputeDifferenceIgnoringInheritedFirstLineStyle(
            *cached_inherited_first_line_style, *new_style);
  }
  return std::max(
      inherited_first_line_style_diff,
      ComputeDifferenceIgnoringInheritedFirstLineStyle(*old_style, *new_style));
}

ComputedStyle::Difference
ComputedStyle::ComputeDifferenceIgnoringInheritedFirstLineStyle(
    const ComputedStyle& old_style,
    const ComputedStyle& new_style) {
  DCHECK_NE(&old_style, &new_style);
  if (DiffAffectsScrollAnimations(old_style, new_style)) {
    return Difference::kDescendantAffecting;
  }
  if (old_style.Display() != new_style.Display() &&
      (old_style.BlockifiesChildren() != new_style.BlockifiesChildren() ||
       old_style.InlinifiesChildren() != new_style.InlinifiesChildren() ||
       old_style.AllowsZIndexOnChildren() !=
           new_style.AllowsZIndexOnChildren() ||
       (old_style.Display() == EDisplay::kContents &&
        old_style.IsContentDrawableCanvasChild()) !=
           (new_style.Display() == EDisplay::kContents &&
            new_style.IsContentDrawableCanvasChild()))) {
    return Difference::kDescendantAffecting;
  }
  if (old_style.ScrollMarkerGroupNone() != new_style.ScrollMarkerGroupNone()) {
    return Difference::kDescendantAffecting;
  }
  if (!old_style.ScrollMarkerGroupNone() &&
      old_style.IsScrollContainer() != new_style.IsScrollContainer()) {
    return Difference::kDescendantAffecting;
  }
  if (!old_style.NonIndependentInheritedEqual(new_style)) {
    return Difference::kInherited;
  }
  if (old_style.JustifyItems() != new_style.JustifyItems()) {
    return Difference::kInherited;
  }
  if (old_style.AppliedTextDecorations() !=
      new_style.AppliedTextDecorations()) {
    return Difference::kInherited;
  }
  bool non_inherited_equal = old_style.NonInheritedEqual(new_style);
  if (!non_inherited_equal && old_style.ChildHasExplicitInheritance()) {
    return Difference::kInherited;
  }
  bool variables_independent =
      !old_style.HasVariableReference() && !old_style.HasVariableDeclaration();
  bool inherited_variables_equal = old_style.InheritedVariablesEqual(new_style);
  if (!inherited_variables_equal && !variables_independent) {
    return Difference::kInherited;
  }
  if (!old_style.IndependentInheritedEqual(new_style) ||
      !inherited_variables_equal) {
    return Difference::kIndependentInherited;
  }
  if (non_inherited_equal) {
    DCHECK(old_style == new_style);
    if (PseudoElementStylesEqual(old_style, new_style)) {
      return Difference::kEqual;
    }
    return Difference::kPseudoElementStyle;
  }
  if (old_style.EffectiveOverscrollContainerType() !=
      new_style.EffectiveOverscrollContainerType()) {
    return Difference::kDescendantAffecting;
  }

  if (new_style.HasAnyPseudoElementStyles() ||
      old_style.HasAnyPseudoElementStyles()) {
    return Difference::kPseudoElementStyle;
  }
  if (old_style.ScrollMarkerGroupPosition() !=
      new_style.ScrollMarkerGroupPosition()) {
    return Difference::kPseudoElementStyle;
  }
  if (old_style.Display() != new_style.Display() &&
      (new_style.IsDisplayListItem() || old_style.IsDisplayListItem())) {
    return Difference::kPseudoElementStyle;
  }
  return Difference::kNonInherited;
}

StyleSelfAlignmentData ResolvedSelfAlignment(
    const StyleSelfAlignmentData& value,
    const StyleSelfAlignmentData& normal_value_behavior,
    bool has_anchor_center_offset) {
  if (value.GetComputedPosition() == ItemPosition::kLegacy ||
      value.GetComputedPosition() == ItemPosition::kNormal ||
      value.GetComputedPosition() == ItemPosition::kAuto) {
    return normal_value_behavior;
  }
  if (!has_anchor_center_offset &&
      value.GetComputedPosition() == ItemPosition::kAnchorCenter) {
    return {ItemPosition::kCenter, value.Overflow(), value.PositionType()};
  }
  return value;
}

StyleSelfAlignmentData ComputedStyle::ResolvedAlignSelf(
    const StyleSelfAlignmentData& normal_value_behavior,
    const ComputedStyle* parent_style) const {
  // We will return the behaviour of 'normal' value if needed, which is specific
  // of each layout model.
  if (!parent_style ||
      AlignSelf().GetComputedPosition() != ItemPosition::kAuto) {
    return ResolvedSelfAlignment(AlignSelf(), normal_value_behavior,
                                 AnchorCenterOffset().has_value());
  }

  // The 'auto' keyword computes to the parent's align-items computed value.
  return ResolvedSelfAlignment(parent_style->AlignItems(),
                               normal_value_behavior,
                               AnchorCenterOffset().has_value());
}

StyleSelfAlignmentData ComputedStyle::ResolvedJustifySelf(
    const StyleSelfAlignmentData& normal_value_behavior,
    const ComputedStyle* parent_style) const {
  // We will return the behaviour of 'normal' value if needed, which is specific
  // of each layout model.
  if (!parent_style ||
      JustifySelf().GetComputedPosition() != ItemPosition::kAuto) {
    return ResolvedSelfAlignment(JustifySelf(), normal_value_behavior,
                                 AnchorCenterOffset().has_value());
  }

  // The auto keyword computes to the parent's justify-items computed value.
  return ResolvedSelfAlignment(parent_style->JustifyItems(),
                               normal_value_behavior,
                               AnchorCenterOffset().has_value());
}

bool ComputedStyle::operator==(const ComputedStyle& o) const {
  return InheritedEqual(o) && NonInheritedEqual(o) &&
         InheritedVariablesEqual(o);
}

bool ComputedStyle::HighlightPseudoElementStylesDependOnRelativeUnits() const {
  return HighlightData().StylesDependOnFunc(
      [](const ComputedStyle& style) { return style.HasAnyRelativeUnits(); });
}

bool ComputedStyle::HighlightPseudoElementStylesDependOnContainerUnits() const {
  return HighlightData().StylesDependOnFunc([](const ComputedStyle& style) {
    return style.HasContainerRelativeValue();
  });
}

bool ComputedStyle::HighlightPseudoElementStylesHaveVariableReferences() const {
  return HighlightData().StylesDependOnFunc(
      [](const ComputedStyle& style) { return style.HasVariableReference(); });
}

const ComputedStyle* ComputedStyle::GetCachedPseudoElementStyle(
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument) const {
  if (!HasCachedPseudoElementStyles()) {
    return nullptr;
  }

  auto result = GetPseudoElementStyleCache()->find(
      PseudoElementStyleCacheKey{pseudo_id, pseudo_argument});
  if (result == GetPseudoElementStyleCache()->end()) {
    return nullptr;
  } else {
    return result->value.Get();
  }
}

const ComputedStyle* ComputedStyle::AddCachedPseudoElementStyle(
    const ComputedStyle* pseudo,
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument) const {
  DCHECK(pseudo);

  // Confirm that the styles being cached are for the PseudoId that
  // the caller intended (and presumably had checked was not present).
  DCHECK_EQ(static_cast<unsigned>(pseudo->StyleType()),
            static_cast<unsigned>(pseudo_id));

  const ComputedStyle* result = pseudo;

  auto add_result = EnsurePseudoElementStyleCache().insert(
      PseudoElementStyleCacheKey{pseudo_id, pseudo_argument},
      std::move(pseudo));

  // The pseudo style cache assumes that only one entry will be added for any
  // any given (PseudoId,argument). Adding more than one entry is a bug, even
  // if the styles being cached are equal.
  DCHECK(add_result.is_new_entry);

  return result;
}

const ComputedStyle* ComputedStyle::ReplaceCachedPseudoElementStyle(
    const ComputedStyle* pseudo_style,
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument) const {
  DCHECK(pseudo_style->StyleType() != kPseudoIdNone &&
         pseudo_style->StyleType() != kPseudoIdFirstLineInherited);
  if (HasCachedPseudoElementStyles()) {
    auto slot = GetPseudoElementStyleCache()->find(
        PseudoElementStyleCacheKey{pseudo_id, pseudo_argument});
    if (slot != GetPseudoElementStyleCache()->end()) {
      Member<const ComputedStyle>& cached_style = slot->value;
      SECURITY_CHECK(cached_style->IsEnsuredInDisplayNone());
      cached_style = pseudo_style;
      return pseudo_style;
    }
  }
  return AddCachedPseudoElementStyle(pseudo_style, pseudo_id, pseudo_argument);
}

void ComputedStyle::ClearCachedPseudoElementStyles() const {
  if (cached_data_ && cached_data_->pseudo_element_styles_) {
    cached_data_->pseudo_element_styles_->clear();
  }
}

const ComputedStyle* ComputedStyle::GetBaseComputedStyle() const {
  if (StyleBaseData* base_data = BaseData()) {
    return base_data->GetBaseComputedStyle();
  }
  return nullptr;
}

const CSSBitset* ComputedStyle::GetBaseImportantSet() const {
  if (StyleBaseData* base_data = BaseData()) {
    return base_data->GetBaseImportantSet();
  }
  return nullptr;
}

bool ComputedStyle::InheritedEqual(const ComputedStyle& other) const {
  return IndependentInheritedEqual(other) &&
         NonIndependentInheritedEqual(other);
}

bool ComputedStyle::IndependentInheritedEqual(
    const ComputedStyle& other) const {
  return ComputedStyleBase::IndependentInheritedEqual(other) &&
         // custom_compare, so not part of the above.
         IndependentInheritedAnimatedSources() ==
             other.IndependentInheritedAnimatedSources();
}

bool ComputedStyle::NonIndependentInheritedEqual(
    const ComputedStyle& other) const {
  return ComputedStyleBase::NonIndependentInheritedEqual(other);
}

bool ComputedStyle::NonInheritedEqual(const ComputedStyle& other) const {
  // compare everything except the pseudoStyle pointer
  return ComputedStyleBase::NonInheritedEqual(other);
}

bool ComputedStyle::InheritedEqualIncludingInheritedVariables(
    const ComputedStyle& other) const {
  // We use a by-value check that is a bit more expensive than
  // pointer comparison, but yields many more MPC hits,
  // so it generally makes up for it.
  return ComputedStyleBase::InheritedEqualIncludingInheritedVariables(other) &&
         // custom_compare, so not part of the above.
         IndependentInheritedAnimatedSources() ==
             other.IndependentInheritedAnimatedSources();
}

StyleDifference ComputedStyle::VisualInvalidationDiff(
    const Document& document,
    const ComputedStyle& other) const {
  StyleDifference diff;
  uint64_t field_diff = FieldInvalidationDiff(*this, other);

  if (DiffNeedsReshape(other, field_diff)) {
    diff.needs_reshape = true;
    diff.SetNeedsFullLayout();
    diff.SetNeedsNormalPaintInvalidation();
  }

  if (IsStackingContextWithoutContainment() !=
      other.IsStackingContextWithoutContainment()) {
    diff.SetNeedsFullLayout();
    diff.SetNeedsNormalPaintInvalidation();
    diff.z_index_changed = true;
  }

  if ((!diff.NeedsFullLayout() || !diff.NeedsNormalPaintInvalidation()) &&
      DiffNeedsFullLayoutAndPaintInvalidation(other, field_diff)) {
    diff.SetNeedsFullLayout();
    diff.SetNeedsNormalPaintInvalidation();
  }

  if (!diff.NeedsFullLayout()) {
    if (DiffNeedsFullLayout(document, other, field_diff)) {
      diff.SetNeedsFullLayout();
    } else if ((field_diff & kInset) && GetPosition() != EPosition::kStatic) {
      diff.SetNeedsPositionedLayout();
    }
  }

  if (!diff.NeedsNormalPaintInvalidation() &&
      DiffNeedsNormalPaintInvalidation(document, other, field_diff)) {
    diff.SetNeedsNormalPaintInvalidation();
  }

  if (DiffNeedsRecomputeVisualOverflow(other, field_diff)) {
    diff.needs_recompute_visual_overflow = true;
  }

  if (DiffCompositingReasonsChanged(other, field_diff)) {
    diff.compositing_reasons_changed = true;
  }

  if (field_diff & kAXStyle) {
    diff.ax_style_changed = true;
  }
  if (field_diff & kBackgroundColor) {
    // If the background color change is not due to a composited animation,
    // then paint invalidation is required; but we can defer the decision until
    // we know whether the color change will be rendered by the compositor.
    diff.background_color_changed = true;
  }
  if (field_diff & kBlendMode) {
    diff.blend_mode_changed = true;
  }
  if (field_diff & kBorderRadius) {
    diff.border_radius_changed = true;
  }
  if (field_diff & kBorderShape) {
    diff.border_shape_changed = true;
  }
  if (field_diff & kClip) {
    bool has_clip = HasOutOfFlowPosition() && !HasAutoClip();
    bool other_has_clip = other.HasOutOfFlowPosition() && !other.HasAutoClip();
    if (has_clip != other_has_clip || (has_clip && Clip() != other.Clip())) {
      diff.clip_property_changed = true;
    }
  }
  if (field_diff & kClipPath) {
    diff.clip_path_changed = true;
  }
  if (field_diff & kBoxPaintProperty) {
    diff.needs_box_paint_property_update = true;
  }
  if (field_diff & kColor) {
    diff.ax_style_changed = true;
    diff.text_decoration_or_color_changed = true;
  }
  if (field_diff & kFilterData) {
    diff.filter_changed = true;
  }
  if (field_diff & kInert) {
    if (IsInert() != other.IsInert()) {
      diff.ax_visibility_or_inert_changed = true;
    }
  }
  if (field_diff & kMask) {
    diff.mask_changed = true;
  }
  if (field_diff & kOpacity) {
    diff.opacity_changed = true;
  }
  if (field_diff & kScrollbarColor) {
    if (UsedScrollbarColor() != other.UsedScrollbarColor()) {
      diff.SetNeedsNormalPaintInvalidation();
    }
  }
  if (field_diff & kScrollbarStyle) {
    if (HasPseudoElementStyle(kPseudoIdScrollbar) !=
            other.HasPseudoElementStyle(kPseudoIdScrollbar) ||
        UsesStandardScrollbarStyle() != other.UsesStandardScrollbarStyle()) {
      diff.SetNeedsFullLayout();
      diff.SetNeedsNormalPaintInvalidation();
    }
  }
  if (field_diff & kTextDecoration) {
    diff.ax_style_changed = true;
    diff.text_decoration_or_color_changed = true;
  }
  if (field_diff & kTransformData) {
    diff.transform_data_changed = true;
  }
  if (field_diff & kTransformOther) {
    diff.transform_changed = true;
  } else if ((field_diff & kHasTransform) &&
             HasTransform() != other.HasTransform()) {
    diff.transform_changed = true;
  } else if (field_diff & kTransformProperty) {
    diff.only_transform_property_changed = true;
    diff.transform_changed = true;
  }
  if (field_diff & kVisibility) {
    if ((Visibility() == EVisibility::kCollapse) !=
        (other.Visibility() == EVisibility::kCollapse)) {
      diff.SetNeedsFullLayout();
    }
    diff.ax_visibility_or_inert_changed = true;
  }
  if (field_diff & kZIndex) {
    diff.z_index_changed = true;
  }

  // If the (current)color changes and a filter or backdrop-filter uses it, the
  // filter or backdrop-filter needs to be updated. This reads
  // `diff.TextDecorationOrColorChanged()` and so needs to be after the setters,
  // above.
  if (diff.text_decoration_or_color_changed) {
    if (HasFilter() && Filter().UsesCurrentColor()) {
      diff.filter_changed = true;
    }
    if (HasBackdropFilter() && BackdropFilter().UsesCurrentColor()) {
      // This could be optimized with a targeted backdrop-filter-changed
      // invalidation.
      diff.compositing_reasons_changed = true;
    }
  }

  // The following condition needs to be at last, because it may depend on
  // conditions in diff computed above.
  if ((field_diff & kScrollAnchor) || diff.transform_changed) {
    diff.disable_scroll_anchoring = true;
  }

  // Cursors are not checked, since they will be set appropriately in response
  // to mouse events, so they don't need to cause any paint invalidation or
  // layout.

  // Animations don't need to be checked either. We always set the new style on
  // the layoutObject, so we will get a chance to fire off the resulting
  // transition properly.

  return diff;
}

bool ComputedStyle::DiffNeedsReshape(const ComputedStyle& other,
                                     uint64_t field_diff) const {
  if (field_diff & kReshape) {
    return true;
  }

  if (field_diff & kBorderWidth) {
    if (Display() == EDisplay::kInline && HasBorder() != other.HasBorder()) {
      return true;
    }
  }

  return false;
}

bool ComputedStyle::DiffNeedsFullLayoutAndPaintInvalidation(
    const ComputedStyle& other,
    uint64_t field_diff) const {
  if (IsDisplayTableType(Display())) {
    // In the collapsing border model, 'hidden' suppresses other borders, while
    // 'none' does not, so these style differences can be width differences.
    if ((BorderCollapse() == EBorderCollapse::kCollapse) &&
        ((BorderTopStyle() == EBorderStyle::kHidden &&
          other.BorderTopStyle() == EBorderStyle::kNone) ||
         (BorderTopStyle() == EBorderStyle::kNone &&
          other.BorderTopStyle() == EBorderStyle::kHidden) ||
         (BorderBottomStyle() == EBorderStyle::kHidden &&
          other.BorderBottomStyle() == EBorderStyle::kNone) ||
         (BorderBottomStyle() == EBorderStyle::kNone &&
          other.BorderBottomStyle() == EBorderStyle::kHidden) ||
         (BorderLeftStyle() == EBorderStyle::kHidden &&
          other.BorderLeftStyle() == EBorderStyle::kNone) ||
         (BorderLeftStyle() == EBorderStyle::kNone &&
          other.BorderLeftStyle() == EBorderStyle::kHidden) ||
         (BorderRightStyle() == EBorderStyle::kHidden &&
          other.BorderRightStyle() == EBorderStyle::kNone) ||
         (BorderRightStyle() == EBorderStyle::kNone &&
          other.BorderRightStyle() == EBorderStyle::kHidden))) {
      return true;
    }
  }

  // Movement of non-static-positioned object is special cased in
  // ComputedStyle::VisualInvalidationDiff().

  return false;
}

bool ComputedStyle::DiffNeedsFullLayout(const Document& document,
                                        const ComputedStyle& other,
                                        uint64_t field_diff) const {
  if (field_diff & kLayout) {
    return true;
  }

  if (field_diff & kBorderWidth) {
    if (BorderTopWidth() != other.BorderTopWidth() ||
        BorderRightWidth() != other.BorderRightWidth() ||
        BorderBottomWidth() != other.BorderBottomWidth() ||
        BorderLeftWidth() != other.BorderLeftWidth()) {
      return true;
    }
  }

  if (field_diff & kStroke) {
    if (HasStroke() != other.HasStroke()) {
      return true;
    }
    if (static_cast<bool>(StrokeDashArray()) !=
        static_cast<bool>(other.StrokeDashArray())) {
      return true;
    }
  }

  if (IsDisplayLayoutCustom() &&
      DiffNeedsFullLayoutForLayoutCustom(document, other)) {
    return true;
  }

  if (DisplayLayoutCustomParentName() &&
      DiffNeedsFullLayoutForLayoutCustomChild(document, other)) {
    return true;
  }

  if ((field_diff & (kGapDecorations | kCurrentcolor)) &&
      other.MaybeHasGapDecorations()) {
    if ((!HasColumnRule() && other.HasColumnRule()) ||
        (!HasRowRule() && other.HasRowRule())) {
      return true;
    }
  }

  if (DiffNeedsFullLayoutForAnimationTriggers(*this, other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::DiffNeedsFullLayoutForLayoutCustom(
    const Document& document,
    const ComputedStyle& other) const {
  DCHECK(IsDisplayLayoutCustom());

  LayoutWorklet* worklet = LayoutWorklet::From(*document.domWindow());
  const AtomicString& name = DisplayLayoutCustomName();

  if (!worklet->GetDocumentDefinitionMap()->Contains(name)) {
    return false;
  }

  const DocumentLayoutDefinition* definition =
      worklet->GetDocumentDefinitionMap()->at(name);
  if (definition == kInvalidDocumentLayoutDefinition) {
    return false;
  }

  if (!PropertiesEqual(definition->NativeInvalidationProperties(), other)) {
    return true;
  }

  if (!CustomPropertiesEqual(definition->CustomInvalidationProperties(),
                             other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::DiffNeedsFullLayoutForLayoutCustomChild(
    const Document& document,
    const ComputedStyle& other) const {
  LayoutWorklet* worklet = LayoutWorklet::From(*document.domWindow());
  const AtomicString& name = DisplayLayoutCustomParentName();

  if (!worklet->GetDocumentDefinitionMap()->Contains(name)) {
    return false;
  }

  const DocumentLayoutDefinition* definition =
      worklet->GetDocumentDefinitionMap()->at(name);
  if (definition == kInvalidDocumentLayoutDefinition) {
    return false;
  }

  if (!PropertiesEqual(definition->ChildNativeInvalidationProperties(),
                       other)) {
    return true;
  }

  if (!CustomPropertiesEqual(definition->ChildCustomInvalidationProperties(),
                             other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::DiffNeedsNormalPaintInvalidation(
    const Document& document,
    const ComputedStyle& other,
    uint64_t field_diff) const {
  if (field_diff & kPaint) {
    return true;
  }

  if ((field_diff & kAccentColor) &&
      AccentColorResolved() != other.AccentColorResolved()) {
    return true;
  }

  // Repaint when background-color's animated source changes so paint updates
  // its deferred property key even if the resolved color is unchanged.
  if (RuntimeEnabledFeatures::
          CompositeBackgroundColorAsDeferredPropertyEnabled() &&
      GetAnimatedSource(CSSPropertyID::kBackgroundColor) !=
          other.GetAnimatedSource(CSSPropertyID::kBackgroundColor)) {
    return true;
  }

  if ((field_diff & kOutline) && !OutlineVisuallyEqual(other)) {
    return true;
  }

  if ((field_diff & kBackground) &&
      !BackgroundInternal().VisuallyEqual(other.BackgroundInternal())) {
    return true;
  }

  if (field_diff & kCurrentcolor) {
    // If a property has a value that contains a <color> that depends on
    // 'currentcolor', for example:
    //
    //   background-image: linear-gradient(currentColor, #fff)
    //   background-color: color-mix(in srgb, currentcolor ...)
    //
    // If the (current)color has changed, we need to recompute it even though
    // the old and new property values are identical.
    //
    // NOTE: This is also handled to some degree by
    // LayoutObject::AdjustStyleDifference. We should probably re-distribute
    // the responsibilities between these two locations.
    if ((GetCurrentColor() != other.GetCurrentColor() ||
         GetInternalVisitedCurrentColor() !=
             other.GetInternalVisitedCurrentColor()) &&
        HasPropertyDependingOnCurrentColor()) {
      return true;
    }
  }

  if ((field_diff & kBorderVisual) && !BorderVisuallyEqual(other)) {
    return true;
  }

  if ((field_diff & kBorderOutlineVisitedColor) &&
      BorderOutlineVisitedColorChanged(other)) {
    return true;
  }

  if (PaintImagesInternal()) {
    for (const auto& image : PaintImagesInternal()->Images()) {
      DCHECK(image);
      if (DiffNeedsPaintInvalidationForPaintImage(*image, other, document)) {
        return true;
      }
    }
  }

  return false;
}

bool ComputedStyle::DiffNeedsPaintInvalidationForPaintImage(
    const StyleImage& image,
    const ComputedStyle& other,
    const Document& document) const {
  // https://crbug.com/835589: early exit when paint target is associated with
  // a link.
  if (InsideLink() != EInsideLink::kNotInsideLink) {
    return false;
  }

  CSSPaintValue* value = To<CSSPaintValue>(image.CssValue());

  // NOTE: If the invalidation properties vectors are null, we are invalid as
  // we haven't yet been painted (and can't provide the invalidation
  // properties yet).
  if (!value->NativeInvalidationProperties(document) ||
      !value->CustomInvalidationProperties(document)) {
    return true;
  }

  if (!PropertiesEqual(*value->NativeInvalidationProperties(document), other)) {
    return true;
  }

  if (!CustomPropertiesEqual(*value->CustomInvalidationProperties(document),
                             other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::PropertiesEqual(const Vector<CSSPropertyID>& properties,
                                    const ComputedStyle& other) const {
  for (CSSPropertyID property_id : properties) {
    // TODO(ikilpatrick): remove IsInterpolableProperty check once
    // CSSPropertyEquality::PropertiesEqual correctly handles all properties.
    const CSSProperty& property = CSSProperty::Get(property_id);
    if (!property.IsInterpolable() ||
        !CSSPropertyEquality::PropertiesEqual(PropertyHandle(property), *this,
                                              other)) {
      return false;
    }
  }

  return true;
}

bool ComputedStyle::CustomPropertiesEqual(
    const Vector<AtomicString>& properties,
    const ComputedStyle& other) const {
  // Short-circuit if neither of the styles have custom properties.
  if (!HasVariables() && !other.HasVariables()) {
    return true;
  }

  for (const AtomicString& property_name : properties) {
    if (!base::ValuesEquivalent(GetVariableData(property_name),
                                other.GetVariableData(property_name))) {
      return false;
    }
    if (!base::ValuesEquivalent(GetVariableValue(property_name),
                                other.GetVariableValue(property_name))) {
      return false;
    }
  }

  return true;
}

bool ComputedStyle::PotentialCompositingReasonsFor3DTransformChanged(
    const ComputedStyle& other) const {
  // Compositing reasons for 3D transforms depend on the LayoutObject type (see:
  // |LayoutObject::HasTransformRelatedProperty|)) This will return true for
  // some LayoutObjects that end up not supporting transforms.
  return CompositingReasonFinder::PotentialCompositingReasonsFor3DTransform(
             *this) !=
         CompositingReasonFinder::PotentialCompositingReasonsFor3DTransform(
             other);
}

bool ComputedStyle::DiffNeedsRecomputeVisualOverflow(
    const ComputedStyle& other,
    uint64_t field_diff) const {
  if (field_diff & kVisualOverflow) {
    return true;
  }

  if ((field_diff & kBorderImage) && !BorderVisualOverflowEqual(other)) {
    return true;
  }

  if ((field_diff & kBorderWidth) &&
      (HasBorderShape() || other.HasBorderShape())) {
    return true;
  }

  if ((field_diff & kOutline) && !OutlineVisuallyEqual(other)) {
    return true;
  }

  if ((field_diff & kTextDecoration) &&
      TextDecorationVisualOverflowChanged(other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::DiffCompositingReasonsChanged(const ComputedStyle& other,
                                                  uint64_t field_diff) const {
  if (field_diff & kCompositing) {
    return true;
  }

  if (UsedTransformStyle3D() != other.UsedTransformStyle3D()) {
    return true;
  }

  if (ContainsPaint() != other.ContainsPaint()) {
    return true;
  }

  if (IsOverflowVisibleAlongBothAxes() !=
      other.IsOverflowVisibleAlongBothAxes()) {
    return true;
  }

  if (PotentialCompositingReasonsFor3DTransformChanged(other)) {
    return true;
  }

  return false;
}

bool ComputedStyle::HasCSSPaintImagesUsingCustomProperty(
    const AtomicString& custom_property_name,
    const Document& document) const {
  if (PaintImagesInternal()) {
    for (const auto& image : PaintImagesInternal()->Images()) {
      DCHECK(image);
      // IsPaintImage is true for CSS Paint images only, please refer to the
      // constructor of StyleGeneratedImage.
      if (image->IsPaintImage()) {
        return To<StyleGeneratedImage>(image.Get())
            ->IsUsingCustomProperty(custom_property_name, document);
      }
    }
  }
  return false;
}

static bool HasPropertyThatCreatesStackingContext(
    const StyleWillChangeData* will_change,
    bool allows_z_index) {
  if (!will_change) {
    return false;
  }
  for (CSSPropertyID id : will_change->resolved_longhand_ids) {
    switch (id) {
      case CSSPropertyID::kOpacity:
      case CSSPropertyID::kTransform:
      case CSSPropertyID::kTransformStyle:
      case CSSPropertyID::kPerspective:
      case CSSPropertyID::kTranslate:
      case CSSPropertyID::kRotate:
      case CSSPropertyID::kScale:
      case CSSPropertyID::kOffsetPath:
      case CSSPropertyID::kOffsetPosition:
      case CSSPropertyID::kMaskImage:
      case CSSPropertyID::kWebkitMaskBoxImageSource:
      case CSSPropertyID::kClipPath:
      case CSSPropertyID::kWebkitBoxReflect:
      case CSSPropertyID::kFilter:
      case CSSPropertyID::kBackdropFilter:
      case CSSPropertyID::kPosition:
      case CSSPropertyID::kMixBlendMode:
      case CSSPropertyID::kIsolation:
      case CSSPropertyID::kContain:
      case CSSPropertyID::kViewTransitionName:
        return true;
      case CSSPropertyID::kZIndex:
        if (allows_z_index) {
          return true;
        }
        break;
      default:
        break;
    }
  }
  return false;
}

bool ComputedStyle::RequireTransformOrigin(
    ApplyTransformOrigin apply_origin,
    ApplyMotionPath apply_motion_path) const {
  // transform-origin brackets the transform with translate operations.
  // Optimize for the case where the only transform is a translation, since the
  // transform-origin is irrelevant in that case.
  if (apply_origin != kIncludeTransformOrigin) {
    return false;
  }

  if (apply_motion_path == kIncludeMotionPath) {
    return true;
  }

  for (const auto& operation : Transform().Operations()) {
    TransformOperation::OperationType type = operation->GetType();
    if (type != TransformOperation::kTranslateX &&
        type != TransformOperation::kTranslateY &&
        type != TransformOperation::kTranslate &&
        type != TransformOperation::kTranslateZ &&
        type != TransformOperation::kTranslate3D) {
      return true;
    }
  }

  return Scale() || Rotate();
}

InterpolationQuality ComputedStyle::GetInterpolationQuality() const {
  if (ImageRendering() == EImageRendering::kPixelated ||
      ImageRendering() == EImageRendering::kCrispEdges) {
    return kInterpolationNone;
  }

  if (ImageRendering() == EImageRendering::kWebkitOptimizeContrast) {
    return kInterpolationLow;
  }

  return GetDefaultInterpolationQuality();
}

ETransformBox ComputedStyle::UsedTransformBox(
    TransformBoxContext box_context) const {
  ETransformBox transform_box = TransformBox();
  if (box_context == TransformBoxContext::kSvg) {
    // For SVG elements without associated CSS layout box, the used value for
    // content-box is fill-box and for border-box is stroke-box.
    switch (transform_box) {
      case ETransformBox::kContentBox:
        transform_box = ETransformBox::kFillBox;
        break;
      case ETransformBox::kBorderBox:
        transform_box = ETransformBox::kStrokeBox;
        break;
      case ETransformBox::kFillBox:
      case ETransformBox::kStrokeBox:
      case ETransformBox::kViewBox:
        break;
    }
    // If transform-box is stroke-box and the element has "vector-effect:
    // non-scaling-stroke", then the used transform-box is fill-box.
    if (transform_box == ETransformBox::kStrokeBox &&
        VectorEffect() == EVectorEffect::kNonScalingStroke) {
      transform_box = ETransformBox::kFillBox;
    }
  } else {
    // For elements with associated CSS layout box, the used value for fill-box
    // is content-box and for stroke-box and view-box is border-box.
    switch (transform_box) {
      case ETransformBox::kContentBox:
      case ETransformBox::kBorderBox:
        break;
      case ETransformBox::kFillBox:
        transform_box = ETransformBox::kContentBox;
        break;
      case ETransformBox::kStrokeBox:
      case ETransformBox::kViewBox:
        transform_box = ETransformBox::kBorderBox;
        break;
    }
  }
  return transform_box;
}

void ComputedStyle::ApplyTransform(
    gfx::Transform& result,
    const LayoutBox* box,
    const PhysicalRect& reference_box,
    ApplyTransformOperations apply_operations,
    ApplyTransformOrigin apply_origin,
    ApplyMotionPath apply_motion_path,
    ApplyIndependentTransformProperties apply_independent_transform_properties)
    const {
  ApplyTransform(result, box, gfx::RectF(reference_box), apply_operations,
                 apply_origin, apply_motion_path,
                 apply_independent_transform_properties);
}

void ComputedStyle::ApplyTransform(
    gfx::Transform& result,
    const LayoutBox* box,
    const gfx::RectF& bounding_box,
    ApplyTransformOperations apply_operations,
    ApplyTransformOrigin apply_origin,
    ApplyMotionPath apply_motion_path,
    ApplyIndependentTransformProperties apply_independent_transform_properties)
    const {
  if (!HasOffset()) {
    apply_motion_path = kExcludeMotionPath;
  }
  bool apply_transform_origin =
      RequireTransformOrigin(apply_origin, apply_motion_path);

  float origin_x = 0;
  float origin_y = 0;
  float origin_z = 0;

  const gfx::SizeF& box_size = bounding_box.size();
  if (apply_transform_origin ||
      // We need to calculate originX and originY for applying motion path.
      apply_motion_path == kIncludeMotionPath) {
    origin_x = FloatValueForLength(GetTransformOrigin().X(), box_size.width()) +
               bounding_box.x();
    origin_y =
        FloatValueForLength(GetTransformOrigin().Y(), box_size.height()) +
        bounding_box.y();
    if (apply_transform_origin) {
      origin_z = GetTransformOrigin().Z();
      result.Translate3d(origin_x, origin_y, origin_z);
    }
  }

  if (apply_independent_transform_properties ==
      kIncludeIndependentTransformProperties) {
    if (Translate()) {
      Translate()->Apply(result, box_size);
    }

    if (Rotate()) {
      Rotate()->Apply(result, box_size);
    }

    if (Scale()) {
      Scale()->Apply(result, box_size);
    }
  }

  if (apply_motion_path == kIncludeMotionPath) {
    ApplyMotionPathTransform(origin_x, origin_y, box, bounding_box, result);
  }

  if (apply_operations == kIncludeTransformOperations) {
    for (const auto& operation : Transform().Operations()) {
      operation->Apply(result, box_size);
    }
  }

  if (apply_transform_origin) {
    result.Translate3d(-origin_x, -origin_y, -origin_z);
  }
}

namespace {

gfx::RectF GetReferenceBox(const LayoutBox* box, CoordBox coord_box) {
  if (box) {
    if (const LayoutBox* container = box->ContainingBox()) {
      // In SVG contexts, all values behave as view-box.
      if (box->IsSVG()) {
        return gfx::RectF(SVGViewportResolver(*box).ResolveViewport());
      }
      // https://drafts.csswg.org/css-box-4/#typedef-coord-box
      switch (coord_box) {
        case CoordBox::kFillBox:
        case CoordBox::kContentBox:
          return gfx::RectF(container->PhysicalContentBoxRect());
        case CoordBox::kPaddingBox:
          return gfx::RectF(container->PhysicalPaddingBoxRect());
        case CoordBox::kViewBox:
        case CoordBox::kStrokeBox:
        case CoordBox::kBorderBox:
          return gfx::RectF(container->PhysicalBorderBoxRect());
      }
    }
  }
  // As the motion path calculations can be called before all the layout
  // has been correctly calculated, we can end up here.
  return gfx::RectF();
}

gfx::PointF GetOffsetFromContainingBox(const LayoutBox* box) {
  if (box) {
    if (const LayoutBox* container = box->ContainingBox()) {
      gfx::PointF offset = box->LocalToAncestorPoint(
          gfx::PointF(), container, {MapCoordinatesMode::kIgnoreTransforms});
      return offset;
    }
  }
  return {0, 0};
}

// https://drafts.csswg.org/motion/#offset-position-property
gfx::PointF GetStartingPointOfThePath(
    const gfx::PointF& offset_from_reference_box,
    const LengthPoint& offset_position,
    const gfx::SizeF& reference_box_size) {
  if (offset_position.X().IsAuto()) {
    return offset_from_reference_box;
  }
  if (offset_position.X().IsNone()) {
    // Currently all the use cases will behave as "at center".
    return PointForLengthPoint(
        LengthPoint(Length::Percent(50), Length::Percent(50)),
        reference_box_size);
  }
  return PointForLengthPoint(offset_position, reference_box_size);
}

Path MakeContouredMotionPath(const ContouredRect& rect) {
  PathBuilder builder;
  builder.MoveTo(rect.TopLeftCorner().End());
  builder.AddCorner(rect.TopRightCorner());
  builder.AddCorner(rect.BottomRightCorner());
  builder.AddCorner(rect.BottomLeftCorner());
  builder.AddCorner(rect.TopLeftCorner());
  builder.Close();
  Path path = builder.Finalize();
  // Concave corner-shapes (e.g. notch, scoop) with radii large enough to
  // collapse a side to zero self-intersect into spikes outside the painted
  // fill; sample the simplified fill contour so the motion path tracks the
  // painted border instead.
  if (rect.HasCollapsedSides() && !rect.GetCornerCurvature().IsConvex()) {
    SkPath simplified;
    if (Simplify(path.GetSkPath(), &simplified)) {
      return Path(simplified);
    }
  }
  return path;
}

}  // namespace

PointAndTangent ComputedStyle::CalculatePointAndTangentOnBasicShape(
    const BasicShape& shape,
    const gfx::PointF& starting_point,
    const gfx::SizeF& reference_box_size) const {
  Path path;
  if (const auto* circle_or_ellipse =
          DynamicTo<BasicShapeWithCenterAndRadii>(shape);
      circle_or_ellipse && !circle_or_ellipse->HasExplicitCenter()) {
    // For all <basic-shape>s, if they accept an at <position> argument
    // but that argument is omitted, and the element defines
    // an offset starting position via offset-position,
    // it uses the specified offset starting position for that argument.
    path = circle_or_ellipse->GetPathFromCenter(
        starting_point, gfx::RectF(reference_box_size), /*path_scale=*/1.f);
  } else {
    path = shape.GetPath(gfx::RectF(reference_box_size), EffectiveZoom(),
                         /*path_scale=*/1.f);
  }
  float shape_length = path.length();
  float path_length = FloatValueForLength(OffsetDistance(), shape_length);
  // All the shapes are closed at this point.
  if (shape_length > 0) {
    path_length = fmod(path_length, shape_length);
    if (path_length < 0) {
      path_length += shape_length;
    }
  }
  return path.PointAndNormalAtLength(path_length);
}

PointAndTangent ComputedStyle::CalculatePointAndTangentOnRay(
    const StyleRay& ray,
    const LayoutBox* box,
    const gfx::PointF& starting_point,
    const gfx::SizeF& reference_box_size) const {
  float ray_length =
      ray.CalculateRayPathLength(starting_point, reference_box_size);
  if (ray.Contain() && box) {
    // The length of the offset path is reduced so that the element stays
    // within the containing block even at offset-distance: 100%.
    // Specifically, the path’s length is reduced by half the width
    // or half the height of the element’s border box,
    // whichever is larger, and floored at zero.
    const PhysicalRect border_box_rect = box->PhysicalBorderBoxRect();
    const float largest_side = std::max(border_box_rect.Width().ToFloat(),
                                        border_box_rect.Height().ToFloat());
    ray_length -= largest_side / 2;
    ray_length = std::max(ray_length, 0.f);
  }
  const float path_length = FloatValueForLength(OffsetDistance(), ray_length);
  return ray.PointAndNormalAtLength(starting_point, path_length);
}

PointAndTangent ComputedStyle::CalculatePointAndTangentOnPath(
    const Path& path,
    float zoom) const {
  float path_length = path.length();
  float float_distance =
      FloatValueForLength(OffsetDistance(), path_length * zoom) / zoom;
  float computed_distance;
  if (path.IsClosed() && path_length > 0) {
    computed_distance = fmod(float_distance, path_length);
    if (computed_distance < 0) {
      computed_distance += path_length;
    }
  } else {
    computed_distance = ClampTo<float>(float_distance, 0, path_length);
  }
  PointAndTangent path_position =
      path.PointAndNormalAtLength(computed_distance);
  path_position.point.Scale(zoom, zoom);
  return path_position;
}

void ComputedStyle::ApplyMotionPathTransform(float origin_x,
                                             float origin_y,
                                             const LayoutBox* box,
                                             const gfx::RectF& bounding_box,
                                             gfx::Transform& transform) const {
  const OffsetPathOperation* offset_path = OffsetPath();
  if (!offset_path) {
    return;
  }

  const LengthPoint& position = OffsetPosition();
  const StyleOffsetRotation& rotate = OffsetRotate();
  CoordBox coord_box = offset_path->GetCoordBox();

  PointAndTangent path_position;
  if (const auto* shape_operation =
          DynamicTo<ShapeOffsetPathOperation>(offset_path)) {
    const BasicShape& basic_shape = shape_operation->GetBasicShape();
    switch (basic_shape.GetType()) {
      case BasicShape::kStylePathType: {
        const StylePath& path = To<StylePath>(basic_shape);
        path_position = CalculatePointAndTangentOnPath(path.GetUnzoomedPath(),
                                                       EffectiveZoom());
        break;
      }
      case BasicShape::kStyleRayType: {
        const gfx::RectF reference_box = GetReferenceBox(box, coord_box);
        const gfx::PointF offset_from_reference_box =
            GetOffsetFromContainingBox(box) - reference_box.OffsetFromOrigin();
        const gfx::SizeF& reference_box_size = reference_box.size();
        const StyleRay& ray = To<StyleRay>(basic_shape);
        // Specifies the origin of the ray, where the ray’s line begins (the 0%
        // position). It’s resolved by using the <position> to position a 0x0
        // object area within the box’s containing block. If omitted, it uses
        // the offset starting position of the element, given by
        // offset-position. If the element doesn’t have an offset starting
        // position either, it behaves as at center.
        // NOTE: In current parsing implementation:
        // if `at position` is omitted, it will be computed as 50% 50%.
        gfx::PointF starting_point;
        if (ray.HasExplicitCenter() || position.X().IsNone()) {
          starting_point =
              PointForLengthPoint(ray.Center(), reference_box_size);
        } else {
          starting_point = GetStartingPointOfThePath(
              offset_from_reference_box, position, reference_box_size);
        }
        path_position = CalculatePointAndTangentOnRay(ray, box, starting_point,
                                                      reference_box_size);
        // `path_position.point` is now relative to the containing block.
        // Make it relative to the box.
        path_position.point -= offset_from_reference_box.OffsetFromOrigin();
        break;
      }
      case BasicShape::kBasicShapeCircleType:
      case BasicShape::kBasicShapeEllipseType:
      case BasicShape::kBasicShapeInsetType:
      case BasicShape::kBasicShapePolygonType:
      case BasicShape::kStyleShapeType: {
        const gfx::RectF reference_box = GetReferenceBox(box, coord_box);
        const gfx::PointF offset_from_reference_box =
            GetOffsetFromContainingBox(box) - reference_box.OffsetFromOrigin();
        const gfx::SizeF& reference_box_size = reference_box.size();
        const gfx::PointF starting_point = GetStartingPointOfThePath(
            offset_from_reference_box, position, reference_box_size);
        path_position = CalculatePointAndTangentOnBasicShape(
            basic_shape, starting_point, reference_box_size);
        // `path_position.point` is now relative to the containing block.
        // Make it relative to the box.
        path_position.point -= offset_from_reference_box.OffsetFromOrigin();
        break;
      }
    }
  } else if (IsA<CoordBoxOffsetPathOperation>(offset_path)) {
    if (box && box->ContainingBox()) {
      const ComputedStyle& style = box->ContainingBox()->Style();
      const gfx::RectF reference_box = GetReferenceBox(box, coord_box);
      const gfx::PointF offset_from_reference_box =
          GetOffsetFromContainingBox(box) - reference_box.OffsetFromOrigin();
      const gfx::SizeF& reference_box_size = reference_box.size();
      const bool has_ordinary_rounded_corners =
          style.CornerTopLeftShape() == Superellipse::Round() &&
          style.CornerTopRightShape() == Superellipse::Round() &&
          style.CornerBottomRightShape() == Superellipse::Round() &&
          style.CornerBottomLeftShape() == Superellipse::Round();
      if (has_ordinary_rounded_corners) {
        BasicShapeInset* inset = MakeGarbageCollected<BasicShapeInset>();
        inset->SetTop(Length::Fixed(0));
        inset->SetBottom(Length::Fixed(0));
        inset->SetLeft(Length::Fixed(0));
        inset->SetRight(Length::Fixed(0));
        inset->SetTopLeftRadius(style.BorderTopLeftRadius());
        inset->SetTopRightRadius(style.BorderTopRightRadius());
        inset->SetBottomRightRadius(style.BorderBottomRightRadius());
        inset->SetBottomLeftRadius(style.BorderBottomLeftRadius());
        const gfx::PointF starting_point = GetStartingPointOfThePath(
            offset_from_reference_box, position, reference_box_size);
        path_position = CalculatePointAndTangentOnBasicShape(
            *inset, starting_point, reference_box_size);
      } else {
        // Use the contoured border geometry so that the path follows
        // corner-shape in addition to border-radius.
        const ContouredRect contoured_rect =
            ContouredBorderGeometry::ContouredBorder(
                style,
                PhysicalRect(PhysicalOffset(),
                             PhysicalSize::FromSizeFRound(reference_box_size)));
        path_position = CalculatePointAndTangentOnPath(
            MakeContouredMotionPath(contoured_rect), 1);
      }
      // `path_position.point` is now relative to the containing block.
      // Make it relative to the box.
      path_position.point -= offset_from_reference_box.OffsetFromOrigin();
    }
  } else {
    const auto* url_operation =
        DynamicTo<ReferenceOffsetPathOperation>(offset_path);
    SVGResource* resource = url_operation->Resource();
    if (!resource) {
      return;
    }
    // TODO(crbug.com/576326793): Using Usage::kContent here means that
    // forced-layout queries (e.g., getBBox) on elements with offset-path in
    // a display-locked subtree incorrectly use an empty (i.e., blocked by
    // display locking) offset-path. Supporting layout queries requires adding
    // a layout usage mode and plumbing the client LayoutObject/Node (including
    // for SVG children, where transform_helper passes a null box) to ensure
    // forced-layout updates on a locked subtree (e.g., lockedPath.getBBox())
    // don't let unlocked elements resolve a paint-locked offset-path during
    // layout and paint with it.
    const auto* target = DynamicTo<SVGGeometryElement>(
        resource->Target(SVGResource::Usage::kContent));
    Path path;
    if (!target || !target->GetComputedStyle()) {
      // Failure to find a shape should be equivalent to a "m0,0" path.
      path = PathBuilder().MoveTo({0, 0}).Finalize();
    } else {
      path = target->AsPath();
    }
    path_position = CalculatePointAndTangentOnPath(path, 1);
  }

  if (rotate.type == OffsetRotationType::kFixed) {
    path_position.tangent_in_degrees = 0;
  }

  transform.Translate(path_position.point.x() - origin_x,
                      path_position.point.y() - origin_y);
  transform.Rotate(path_position.tangent_in_degrees + rotate.angle);

  const LengthPoint& anchor = OffsetAnchor();
  if (!anchor.X().IsAuto()) {
    gfx::PointF anchor_point = PointForLengthPoint(anchor, bounding_box.size());
    anchor_point += bounding_box.OffsetFromOrigin();

    // Shift the origin back to transform-origin and then move it based on the
    // anchor.
    transform.Translate(origin_x - anchor_point.x(),
                        origin_y - anchor_point.y());
  }
}

bool ComputedStyle::CanRenderBorderImage() const {
  const StyleImage* border_image = BorderImage().GetImage();
  return border_image && border_image->CanRender() && border_image->IsLoaded();
}

const CounterDirectiveMap* ComputedStyle::GetCounterDirectives() const {
  return CounterDirectivesInternal().get();
}

const CounterDirectives ComputedStyle::GetCounterDirectives(
    const AtomicString& identifier) const {
  if (GetCounterDirectives()) {
    auto it = GetCounterDirectives()->find(identifier);
    if (it != GetCounterDirectives()->end()) {
      return it->value;
    }
  }
  return CounterDirectives();
}

Hyphenation* ComputedStyle::GetHyphenation() const {
  if (GetHyphens() != Hyphens::kAuto) {
    return nullptr;
  }
  if (const LayoutLocale* locale = GetFontDescription().Locale()) {
    return locale->GetHyphenation();
  }
  return nullptr;
}

Hyphenation* ComputedStyle::GetHyphenationWithLimits() const {
  if (Hyphenation* hyphenation = GetHyphenation()) {
    const StyleHyphenateLimitChars& limits = HyphenateLimitChars();
    hyphenation->SetLimits(limits.MinBeforeChars(), limits.MinAfterChars(),
                           limits.MinWordChars());
    return hyphenation;
  }
  return nullptr;
}

const AtomicString& ComputedStyle::HyphenString() const {
  const AtomicString& hyphenation_string = HyphenationString();
  if (!hyphenation_string.IsNull()) {
    return hyphenation_string;
  }

  // FIXME: This should depend on locale.
  static base::NoDestructor<AtomicString> hyphen_minus_string{
      base::span_from_ref(uchar::kHyphenMinus)};
  static base::NoDestructor<AtomicString> hyphen_string{
      base::span_from_ref(uchar::kHyphen)};
  const SimpleFontData* primary_font = GetFont()->PrimaryFont();
  DCHECK(primary_font);
  return primary_font && primary_font->GlyphForCharacter(uchar::kHyphen)
             ? *hyphen_string
             : *hyphen_minus_string;
}

ETextAlign ComputedStyle::GetTextAlign(bool is_last_line) const {
  if (!is_last_line) {
    return GetTextAlign();
  }

  // When this is the last line of a block, or the line ends with a forced line
  // break.
  // https://drafts.csswg.org/css-text-3/#propdef-text-align-last
  switch (TextAlignLast()) {
    case ETextAlignLast::kStart:
      return ETextAlign::kStart;
    case ETextAlignLast::kEnd:
      return ETextAlign::kEnd;
    case ETextAlignLast::kLeft:
      return ETextAlign::kLeft;
    case ETextAlignLast::kRight:
      return ETextAlign::kRight;
    case ETextAlignLast::kCenter:
      return ETextAlign::kCenter;
    case ETextAlignLast::kJustify:
      return ETextAlign::kJustify;
    case ETextAlignLast::kMatchParent:
      return ETextAlign::kMatchParent;
    case ETextAlignLast::kAuto:
      ETextAlign text_align = GetTextAlign();
      if (text_align == ETextAlign::kJustify) {
        return ETextAlign::kStart;
      }
      return text_align;
  }
  NOTREACHED();
}

namespace {

// Disabling CSSTextTransformGeorgianUppercase restores the legacy mapping so we
// can roll back if missing-glyph regressions appear after launch.
// Original workaround: https://crrev.com/c/1205712.
// TODO(crbug.com/40127672): Remove this helper and its character utilities with
// the kill switch two milestones after the Stable launch, if rollback is no
// longer needed.
String ApplyLegacyGeorgianUppercaseWorkaround(const String& text) {
  if (text.IsNull() || text.Is8Bit()) {
    return text;
  }
  StringBuilder result;
  result.ReserveCapacity(text.length());
  for (UChar character : text.Span16()) {
    if (unicode::IsModernGeorgianUppercase(character)) {
      result.Append(unicode::LowercaseModernGeorgianUppercase(character));
    } else {
      result.Append(character);
    }
  }
  return result.ReleaseString();
}

String ApplyFullwidthTransform(const String& text,
                               TextOffsetMap* offset_map,
                               bool preserve_white_space) {
  StringBuilder result;
  result.ReserveCapacity(text.length());

  for (UChar32 code_point : text) {
    // Non-BMP characters are not affected by full-width. Since all the
    // transformations are from BMP to BMP, offset_map remains unchanged.
    if (!U_IS_BMP(code_point)) {
      result.Append(code_point);
      continue;
    }

    // Per CSS Text Level 3, spaces (U+0020) are transformed to ideographic
    // spaces (U+3000) only when white space is preserved. Spaces that will be
    // collapsed during white space processing should not be transformed.
    UChar32 transformed_char;
    if (code_point == uchar::kSpace && !preserve_white_space) {
      transformed_char = code_point;
    } else {
      transformed_char = unicode::FullwidthVariant(code_point);
    }
    result.Append(transformed_char);
  }

  return result.ReleaseString();
}

String ApplyFullSizeKanaTransform(const String& text,
                                  TextOffsetMap* offset_map) {
  StringBuilder result;
  result.ReserveCapacity(text.length());

  wtf_size_t source_offset = 0;
  wtf_size_t target_offset = 0;

  for (UChar32 code_point : text) {
    UChar32 transformed = unicode::FullSizeKanaVariant(code_point);

    wtf_size_t source_len = U16_LENGTH(code_point);
    wtf_size_t target_len = U16_LENGTH(transformed);

    source_offset += source_len;
    target_offset += target_len;

    // Update offset_map when the transform changes the UTF-16 length.
    if (offset_map && source_len != target_len) {
      offset_map->Append(source_offset, target_offset);
    }

    result.Append(transformed);
  }

  return result.ReleaseString();
}

String ApplyMathAutoTransform(const String& text, TextOffsetMap* offset_map) {
  if (text.length() != 1) {
    return text;
  }
  UChar character = text[0];
  UChar32 transformed_char = unicode::ItalicMathVariant(text[0]);
  if (transformed_char == static_cast<UChar32>(character)) {
    return text;
  }

  Vector<UChar> transformed_text(U16_LENGTH(transformed_char));
  int i = 0;
  U16_APPEND_UNSAFE(transformed_text, i, transformed_char);
  String transformed_string = String(transformed_text);
  if (offset_map) {
    offset_map->Append(text.length(), transformed_string.length());
  }
  return transformed_string;
}

}  // namespace

String ComputedStyle::ApplyTextTransform(const String& text,
                                         UChar32 previous_character,
                                         TextOffsetMap* offset_map) const {
  ETextTransform transform = TextTransform();

  if (transform == ETextTransform::kNone) {
    return text;
  }
  if (transform == ETextTransform::kMathAuto) {
    return ApplyMathAutoTransform(text, offset_map);
  }

  String result = text;

  // Apply transforms in spec order: case, then full-width, then full-size-kana.
  if (EnumHasFlags(transform, ETextTransform::kCapitalize)) {
    if (RuntimeEnabledFeatures::ICUCapitalizationEnabled()) {
      const LayoutLocale* locale = GetFontDescription().Locale();
      CaseMap case_map(locale ? locale->CaseMapLocale() : CaseMap::Locale());
      if (RuntimeEnabledFeatures::
              CapitalizeAfterSupplementaryCharacterFixEnabled()) {
        result = case_map.ToTitle(result, offset_map, previous_character);
      } else {
        result = case_map.ToTitle(result, offset_map,
                                  static_cast<UChar>(previous_character));
      }
    } else {
      result = Capitalize(result, previous_character);
    }
  } else if (EnumHasFlags(transform, ETextTransform::kUppercase)) {
    const LayoutLocale* locale = GetFontDescription().Locale();
    CaseMap case_map(locale ? locale->CaseMapLocale() : CaseMap::Locale());
    result = case_map.ToUpper(result, offset_map);
    if (!RuntimeEnabledFeatures::CSSTextTransformGeorgianUppercaseEnabled()) {
      result = ApplyLegacyGeorgianUppercaseWorkaround(result);
    }
  } else if (EnumHasFlags(transform, ETextTransform::kLowercase)) {
    const LayoutLocale* locale = GetFontDescription().Locale();
    CaseMap case_map(locale ? locale->CaseMapLocale() : CaseMap::Locale());
    result = case_map.ToLower(result, offset_map);
  }

  if (EnumHasFlags(transform, ETextTransform::kFullWidth)) {
    result = ApplyFullwidthTransform(result, offset_map,
                                     ShouldPreserveWhiteSpaces());
  }

  if (EnumHasFlags(transform, ETextTransform::kFullSizeKana)) {
    // full-size-kana can change the UTF-16 length of the text.
    // If a prior step already modified offset_map, we need to record the kana
    // offsets separately because ApplyFullSizeKanaTransform will record offsets
    // relative to its input (the intermediate string) and not the original.
    if (offset_map && !offset_map->IsEmpty()) {
      wtf_size_t intermediate_length = result.length();
      TextOffsetMap kana_map;
      result = ApplyFullSizeKanaTransform(result, &kana_map);
      if (!kana_map.IsEmpty()) {
        TextOffsetMap composed(text.length(), *offset_map, intermediate_length,
                               kana_map, result.length());
        *offset_map = std::move(composed);
      }
    } else {
      result = ApplyFullSizeKanaTransform(result, offset_map);
    }
  }

  return result;
}

const AtomicString& ComputedStyle::TextEmphasisMarkString() const {
  switch (GetTextEmphasisMark()) {
    case TextEmphasisMark::kNone:
      return g_null_atom;
    case TextEmphasisMark::kCustom:
      return TextEmphasisCustomMark();
    case TextEmphasisMark::kDot: {
      static base::NoDestructor<AtomicString> filled_dot_string{
          base::span_from_ref(uchar::kBullet)};
      static base::NoDestructor<AtomicString> open_dot_string{
          base::span_from_ref(uchar::kWhiteBullet)};
      return GetTextEmphasisFill() == TextEmphasisFill::kFilled
                 ? *filled_dot_string
                 : *open_dot_string;
    }
    case TextEmphasisMark::kCircle: {
      static base::NoDestructor<AtomicString> filled_circle_string{
          base::span_from_ref(uchar::kBlackCircle)};
      static base::NoDestructor<AtomicString> open_circle_string{
          base::span_from_ref(uchar::kWhiteCircle)};
      return GetTextEmphasisFill() == TextEmphasisFill::kFilled
                 ? *filled_circle_string
                 : *open_circle_string;
    }
    case TextEmphasisMark::kDoubleCircle: {
      static base::NoDestructor<AtomicString> filled_double_circle_string{
          base::span_from_ref(uchar::kFisheye)};
      static base::NoDestructor<AtomicString> open_double_circle_string{
          base::span_from_ref(uchar::kBullseye)};
      return GetTextEmphasisFill() == TextEmphasisFill::kFilled
                 ? *filled_double_circle_string
                 : *open_double_circle_string;
    }
    case TextEmphasisMark::kTriangle: {
      static base::NoDestructor<AtomicString> filled_triangle_string{
          base::span_from_ref(uchar::kBlackUpPointingTriangle)};
      static base::NoDestructor<AtomicString> open_triangle_string{
          base::span_from_ref(uchar::kWhiteUpPointingTriangle)};
      return GetTextEmphasisFill() == TextEmphasisFill::kFilled
                 ? *filled_triangle_string
                 : *open_triangle_string;
    }
    case TextEmphasisMark::kSesame: {
      static base::NoDestructor<AtomicString> filled_sesame_string{
          base::span_from_ref(uchar::kSesameDot)};
      static base::NoDestructor<AtomicString> open_sesame_string{
          base::span_from_ref(uchar::kWhiteSesameDot)};
      return GetTextEmphasisFill() == TextEmphasisFill::kFilled
                 ? *filled_sesame_string
                 : *open_sesame_string;
    }
    case TextEmphasisMark::kAuto:
      NOTREACHED();
  }

  NOTREACHED();
}

LineLogicalSide ComputedStyle::GetTextEmphasisLineLogicalSide() const {
  TextEmphasisPosition position = GetTextEmphasisPosition();
  if (RuntimeEnabledFeatures::TextEmphasisPositionAutoEnabled() &&
      position == TextEmphasisPosition::kAuto) {
    if (IsHorizontalWritingMode()) {
      // In Chinese, emphasis marks appear below the text.
      // https://drafts.csswg.org/css-text-decor/#text-emphasis-position-property
      const LayoutLocale* locale = GetFontDescription().Locale();
      if (locale && locale->IsMacrolanguageChinese()) {
        return LineLogicalSide::kUnder;
      }
      return LineLogicalSide::kOver;
    }
    switch (GetWritingMode()) {
      case WritingMode::kVerticalRl:
      case WritingMode::kVerticalLr:
      case WritingMode::kSidewaysRl:
        return LineLogicalSide::kOver;
      case WritingMode::kSidewaysLr:
        return LineLogicalSide::kUnder;
      default:
        NOTREACHED();
    }
  }

  if (IsHorizontalWritingMode()) {
    return IsOver(position) ? LineLogicalSide::kOver : LineLogicalSide::kUnder;
  }
  if (GetWritingMode() != WritingMode::kSidewaysLr) {
    return IsRight(position) ? LineLogicalSide::kOver : LineLogicalSide::kUnder;
  }
  return IsLeft(position) ? LineLogicalSide::kOver : LineLogicalSide::kUnder;
}

FontBaseline ComputedStyle::GetFontBaseline() const {
  // CssDominantBaseline() always returns kAuto for non-SVG elements,
  // and never returns kUseScript, kNoChange, and kResetSize.
  // See StyleAdjuster::AdjustComputedStyle().
  switch (CssDominantBaseline()) {
    case EDominantBaseline::kAuto:
      break;
    case EDominantBaseline::kMiddle:
      return FontBaseline::kXMiddle;
    case EDominantBaseline::kAlphabetic:
      return FontBaseline::kAlphabetic;
    case EDominantBaseline::kHanging:
      return FontBaseline::kHanging;
    case EDominantBaseline::kCentral:
      return FontBaseline::kCentral;
    case EDominantBaseline::kTextBeforeEdge:
      return FontBaseline::kTextOver;
    case EDominantBaseline::kTextAfterEdge:
      return FontBaseline::kTextUnder;
    case EDominantBaseline::kIdeographic:
      return FontBaseline::kIdeographicUnder;
    case EDominantBaseline::kMathematical:
      return FontBaseline::kMath;

    case EDominantBaseline::kUseScript:
    case EDominantBaseline::kNoChange:
    case EDominantBaseline::kResetSize:
      NOTREACHED();
  }

  // Vertical flow (except 'text-orientation: sideways') uses ideographic
  // central baseline.
  // https://drafts.csswg.org/css-writing-modes-3/#text-baselines
  return !GetFontDescription().IsVerticalAnyUpright()
             ? FontBaseline::kAlphabetic
             : FontBaseline::kCentral;
}

FontHeight ComputedStyle::GetFontHeight(FontBaseline baseline) const {
  if (const SimpleFontData* font_data = GetFont()->PrimaryFont()) {
    return font_data->GetFontMetrics().GetFontHeight(baseline);
  }
  return FontHeight();
}

bool ComputedStyle::TextDecorationVisualOverflowChanged(
    const ComputedStyle& o) const {
  const AppliedTextDecorationVector& applied_with_this =
      AppliedTextDecorations();
  const AppliedTextDecorationVector& applied_with_other =
      o.AppliedTextDecorations();
  if (applied_with_this.size() != applied_with_other.size()) {
    return true;
  }
  for (auto decoration_index = 0u; decoration_index < applied_with_this.size();
       ++decoration_index) {
    const AppliedTextDecoration& decoration_from_this =
        applied_with_this[decoration_index];
    const AppliedTextDecoration& decoration_from_other =
        applied_with_other[decoration_index];
    if (decoration_from_this.Thickness() != decoration_from_other.Thickness() ||
        decoration_from_this.UnderlineOffset() !=
            decoration_from_other.UnderlineOffset() ||
        decoration_from_this.Style() != decoration_from_other.Style() ||
        decoration_from_this.Lines() != decoration_from_other.Lines() ||
        decoration_from_this.DecorationInset() !=
            decoration_from_other.DecorationInset() ||
        decoration_from_this.BoxDecorationBreak() !=
            decoration_from_other.BoxDecorationBreak()) {
      return true;
    }
  }
  if (GetTextUnderlinePosition() != o.GetTextUnderlinePosition()) {
    return true;
  }

  return false;
}

TextDecorationLine ComputedStyle::TextDecorationsInEffect() const {
  TextDecorationLine decorations = GetTextDecorationLine();
  if (const auto* base_decorations = BaseTextDecorationData()) {
    for (const AppliedTextDecoration& decoration : *base_decorations) {
      if (decoration.IsInEffect()) {
        decorations |= decoration.Lines();
      }
    }
  }
  return decorations;
}

namespace {

// Returns the decoration of the text-decoration properties of `style`.
AppliedTextDecoration TextDecorationOf(const ComputedStyle& style) {
  const Longhand& color_property = GetCSSPropertyTextDecorationColor();
  Color unvisited_color = color_property.ColorIncludingFallback(false, style);
  Color visited_color = unvisited_color;
  if (style.InsideLink() != EInsideLink::kNotInsideLink) {
    const CSSProperty* visited_property = color_property.GetVisitedProperty();
    DCHECK(visited_property);
    Color raw_visited =
        To<Longhand>(*visited_property).ColorIncludingFallback(true, style);
    visited_color = Color::FromColorSpace(
        raw_visited.GetColorSpace(), raw_visited.Param0(), raw_visited.Param1(),
        raw_visited.Param2(), unvisited_color.Alpha());
  }
  return AppliedTextDecoration(
      style.GetTextDecorationLine(), style.TextDecorationStyle(),
      unvisited_color, visited_color,
      style.InsideLink() == EInsideLink::kInsideVisitedLink,
      style.GetTextDecorationThickness(), style.TextUnderlineOffset(),
      style.GetTextDecorationInset(), style.BoxDecorationBreak());
}

}  // namespace

// static
bool ComputedStyle::IsVisibleTextDecoration(TextDecorationLine line,
                                            const StyleColor& color) {
  return line != TextDecorationLine::kNone &&
         !(color.IsAbsoluteColor() && color.GetColor().IsFullyTransparent());
}

bool ComputedStyle::PrecomputedHoverChangesTextDecoration(
    const ComputedStyle& hover_style) const {
  // Nothing changes if neither style shows the decoration.
  if (!IsVisibleTextDecoration(GetTextDecorationLine(),
                               TextDecorationColor()) &&
      !IsVisibleTextDecoration(hover_style.GetTextDecorationLine(),
                               hover_style.TextDecorationColor())) {
    return false;
  }
  if (GetTextDecorationLine() != hover_style.GetTextDecorationLine()) {
    return true;
  }
  const Longhand& color = GetCSSPropertyTextDecorationColor();
  if (color.ColorIncludingFallback(false, *this) !=
      color.ColorIncludingFallback(false, hover_style)) {
    return true;
  }
  if (InsideLink() != EInsideLink::kNotInsideLink) {
    const Longhand& visited_color =
        To<Longhand>(*color.GetVisitedProperty());
    if (visited_color.ColorIncludingFallback(true, *this) !=
        visited_color.ColorIncludingFallback(true, hover_style)) {
      return true;
    }
  }
  return false;
}

void ComputedStyle::CachePrecomputedHoverTextDecoration(
    Element& element) const {
  const ComputedStyle* hover_style =
      GetCachedPseudoElementStyle(kPseudoIdPrecomputedHover);
  CHECK(hover_style);
  if (!PrecomputedHoverChangesTextDecoration(*hover_style)) {
    return;
  }
  const bool is_current_visible =
      IsVisibleTextDecoration(GetTextDecorationLine(), TextDecorationColor());
  // If only the precomputed style shows the decoration (see
  // `StyleResolver::ValidPrecomputedHoverDiff()`), the decoration is that of
  // the precomputed style, transparent until it applies.
  const bool use_precomputed_decoration =
      !is_current_visible &&
      IsVisibleTextDecoration(hover_style->GetTextDecorationLine(),
                              hover_style->TextDecorationColor());
  AppliedTextDecoration decoration =
      TextDecorationOf(use_precomputed_decoration ? *hover_style : *this);
  if (use_precomputed_decoration) {
    decoration.SetColor(Color::kTransparent);
  }
  decoration.SetPrecomputedHoverState(
      {.is_current_visible = is_current_visible,
       .source_id = DOMNodeIds::IdForNode(&element)});
  EnsureCachedData().precomputed_hover_text_decoration_ =
      std::make_unique<StyleCachedData::PrecomputedHoverTextDecoration>(
          decoration);
}

AppliedTextDecorationVector* ComputedStyle::EnsureAppliedTextDecorationsCache()
    const {
  DCHECK(IsDecoratingBoxIncludingPrecomputedHover());

  if (!cached_data_ || !cached_data_->applied_text_decorations_) {
    AppliedTextDecorationVector* decorations =
        MakeGarbageCollected<AppliedTextDecorationVector>();

    if (const AppliedTextDecorationVector* base_decorations =
            BaseTextDecorationData()) {
      decorations->ReserveInitialCapacity(base_decorations->size() + 1u);
      *decorations = *base_decorations;
    }
    // A decoration that the precomputed :hover style changes is built when the
    // style is resolved, as only then is its source known (see
    // CachePrecomputedHoverTextDecoration()).
    const StyleCachedData::PrecomputedHoverTextDecoration* hover_decoration =
        cached_data_ ? cached_data_->precomputed_hover_text_decoration_.get()
                     : nullptr;
    decorations->push_back(hover_decoration ? hover_decoration->decoration
                                            : TextDecorationOf(*this));
    EnsureCachedData().applied_text_decorations_ = decorations;
    // The list is only built once, so the decoration is no longer needed.
    cached_data_->precomputed_hover_text_decoration_.reset();
  }

  return cached_data_->applied_text_decorations_.Get();
}

const AppliedTextDecorationVector& ComputedStyle::AppliedTextDecorations()
    const {
  static base::NoDestructor<Persistent<AppliedTextDecorationVector>> empty(
      MakeGarbageCollected<AppliedTextDecorationVector>());
  CHECK(IsMainThread());
  if (!HasAppliedTextDecorations()) {
    return **empty;
  }

  if (!IsDecoratingBoxIncludingPrecomputedHover()) {
    const auto* base_decorations = BaseTextDecorationData();
    DCHECK(base_decorations);
    DCHECK_GE(base_decorations->size(), 1u);
    return *base_decorations;
  }

  return *EnsureAppliedTextDecorationsCache();
}

static bool HasInitialVariables(const StyleInitialData* initial_data) {
  return initial_data && initial_data->HasInitialVariables();
}

bool ComputedStyle::HasVariables() const {
  return !InheritedVariables().IsEmpty() ||
         !InheritedPrivateVariables().IsEmpty() ||
         !NonInheritedVariables().IsEmpty() ||
         HasInitialVariables(InitialData());
}

wtf_size_t ComputedStyle::GetVariableNamesCount() const {
  if (!HasVariables()) {
    return 0;
  }
  return GetVariableNames().size();
}

const Vector<AtomicString>& ComputedStyle::GetVariableNames() const {
  if (auto* cache = GetVariableNamesCache()) {
    return *cache;
  }

  Vector<AtomicString>& cache = EnsureVariableNamesCache();

  HashSet<AtomicString> names;
  if (auto* initial_data = InitialData()) {
    initial_data->CollectVariableNames(names);
  }
  InheritedVariables().CollectNames(names);
  NonInheritedVariables().CollectNames(names);
  cache.assign(names);

  return cache;
}

const StyleInheritedVariables& ComputedStyle::InheritedVariables() const {
  return InheritedVariablesInternal();
}

const StyleNonInheritedVariables& ComputedStyle::NonInheritedVariables() const {
  return NonInheritedVariablesInternal();
}

// static
const ComputedGridTrackList& ComputedStyle::ComputedGridTemplate(
    const Member<ComputedGridTrackList>& track_list) {
  if (track_list) {
    return *track_list;
  }
  // If `track_list` is null, that means it is the initial value.
  static base::NoDestructor<Persistent<ComputedGridTrackList>>
      default_track_list(
          MakeGarbageCollected<ComputedGridTrackList>(ComputedGridTrackList()));
  CHECK(IsMainThread());
  return **default_track_list;
}

bool ComputedStyle::HasPropertyDependingOnCurrentColor() const {
  for (CSSPropertyID property_id : kCSSIncludesCurrentColorProperties) {
    auto& property = CSSProperty::Get(property_id);
    DCHECK(property.IsLonghand());
    if (static_cast<const Longhand&>(property).IsAffectedByCurrentColor(
            *this)) {
      return true;
    }
  }
  return false;
}

template <typename T>
CSSVariableData* GetVariableDataInternal(const T& style_or_builder,
                                         const AtomicString& name,
                                         std::optional<bool> inherited_hint) {
  if (inherited_hint.value_or(true)) {
    if (auto data =
            style_or_builder.InheritedVariablesInternal().GetData(name)) {
      return *data;
    }
    if (auto data =
            style_or_builder.InheritedPrivateVariables().GetData(name)) {
      return *data;
    }
  }
  if (!inherited_hint.value_or(false)) {
    if (auto data =
            style_or_builder.NonInheritedVariablesInternal().GetData(name)) {
      return *data;
    }
  }
  if (StyleInitialData* initial_data = style_or_builder.InitialData()) {
    return initial_data->GetVariableData(name);
  }
  return nullptr;
}

template <typename T>
const CSSValue* GetVariableValue(
    const T& style_or_builder,
    const AtomicString& name,
    std::optional<bool> inherited_hint = std::nullopt) {
  if (inherited_hint.value_or(true)) {
    if (auto data = style_or_builder.InheritedVariables().GetValue(name)) {
      return *data;
    }
    if (auto data =
            style_or_builder.InheritedPrivateVariables().GetValue(name)) {
      return *data;
    }
  }
  if (!inherited_hint.value_or(false)) {
    if (auto data = style_or_builder.NonInheritedVariables().GetValue(name)) {
      return *data;
    }
  }
  if (StyleInitialData* initial_data = style_or_builder.InitialData()) {
    return initial_data->GetVariableValue(name);
  }
  return nullptr;
}

CSSVariableData* ComputedStyle::GetVariableData(
    const AtomicString& name) const {
  return blink::GetVariableDataInternal(*this, name, std::nullopt);
}

CSSVariableData* ComputedStyle::GetVariableData(
    const AtomicString& name,
    bool is_inherited_property) const {
  return blink::GetVariableDataInternal(*this, name, is_inherited_property);
}

const CSSValue* ComputedStyle::GetVariableValue(
    const AtomicString& name) const {
  return blink::GetVariableValue(*this, name);
}

const CSSValue* ComputedStyle::GetVariableValue(
    const AtomicString& name,
    bool is_inherited_property) const {
  return blink::GetVariableValue(*this, name, is_inherited_property);
}

bool ComputedStyle::HasCustomScrollbarStyle(Element* element) const {
  if (!element) {
    return false;
  }

  // Ignore ::-webkit-scrollbar when the web setting to prefer default scrollbar
  // styling is true. The exception to this case is when 'display' is set to
  // 'none'.
  if (RuntimeEnabledFeatures::PreferDefaultScrollbarStylesEnabled() &&
      PrefersDefaultScrollbarStyles() && element &&
      !ScrollbarIsHiddenByCustomStyle(element)) {
    return false;
  }

  // Ignore non-standard ::-webkit-scrollbar when standard properties are in
  // use.
  return HasPseudoElementStyle(kPseudoIdScrollbar) &&
         !UsesStandardScrollbarStyle();
}

EScrollbarWidth ComputedStyle::UsedScrollbarWidth() const {
  if (PrefersDefaultScrollbarStyles() &&
      ScrollbarWidth() != EScrollbarWidth::kNone) {
    return EScrollbarWidth::kAuto;
  }

  return ScrollbarWidth();
}

StyleScrollbarColor* ComputedStyle::UsedScrollbarColor() const {
  if (PrefersDefaultScrollbarStyles()) {
    return nullptr;
  }

  return ScrollbarColor();
}

float ComputedStyle::ComputedLineHeight(const Length& lh, const Font& font) {
  // For "normal" line-height use the font's built-in spacing if available.
  if (lh.IsAuto()) {
    if (font.PrimaryFont()) {
      return font.PrimaryFont()->GetFontMetrics().LineSpacing();
    }
    return 0.0f;
  }

  if (lh.HasPercent()) {
    return MinimumValueForLength(
        lh, LayoutUnit(font.GetFontDescription().ComputedSize()));
  }

  DCHECK(lh.IsFixed());
  return lh.Pixels();
}

float ComputedStyle::ComputedLineHeight() const {
  return ComputedLineHeight(LineHeight(), *GetFont());
}

std::optional<LayoutUnit> ComputedStyle::ComputedLineHeightAsFixedInternal(
    const Font& font,
    FontDataLookup lookup) const {
  const Length& lh = LineHeight();

  // For "normal" line-height use the font's built-in spacing if available.
  if (lh.IsAuto()) {
    if (const SimpleFontData* primary_font = font.PrimaryFont(lookup)) {
      return primary_font->GetFontMetrics().FixedLineSpacing();
    }
    switch (lookup) {
      case FontDataLookup::kCachedOnly:
        return std::nullopt;
      case FontDataLookup::kLoadIfNeeded:
        return LayoutUnit();
    }
    NOTREACHED();
  }

  if (lh.HasPercent()) {
    return MinimumValueForLength(lh, ComputedFontSizeAsFixed(font));
  }

  DCHECK(lh.IsFixed());
  return LayoutUnit::FromFloatRound(lh.Pixels());
}

LayoutUnit ComputedStyle::ComputedLineHeightAsFixed(const Font& font) const {
  return *ComputedLineHeightAsFixedInternal(font,
                                            FontDataLookup::kLoadIfNeeded);
}

LayoutUnit ComputedStyle::ComputedLineHeightAsFixed() const {
  return ComputedLineHeightAsFixed(*GetFont());
}

std::optional<LayoutUnit> ComputedStyle::ComputedLineHeightAsFixedIfFontCached()
    const {
  return ComputedLineHeightAsFixedInternal(*GetFont(),
                                           FontDataLookup::kCachedOnly);
}

StyleColor ComputedStyle::DecorationColorIncludingFallback(
    bool visited_link) const {
  StyleColor style_color = visited_link ? InternalVisitedTextDecorationColor()
                                        : TextDecorationColor();

  if (!style_color.IsCurrentColor()) {
    return style_color;
  }

  if (TextStrokeWidth()) {
    // Prefer stroke color if possible, but not if it's fully transparent.
    StyleColor text_stroke_style_color =
        visited_link ? InternalVisitedTextStrokeColor() : TextStrokeColor();
    if (!text_stroke_style_color.IsCurrentColor() &&
        !text_stroke_style_color.Resolve(blink::Color(), UsedColorScheme())
             .IsFullyTransparent()) {
      return text_stroke_style_color;
    }
  }

  return visited_link ? InternalVisitedTextFillColor() : TextFillColor();
}

bool ComputedStyle::HasBackground() const {
  // Ostensibly, we should call VisitedDependentColor() here,
  // but visited does not affect alpha (see VisitedDependentColor()
  // implementation).
  blink::Color color = GetCSSPropertyBackgroundColor().ColorIncludingFallback(
      false, *this,
      /*is_current_color=*/nullptr);
  if (!color.IsFullyTransparent()) {
    return true;
  }
  // When background color animation is running on the compositor thread, we
  // need to trigger repaint even if the background is transparent to collect
  // artifacts in order to run the animation on the compositor.
  if (HasCurrentBackgroundColorAnimation()) {
    return true;
  }
  // When background color could change on the compositor thread, trigger
  // repaint even if transparent to collect the artifacts needed to update it.
  if (RuntimeEnabledFeatures::
          CompositeBackgroundColorAsDeferredPropertyEnabled() &&
      GetAnimatedSource(CSSPropertyID::kBackgroundColor).IsValid()) {
    return true;
  }
  return HasBackgroundImage();
}

Color ComputedStyle::VisitedDependentColor(const Longhand& color_property,
                                           bool* is_current_color) const {
  DCHECK(!color_property.IsVisited());

  blink::Color unvisited_color =
      color_property.ColorIncludingFallback(false, *this, is_current_color);
  return VisitedDependentColor(unvisited_color, color_property,
                               is_current_color);
}

Color ComputedStyle::VisitedDependentColor(const blink::Color& unvisited_color,
                                           const Longhand& color_property,
                                           bool* is_current_color) const {
  DCHECK(!color_property.IsVisited());

  if (InsideLink() != EInsideLink::kInsideVisitedLink) {
    return unvisited_color;
  }

  // Properties that provide a GetVisitedProperty() must use the
  // ColorIncludingFallback function on that property.
  //
  // TODO(andruud): Simplify this when all properties support
  // GetVisitedProperty.
  const CSSProperty* visited_property = &color_property;
  if (const CSSProperty* visited = color_property.GetVisitedProperty()) {
    visited_property = visited;
  }

  // Overwrite is_current_color based on the visited color.
  blink::Color visited_color =
      To<Longhand>(*visited_property)
          .ColorIncludingFallback(true, *this, is_current_color);

  // Take the alpha from the unvisited color, but get the RGB values from the
  // visited color.
  //
  // Ideally we would set the |is_current_color| flag to true if the unvisited
  // color is ‘currentColor’, because the result depends on the unvisited alpha,
  // to tell the highlight painter to resolve the color again with a different
  // current color, but that’s not possible with the current interface.
  //
  // In reality, the highlight painter just throws away the whole color and
  // falls back to the layer or next layer or originating ‘color’, so setting
  // the flag when the unvisited color is ‘currentColor’ would break tests like
  // css/css-pseudo/selection-link-001 and css/css-pseudo/target-text-008.
  // TODO(dazabani@igalia.com) improve behaviour where unvisited is currentColor
  return Color::FromColorSpace(visited_color.GetColorSpace(),
                               visited_color.Param0(), visited_color.Param1(),
                               visited_color.Param2(), unvisited_color.Alpha());
}

blink::Color ComputedStyle::VisitedDependentGapColor(
    const StyleColor& gap_color,
    bool is_column_rule) const {
  blink::Color unvisited_gap_color;

  // `StyleColor::IsCurrentColor()` is used down the pipeline to determine if
  // `gap_color` is `currentColor`.
  if (ShouldForceColor(gap_color)) {
    unvisited_gap_color =
        GetInternalForcedCurrentColor(/*is_current_color=*/nullptr);
  } else {
    unvisited_gap_color = gap_color.Resolve(
        GetCurrentColor(), UsedColorScheme(), /*is_current_color=*/nullptr);
  }

  // For `row-rule-color`, :visited styling is not supported. We currently
  // support visited styling for `column-rule-color` due to backwards
  // compatibility (before CSSGapDecorations). As a result, it is important
  // to note that we only supported visited styling for single values,
  // rather than value lists (which GapDecorations introduced).
  if (!is_column_rule) {
    return unvisited_gap_color;
  }

  return VisitedDependentColor(unvisited_gap_color,
                               GetCSSPropertyColumnRuleColor());
}

blink::Color ComputedStyle::VisitedDependentContextFill(
    const SVGPaint& context_paint,
    const ComputedStyle& context_style) const {
  return VisitedDependentContextPaint(context_paint,
                                      context_style.InternalVisitedFillPaint());
}

blink::Color ComputedStyle::VisitedDependentContextStroke(
    const SVGPaint& context_paint,
    const ComputedStyle& context_style) const {
  return VisitedDependentContextPaint(
      context_paint, context_style.InternalVisitedStrokePaint());
}

blink::Color ComputedStyle::VisitedDependentContextPaint(
    const SVGPaint& context_paint,
    const SVGPaint& context_visited_paint) const {
  blink::Color unvisited_color =
      ShouldForceColor(context_paint.GetColor())
          ? GetInternalForcedCurrentColor(nullptr)
          : context_paint.GetColor().Resolve(GetCurrentColor(),
                                             UsedColorScheme(), nullptr);
  if (InsideLink() != EInsideLink::kInsideVisitedLink) {
    return unvisited_color;
  }

  if (!context_visited_paint.HasColor()) {
    return unvisited_color;
  }
  blink::Color visited_color;
  if (ShouldForceColor(context_visited_paint.GetColor())) {
    visited_color = GetInternalForcedVisitedCurrentColor(nullptr);
  } else {
    visited_color = context_visited_paint.GetColor().Resolve(
        GetInternalVisitedCurrentColor(), UsedColorScheme(), nullptr);
  }
  // Take the RGB from the visited color, but clamp alpha to the unvisited
  // color's alpha. This prevents :visited from changing transparency, which
  // would allow history sniffing via pixel-based side channels.
  return Color::FromColorSpace(visited_color.GetColorSpace(),
                               visited_color.Param0(), visited_color.Param1(),
                               visited_color.Param2(),
                               unvisited_color.Alpha());
}

TextEmphasisMark ComputedStyle::GetTextEmphasisMark() const {
  TextEmphasisMark mark = TextEmphasisMarkInternal();
  if (mark != TextEmphasisMark::kAuto) {
    return mark;
  }

  // https://drafts.csswg.org/css-text-decor/#propdef-text-emphasis-style
  // If only `filled` or `open` is specified, the shape keyword computes to
  // `circle` in horizontal typographic modes and `sesame` in vertical
  // typographic modes.
  if (IsHorizontalTypographicMode()) {
    return TextEmphasisMark::kDot;
  }

  return TextEmphasisMark::kSesame;
}

PhysicalBoxStrut ComputedStyle::ImageOutsets(
    const NinePieceImage& image) const {
  return {
      NinePieceImage::ComputeOutset(image.Outset().Top(), BorderTopWidth()),
      NinePieceImage::ComputeOutset(image.Outset().Right(), BorderRightWidth()),
      NinePieceImage::ComputeOutset(image.Outset().Bottom(),
                                    BorderBottomWidth()),
      NinePieceImage::ComputeOutset(image.Outset().Left(), BorderLeftWidth())};
}

bool ComputedStyle::BorderObscuresBackground() const {
  if (!HasBorder()) {
    return false;
  }

  // Bail if we have any border-image for now. We could look at the image alpha
  // to improve this.
  if (BorderImage().GetImage()) {
    return false;
  }

  BorderEdgeArray edges;
  GetBorderEdgeInfo(edges);

  for (unsigned int i = static_cast<unsigned>(BoxSide::kTop);
       i <= static_cast<unsigned>(BoxSide::kLeft); ++i) {
    const BorderEdge& curr_edge = edges[i];
    if (!curr_edge.ObscuresBackground()) {
      return false;
    }
  }

  return true;
}

PhysicalBoxStrut ComputedStyle::BoxDecorationOutsets() const {
  DCHECK(HasVisualOverflowingEffect());
  PhysicalBoxStrut outsets;

  if (const ShadowList* box_shadow = BoxShadow()) {
    outsets =
        PhysicalBoxStrut::Enclosing(box_shadow->RectOutsetsIncludingOriginal());
  }

  if (HasBorderImageOutsets()) {
    outsets.Unite(BorderImageOutsets());
  }

  if (HasMaskBoxImageOutsets()) {
    outsets.Unite(MaskBoxImageOutsets());
  }

  return outsets;
}

void ComputedStyle::GetBorderEdgeInfo(BorderEdgeArray& edges,
                                      PhysicalBoxSides sides_to_include) const {
  edges[static_cast<unsigned>(BoxSide::kTop)] = BorderEdge(
      BorderTopWidth(), VisitedDependentColor(GetCSSPropertyBorderTopColor()),
      BorderTopStyle(), sides_to_include.top);

  edges[static_cast<unsigned>(BoxSide::kRight)] =
      BorderEdge(BorderRightWidth(),
                 VisitedDependentColor(GetCSSPropertyBorderRightColor()),
                 BorderRightStyle(), sides_to_include.right);

  edges[static_cast<unsigned>(BoxSide::kBottom)] =
      BorderEdge(BorderBottomWidth(),
                 VisitedDependentColor(GetCSSPropertyBorderBottomColor()),
                 BorderBottomStyle(), sides_to_include.bottom);

  edges[static_cast<unsigned>(BoxSide::kLeft)] = BorderEdge(
      BorderLeftWidth(), VisitedDependentColor(GetCSSPropertyBorderLeftColor()),
      BorderLeftStyle(), sides_to_include.left);
}

void ComputedStyle::CopyChildDependentFlagsFrom(
    const ComputedStyle& other) const {
  if (other.ChildHasExplicitInheritance()) {
    SetChildHasExplicitInheritance();
  }
}

blink::Color ComputedStyle::GetCurrentColor(bool* is_current_color) const {
  DCHECK(!Color().IsCurrentColor());
  if (is_current_color) {
    *is_current_color = ColorIsCurrentColor();
  }
  return Color().Resolve(blink::Color(), UsedColorScheme());
}

blink::Color ComputedStyle::GetInternalVisitedCurrentColor(
    bool* is_current_color) const {
  DCHECK(!InternalVisitedColor().IsCurrentColor());
  if (is_current_color) {
    *is_current_color = InternalVisitedColorIsCurrentColor();
  }
  return InternalVisitedColor().Resolve(blink::Color(), UsedColorScheme());
}

blink::Color ComputedStyle::GetInternalForcedCurrentColor(
    bool* is_current_color) const {
  DCHECK(!InternalForcedColor().IsCurrentColor());
  if (Color().IsSystemColorIncludingDeprecated()) {
    return GetCurrentColor(is_current_color);
  }
  return InternalForcedColor().Resolve(blink::Color(), UsedColorScheme(),
                                       is_current_color);
}

blink::Color ComputedStyle::GetInternalForcedVisitedCurrentColor(
    bool* is_current_color) const {
  DCHECK(!InternalForcedVisitedColor().IsCurrentColor());
  if (InternalVisitedColor().IsSystemColorIncludingDeprecated()) {
    return GetInternalVisitedCurrentColor(is_current_color);
  }
  return InternalForcedVisitedColor().Resolve(blink::Color(), UsedColorScheme(),
                                              is_current_color);
}

bool ComputedStyle::ShadowListHasCurrentColor(const ShadowList* shadow_list) {
  return shadow_list &&
         std::ranges::any_of(shadow_list->Shadows(),
                             [](const ShadowData& shadow) {
                               return shadow.GetColor().DependsOnCurrentColor();
                             });
}

const AtomicString& ComputedStyle::ListStyleStringValue() const {
  if (!ListStyleType() || !ListStyleType()->IsString()) {
    return g_null_atom;
  }
  return ListStyleType()->GetStringValue();
}

bool ComputedStyle::MarkerShouldBeInside(
    const Element& parent,
    const DisplayStyle& marker_style) const {
  // https://w3c.github.io/csswg-drafts/css-lists/#list-style-position-outside
  // > If the list item is an inline box: this value is equivalent to inside.
  if (Display() == EDisplay::kInlineListItem ||
      ListStylePosition() == EListStylePosition::kInside) {
    return true;
  }
  return false;
}

namespace {

std::optional<blink::Color> ResolveMirroredAccentColorImpl(
    const StyleAutoColor& accent_color,
    const blink::Color& current_color,
    mojom::blink::ColorScheme color_scheme,
    bool in_forced_colors_mode,
    EForcedColorAdjust forced_color_adjust) {
  if (!RuntimeEnabledFeatures::CSSAccentColorKeywordEnabled()) {
    return std::nullopt;
  }
  // In forced colors mode the keywords fall back to the system accent color so
  // that user color overrides are respected.
  if (in_forced_colors_mode &&
      forced_color_adjust == EForcedColorAdjust::kAuto) {
    return std::nullopt;
  }
  // `accent-color: auto` defers to the system accent color.
  if (accent_color.IsAutoColor()) {
    return std::nullopt;
  }
  return accent_color.ToStyleColor().Resolve(current_color, color_scheme);
}

}  // namespace

std::optional<blink::Color> ComputedStyle::AccentColorResolved() const {
  const StyleAutoColor& auto_color = AccentColor();
  if (auto_color.IsAutoColor()) {
    return std::nullopt;
  }
  return auto_color.Resolve(GetCurrentColor(), UsedColorScheme());
}

std::optional<blink::Color> ComputedStyle::ResolveMirroredAccentColor() const {
  return ResolveMirroredAccentColorImpl(AccentColor(), GetCurrentColor(),
                                        UsedColorScheme(), InForcedColorsMode(),
                                        ForcedColorAdjust());
}

std::optional<blink::Color> ComputedStyle::ResolvedCaretTextColor() const {
  const StyleAutoColor& text_color = CaretColor().TextColor();
  if (text_color.IsAutoColor()) {
    return std::nullopt;
  }
  const StyleColor& style_color = text_color.ToStyleColor();
  if (ShouldForceColor(style_color)) {
    return GetInternalForcedCurrentColor(nullptr);
  }
  return style_color.Resolve(GetCurrentColor(), UsedColorScheme(), nullptr);
}

std::optional<blink::Color> ComputedStyle::ScrollbarThumbColorResolved() const {
  if (const StyleScrollbarColor* scrollbar_color = UsedScrollbarColor()) {
    return scrollbar_color->GetThumbColor().Resolve(GetCurrentColor(),
                                                    UsedColorScheme());
  }
  return std::nullopt;
}

std::optional<blink::Color> ComputedStyle::ScrollbarTrackColorResolved() const {
  if (const StyleScrollbarColor* scrollbar_color = UsedScrollbarColor()) {
    return scrollbar_color->GetTrackColor().Resolve(GetCurrentColor(),
                                                    UsedColorScheme());
  }
  return std::nullopt;
}

bool ComputedStyle::ShouldApplyAnyContainment(const Element& element,
                                              const DisplayStyle& display_style,
                                              unsigned effective_containment) {
  DCHECK(IsA<HTMLBodyElement>(element) || IsA<HTMLHtmlElement>(element))
      << "Since elements can override the computed display for which box type "
         "to create, this method is not generally correct. Use "
         "LayoutObject::ShouldApplyAnyContainment if possible.";
  if (effective_containment & kContainsStyle) {
    return true;
  }
  if (!element.LayoutObjectIsNeeded(display_style)) {
    return false;
  }
  EDisplay display = display_style.Display();
  if (display == EDisplay::kInline) {
    return false;
  }
  if ((effective_containment & kContainsSize) &&
      (!IsDisplayTableType(display) || display == EDisplay::kTableCaption ||
       ShouldUseContentDataForElement(display_style.GetContentData()))) {
    return true;
  }
  return (effective_containment & (kContainsLayout | kContainsPaint)) &&
         (!IsDisplayTableType(display) || IsDisplayTable(display) ||
          display == EDisplay::kTableCell ||
          display == EDisplay::kTableCaption);
}

bool ComputedStyle::CanMatchSizeContainerQueries(const Element& element) const {
  return IsContainerForSizeContainerQueries() &&
         (!element.IsSVGElement() ||
          To<SVGElement>(element).IsOutermostSVGSVGElement());
}

bool ComputedStyle::IsInterleavingRoot(const ComputedStyle* style) {
  const ComputedStyle* unensured = ComputedStyle::NullifyEnsured(style);
  return unensured && (unensured->IsContainerForSizeContainerQueries() ||
                       unensured->GetPositionTryFallbacks() ||
                       unensured->HasAnchorFunctions());
}

bool ComputedStyle::ScrollbarIsHiddenByCustomStyle(Element* element) const {
  // It is necessary to check the cached styles because native input
  // controls are styled this way.
  const ComputedStyle* cached_scrollbar_style =
      GetCachedPseudoElementStyle(kPseudoIdScrollbar);
  if (cached_scrollbar_style &&
      cached_scrollbar_style->Display() == EDisplay::kNone) {
    return true;
  }

  if (!element) {
    return false;
  }

  const ComputedStyle* uncached_scrollbar_style =
      element->UncachedStyleForPseudoElement(
          StyleRequest(kPseudoIdScrollbar, StyleRequest::kForComputedStyle));
  return uncached_scrollbar_style &&
         uncached_scrollbar_style->Display() == EDisplay::kNone;
}

bool ComputedStyle::CalculateIsStackingContextWithoutContainment() const {
  // Force a stacking context for transform-style: preserve-3d. This happens
  // even if preserves-3d is ignored due to a 'grouping property' being
  // present which requires flattening. See:
  // ComputedStyle::HasGroupingPropertyForUsedTransformStyle3D().
  // This is legacy behavior that is left ambiguous in the official specs.
  // See https://crbug.com/663650 for more details.
  if (TransformStyle3D() == ETransformStyle3D::kPreserve3d) {
    return true;
  }
  if (ForcesStackingContext()) {
    return true;
  }
  if (IsUnboundedElementActive()) {
    return true;
  }
  if (StyleType() == kPseudoIdBackdrop) {
    return true;
  }
  if (HasTransformRelatedProperty()) {
    return true;
  }
  if (HasStackingGroupingProperty(BoxReflect())) {
    return true;
  }
  if (GetPosition() == EPosition::kFixed) {
    return true;
  }
  if (GetPosition() == EPosition::kSticky) {
    return true;
  }
  if (HasPropertyThatCreatesStackingContext(WillChange(), AllowsZIndex())) {
    return true;
  }
  if (ShouldCompositeForCurrentAnimations()) {
    // TODO(882625): This becomes unnecessary when will-change correctly takes
    // into account active animations.
    return true;
  }
  return false;
}

bool ComputedStyle::GapRuleColorIsTransparent(
    const GapDataList<StyleColor>& gap_rule_color) const {
  const blink::Color& current_color = GetCurrentColor();
  const mojom::blink::ColorScheme& color_scheme = UsedColorScheme();
  return std::ranges::all_of(
      gap_rule_color.GetGapDataList(),
      [&](const GapData<StyleColor>& gap_data) {
        // If it’s a simple value, just test it directly.
        if (!gap_data.IsRepeaterData()) {
          const StyleColor& v = gap_data.GetValue();
          return v.Resolve(current_color, color_scheme).IsFullyTransparent();
        }

        // Otherwise it’s a repeater: walk through its RepeatedValues(), and
        // only return true if all values are transparent.
        const auto* rep = gap_data.GetValueRepeater();
        return std::ranges::all_of(
            rep->RepeatedValues(), [&](const StyleColor& v) {
              return v.Resolve(current_color, color_scheme)
                  .IsFullyTransparent();
            });
      });
}

bool ComputedStyle::IsRenderedInTopLayer(const Element& element) const {
  if (RuntimeEnabledFeatures::OverlayPropertyEnabled()) {
    if (element.IsInTopLayer() && Overlay() == EOverlay::kAuto) {
      return true;
    }
    if (StyleType() == kPseudoIdBackdrop) {
      return To<PseudoElement>(element)
          .UltimateOriginatingElement()
          .IsInTopLayer();
    }
    return false;
  }

  if (StyleType() == kPseudoIdBackdrop) {
    return To<PseudoElement>(element)
        .UltimateOriginatingElement()
        .IsInTopLayer();
  }
  if (!element.IsInTopLayer()) {
    return false;
  }
  if (element.IsRenderedInTopLayer()) {
    return true;
  }
  return false;
}

bool ComputedStyle::ApplyControlFixedSize(const Node* node) const {
  if (FieldSizing() == EFieldSizing::kFixed) {
    return true;
  }
  if (!node) {
    return false;
  }
  const auto* control = DynamicTo<HTMLFormControlElement>(node);
  if (!control) {
    control = DynamicTo<HTMLFormControlElement>(node->OwnerShadowHost());
  }
  return control && control->GetAutofillState() != WebAutofillState::kNotFilled;
}

bool ComputedStyle::HasAnimationTrigger() const {
  CSSAnimationData* data = Animations();
  if (!data) {
    return false;
  }

  return std::any_of(
             data->TriggerAttachmentsList().begin(),
             data->TriggerAttachmentsList().end(),
             [](const Member<StyleTriggerAttachmentVector>& attachments_list) {
               return attachments_list.Get();
             }) ||
         std::any_of(
             data->TimelineTriggerNameList().begin(),
             data->TimelineTriggerNameList().end(),
             [](const Member<ScopedCSSName>& name) { return name.Get(); });
}

bool ComputedStyle::HasBaseEffectiveAppearance() const {
  DCHECK(RuntimeEnabledFeatures::AppearanceBaseEnabled() ||
         EffectiveAppearance() != AppearanceValue::kBase);
  return EffectiveAppearance() == AppearanceValue::kBaseSelect ||
         EffectiveAppearance() == AppearanceValue::kBase;
}

AnimatedSource ComputedStyle::GetAnimatedSource(CSSPropertyID property) const {
  if (!RuntimeEnabledFeatures::TrackAnimatedSourcesEnabled()) {
    return {};
  }
  const std::optional<AnimatedSourceProperty> tracked =
      GetAnimatedSourceProperty(property);
  if (!tracked) {
    return {};
  }
  const CSSProperty& css_property = CSSProperty::Get(property);
  const StyleAnimatedSources& sources =
      css_property.IsIndependent() ? IndependentInheritedAnimatedSources()
      : css_property.IsInherited() ? InheritedAnimatedSources()
                                   : NonInheritedAnimatedSources();
  return sources.Get(*tracked);
}

AnimatedColor ComputedStyle::VisitedDependentAnimatedColor(
    const Longhand& color_property) const {
  // Resolve the color, which paint keeps as the fallback when animated.
  const blink::Color color = VisitedDependentColor(color_property);
  if (!RuntimeEnabledFeatures::
          CompositeBackgroundColorAsDeferredPropertyEnabled()) {
    return color;
  }

  // Return the plain color when no animation drives this property.
  AnimatedSource source = GetAnimatedSource(color_property.PropertyID());
  if (!source.IsValid()) {
    return color;
  }

  // Forced colors and :visited styles can change the resolved color. Mark both
  // visited and unvisited links to avoid leaking browsing history.
  if (InForcedColorsMode() || InsideLink() != EInsideLink::kNotInsideLink) {
    source.has_untracked_dependencies = true;
  }

  // Valid sources only exist for properties in AnimatedSourceProperty.
  return AnimatedColor(color, source,
                       *GetAnimatedSourceProperty(color_property.PropertyID()));
}

ComputedStyleBuilder::ComputedStyleBuilder(const ComputedStyle& style)
    : ComputedStyleBuilderBase(style) {}

ComputedStyleBuilder::ComputedStyleBuilder(
    const ComputedStyle& initial_style,
    const ComputedStyle& parent_style,
    IsAtShadowBoundary is_at_shadow_boundary)
    : ComputedStyleBuilderBase(initial_style, parent_style) {
  // Even if surrounding content is user-editable, shadow DOM should act as a
  // single unit, and not necessarily be editable
  if (is_at_shadow_boundary == kAtShadowBoundary) {
    SetUserModify(initial_style.UserModify());
  }

  // TODO(crbug.com/1410068): Once `user-select` isn't inherited, we should
  // get rid of following if-statement.
  if (parent_style.UserSelect() == EUserSelect::kContain) {
    SetUserSelect(EUserSelect::kAuto);  // FIXME(sesse): Is this right?
  }

  // NOTE: BaseTextDecorationData also “inherits” in our implementation
  // (from EffectiveTextDecorationData), but since it inherits from the
  // layout parent and also not in all cases (it depends on e.g. the
  // computed display property), that inheritance happens in StyleAdjuster,
  // not here.
}

const ComputedStyle* ComputedStyleBuilder::TakeStyle() {
  return MakeGarbageCollected<ComputedStyle>(ComputedStyle::BuilderPassKey(),
                                             *this);
}

const ComputedStyle* ComputedStyleBuilder::CloneStyle() const {
  ResetAccess();
  has_own_animations_ = false;
  has_own_transitions_ = false;
  return MakeGarbageCollected<ComputedStyle>(ComputedStyle::BuilderPassKey(),
                                             *this);
}

std::optional<blink::Color> ComputedStyleBuilder::ResolveMirroredAccentColor(
    mojom::blink::ColorScheme color_scheme) const {
  return ResolveMirroredAccentColorImpl(AccentColor(), GetCurrentColor(),
                                        color_scheme, InForcedColorsMode(),
                                        ForcedColorAdjust());
}

void ComputedStyleBuilder::PropagateIndependentInheritedProperties(
    const ComputedStyle& parent_style) {
  ComputedStyleBuilderBase::PropagateIndependentInheritedProperties(
      parent_style);
  if (!HasVariableReference() && !HasVariableDeclaration()) {
    if (InheritedVariablesInternal() != parent_style.InheritedVariables()) {
      SetInheritedVariablesInternal(parent_style.InheritedVariablesInternal());
    }
    if (InheritedPrivateVariables() !=
        parent_style.InheritedPrivateVariables()) {
      SetInheritedPrivateVariables(parent_style.InheritedPrivateVariables());
    }
  }
}

// Compares through the shared group first to avoid a copy-on-write when
// unchanged.
void ComputedStyleBuilder::UpdateAnimatedSource(AnimatedSourceProperty property,
                                                const CSSProperty& css_property,
                                                AnimatedSource source) {
  DCHECK(source.IsValid());
  if (css_property.IsIndependent()) {
    if (IndependentInheritedAnimatedSources().Get(property) != source) {
      MutableIndependentInheritedAnimatedSourcesInternal().Set(property,
                                                               source);
    }
  } else if (css_property.IsInherited()) {
    if (InheritedAnimatedSources().Get(property) != source) {
      MutableInheritedAnimatedSourcesInternal().Set(property, source);
    }
  } else if (NonInheritedAnimatedSources().Get(property) != source) {
    MutableNonInheritedAnimatedSourcesInternal().Set(property, source);
  }
}

void ComputedStyleBuilder::SetAnimatedSource(CSSPropertyID property,
                                             Element& animating_element) {
  // ForElement() may allocate through DOMNodeIds; only do that when
  // setting an animated source.
  if (!RuntimeEnabledFeatures::TrackAnimatedSourcesEnabled()) {
    return;
  }
  const std::optional<AnimatedSourceProperty> tracked =
      GetAnimatedSourceProperty(property);
  if (!tracked) {
    return;
  }
  const CSSProperty& css_property = CSSProperty::Get(property);
  if (css_property.IsInherited() &&
      !RuntimeEnabledFeatures::
          TrackAnimatedSourcesForInheritedPropertiesEnabled()) {
    return;
  }
  UpdateAnimatedSource(*tracked, css_property,
                       AnimatedSource::ForElement(&animating_element));
}

void ComputedStyleBuilder::CopyAnimatedSourceFrom(
    CSSPropertyID property,
    const ComputedStyle* parent_style,
    bool has_untracked_dependencies) {
  if (!RuntimeEnabledFeatures::TrackAnimatedSourcesEnabled()) {
    return;
  }
  const std::optional<AnimatedSourceProperty> tracked =
      GetAnimatedSourceProperty(property);
  if (!tracked) {
    return;
  }
  if (!parent_style) {
    ClearAnimatedSource(property);
    return;
  }
  if (AnimatedSource source = parent_style->GetAnimatedSource(property);
      source.IsValid()) {
    source.has_untracked_dependencies |= has_untracked_dependencies;
    UpdateAnimatedSource(*tracked, CSSProperty::Get(property), source);
  } else {
    ClearAnimatedSource(property);
  }
}

void ComputedStyleBuilder::ClearAnimatedSource(CSSPropertyID property) {
  if (!RuntimeEnabledFeatures::TrackAnimatedSourcesEnabled()) {
    return;
  }
  const std::optional<AnimatedSourceProperty> tracked =
      GetAnimatedSourceProperty(property);
  if (!tracked) {
    return;
  }
  // Compares through the shared group first to avoid a copy-on-write when
  // already clear.
  const CSSProperty& css_property = CSSProperty::Get(property);
  if (css_property.IsIndependent()) {
    if (IndependentInheritedAnimatedSources().Get(*tracked).IsValid()) {
      MutableIndependentInheritedAnimatedSourcesInternal().Clear(*tracked);
    }
  } else if (css_property.IsInherited()) {
    if (InheritedAnimatedSources().Get(*tracked).IsValid()) {
      MutableInheritedAnimatedSourcesInternal().Clear(*tracked);
    }
  } else if (NonInheritedAnimatedSources().Get(*tracked).IsValid()) {
    MutableNonInheritedAnimatedSourcesInternal().Clear(*tracked);
  }
}

void ComputedStyleBuilder::ClearBackgroundImage() {
  FillLayer* curr_child = &AccessBackgroundLayers();
  curr_child->SetImage(
      FillLayer::InitialFillImage(EFillLayerType::kBackground));
  for (curr_child = curr_child->Next(); curr_child;
       curr_child = curr_child->Next()) {
    curr_child->ClearImage();
  }
}

bool ComputedStyleBuilder::SetEffectiveZoom(float f) {
  // Clamp the effective zoom value to a smaller (but hopeful still large
  // enough) range, to avoid overflow in derived computations.
  float clamped_effective_zoom = ClampTo<float>(f, 1e-6, 1e6);
  if (EffectiveZoom() == clamped_effective_zoom) {
    return false;
  }
  SetEffectiveZoomInternal(clamped_effective_zoom);
  return true;
}

// Compute the FontOrientation from this style. It's derived from WritingMode
// and TextOrientation.
FontOrientation ComputedStyleBuilder::ComputeFontOrientation() const {
  // https://drafts.csswg.org/css-writing-modes/#propdef-text-orientation
  // > the property has no effect in horizontal typographic modes.
  if (IsHorizontalTypographicMode(GetWritingMode())) {
    return FontOrientation::kHorizontal;
  }
  switch (GetTextOrientation()) {
    case ETextOrientation::kMixed:
      return FontOrientation::kVerticalMixed;
    case ETextOrientation::kUpright:
      return FontOrientation::kVerticalUpright;
    case ETextOrientation::kSideways:
      return FontOrientation::kVerticalRotated;
    default:
      NOTREACHED();
  }
}

// Update FontOrientation in FontDescription if it is different. FontBuilder
// takes care of updating it, but if WritingMode or TextOrientation were
// changed after the style was constructed, this function synchronizes
// FontOrientation to match to this style.
void ComputedStyleBuilder::UpdateFontOrientation() {
  FontOrientation orientation = ComputeFontOrientation();
  if (GetFontDescription().Orientation() == orientation) {
    return;
  }
  FontDescription font_description = GetFontDescription();
  font_description.SetOrientation(orientation);
  SetFontDescription(font_description);
}

void ComputedStyleBuilder::SetUsedColorScheme(
    ColorSchemeFlags flags,
    mojom::blink::PreferredColorScheme preferred_color_scheme,
    bool force_dark) {
  bool prefers_dark =
      preferred_color_scheme == mojom::blink::PreferredColorScheme::kDark;
  bool has_dark = flags & static_cast<ColorSchemeFlags>(ColorSchemeFlag::kDark);
  bool has_light =
      flags & static_cast<ColorSchemeFlags>(ColorSchemeFlag::kLight);
  bool has_only = flags & static_cast<ColorSchemeFlags>(ColorSchemeFlag::kOnly);
  // The 'only' keyword forbids the UA from overriding the color scheme chosen
  // by the element, which includes forced darkening.
  bool only_opts_out =
      has_only &&
      RuntimeEnabledFeatures::ForceDarkRespectsColorSchemeOnlyEnabled();
  bool dark_scheme =
      // Dark scheme because the preferred scheme is dark and color-scheme
      // contains dark.
      (has_dark && prefers_dark) ||
      // Dark scheme because the the only recognized color-scheme is dark.
      (has_dark && !has_light) ||
      // Dark scheme because we have a dark color-scheme override for forced
      // darkening and no 'only' which opts out.
      (force_dark && !has_only) ||
      // Typically, forced darkening should be used with a dark preferred
      // color-scheme. This is to support the FORCE_DARK_ONLY behavior from
      // WebView where this combination is passed to the renderer.
      (force_dark && !prefers_dark && !only_opts_out);

  SetDarkColorScheme(dark_scheme);

  bool forced_scheme =
      // No dark in the color-scheme property, but we still forced it to dark.
      (!has_dark && dark_scheme) ||
      // Always use forced color-scheme for preferred light color-scheme with
      // forced darkening. The combination of preferred color-scheme of light
      // with a color-scheme property value of "light dark" chooses the light
      // color-scheme. Typically, forced darkening should be used with a dark
      // preferred color-scheme. This is to support the FORCE_DARK_ONLY
      // behavior from WebView where this combination is passed to the
      // renderer.
      (force_dark && !prefers_dark && !only_opts_out);

  SetColorSchemeForced(forced_scheme);

  const bool is_normal =
      flags == static_cast<ColorSchemeFlags>(ColorSchemeFlag::kNormal);
  SetColorSchemeFlagsIsNormal(is_normal);
}

StyleInheritedVariables& ComputedStyleBuilder::MutableInheritedVariables() {
  return MutableInheritedVariablesInternal();
}

StyleNonInheritedVariables&
ComputedStyleBuilder::MutableNonInheritedVariables() {
  return MutableNonInheritedVariablesInternal();
}

CSSVariableData* ComputedStyleBuilder::GetVariableData(
    const AtomicString& name,
    bool is_inherited_property) const {
  return blink::GetVariableDataInternal(*this, name, is_inherited_property);
}

// TODO(crbug.com/579829752): Add non-inherited private storage and route writes
// by is_inherited_property when private @property registrations are supported.
void ComputedStyleBuilder::SetVariableData(const AtomicString& name,
                                           CSSVariableData* value,
                                           bool is_inherited_property) {
  if (CSSPrivateBindings::IsPrivateName(name)) {
    MutableInheritedPrivateVariablesInternal().SetData(name, value);
  } else if (is_inherited_property) {
    MutableInheritedVariables().SetData(name, value);
  } else {
    MutableNonInheritedVariables().SetData(name, value);
  }
}

void ComputedStyleBuilder::SetVariableValue(const AtomicString& name,
                                            const CSSValue* value,
                                            bool is_inherited_property) {
  if (CSSPrivateBindings::IsPrivateName(name)) {
    MutableInheritedPrivateVariablesInternal().SetValue(name, value);
  } else if (is_inherited_property) {
    MutableInheritedVariables().SetValue(name, value);
  } else {
    MutableNonInheritedVariables().SetValue(name, value);
  }
}

STATIC_ASSERT_ENUM(cc::OverscrollBehavior::Type::kAuto,
                   EOverscrollBehavior::kAuto);
STATIC_ASSERT_ENUM(cc::OverscrollBehavior::Type::kContain,
                   EOverscrollBehavior::kContain);
STATIC_ASSERT_ENUM(cc::OverscrollBehavior::Type::kChain,
                   EOverscrollBehavior::kChain);
STATIC_ASSERT_ENUM(cc::OverscrollBehavior::Type::kNone,
                   EOverscrollBehavior::kNone);

}  // namespace blink
