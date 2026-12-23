/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 2004-2005 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2006, 2007 Nicholas Shanks (webkit@nickshanks.com)
 * Copyright (C) 2005, 2006, 2007, 2008, 2009, 2010, 2011, 2012, 2013 Apple Inc.
 * All rights reserved.
 * Copyright (C) 2007 Alexey Proskuryakov <ap@webkit.org>
 * Copyright (C) 2007, 2008 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved.
 * (http://www.torchmobile.com/)
 * Copyright (c) 2011, Code Aurora Forum. All rights reserved.
 * Copyright (C) Research In Motion Limited 2011. All rights reserved.
 * Copyright (C) 2012 Google Inc. All rights reserved.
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
 */

#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"

#include <algorithm>
#include <optional>
#include <ranges>

#include "base/memory/stack_allocated.h"
#include "base/no_destructor.h"
#include "base/types/optional_util.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/public/web/web_print_page_description.h"
#include "third_party/blink/public/web/web_print_params.h"
#include "third_party/blink/renderer/core/animation/color_property_functions.h"
#include "third_party/blink/renderer/core/animation/css/compositor_keyframe_value_factory.h"
#include "third_party/blink/renderer/core/animation/css/css_animation_data.h"
#include "third_party/blink/renderer/core/animation/css/css_animations.h"
#include "third_party/blink/renderer/core/animation/document_animations.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/invalidatable_interpolation.h"
#include "third_party/blink/renderer/core/css/anchor_evaluator.h"
#include "third_party/blink/renderer/core/css/cascade_layer_map.h"
#include "third_party/blink/renderer/core/css/cascade_layered.h"
#include "third_party/blink/renderer/core/css/container_query_evaluator.h"
#include "third_party/blink/renderer/core/css/css_custom_ident_value.h"
#include "third_party/blink/renderer/core/css/css_default_style_sheets.h"
#include "third_party/blink/renderer/core/css/css_font_selector.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_inherited_value.h"
#include "third_party/blink/renderer/core/css/css_initial_color_value.h"
#include "third_party/blink/renderer/core/css/css_keyframe_rule.h"
#include "third_party/blink/renderer/core/css/css_keyframes_rule.h"
#include "third_party/blink/renderer/core/css/css_math_function_value.h"
#include "third_party/blink/renderer/core/css/css_position_try_rule.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css/css_rule_list.h"
#include "third_party/blink/renderer/core/css/css_selector.h"
#include "third_party/blink/renderer/core/css/css_selector_watch.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/css/css_style_rule.h"
#include "third_party/blink/renderer/core/css/css_unparsed_declaration_value.h"
#include "third_party/blink/renderer/core/css/css_value_list.h"
#include "third_party/blink/renderer/core/css/css_variable_data.h"
#include "third_party/blink/renderer/core/css/element_rule_collector.h"
#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/css/out_of_flow_data.h"
#include "third_party/blink/renderer/core/css/page_margins_style.h"
#include "third_party/blink/renderer/core/css/page_rule_collector.h"
#include "third_party/blink/renderer/core/css/part_names.h"
#include "third_party/blink/renderer/core/css/post_style_update_scope.h"
#include "third_party/blink/renderer/core/css/properties/computed_style_utils.h"
#include "third_party/blink/renderer/core/css/properties/css_property.h"
#include "third_party/blink/renderer/core/css/properties/css_property_ref.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/cascade_filter.h"
#include "third_party/blink/renderer/core/css/resolver/match_result.h"
#include "third_party/blink/renderer/core/css/resolver/scoped_style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/selector_filter_parent_scope.h"
#include "third_party/blink/renderer/core/css/resolver/style_adjuster.h"
#include "third_party/blink/renderer/core/css/resolver/style_builder_converter.h"
#include "third_party/blink/renderer/core/css/resolver/style_cascade.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_stats.h"
#include "third_party/blink/renderer/core/css/resolver/style_rule_usage_tracker.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css/style_rule_import.h"
#include "third_party/blink/renderer/core/css/style_sheet_contents.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/first_letter_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/named_animation_trigger_map.h"
#include "third_party/blink/renderer/core/dom/node-inl.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_utils.h"
#include "third_party/blink/renderer/core/html/track/text_track.h"
#include "third_party/blink/renderer/core/html/track/text_track_cue.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/mathml/mathml_fraction_element.h"
#include "third_party/blink/renderer/core/mathml/mathml_operator_element.h"
#include "third_party/blink/renderer/core/mathml/mathml_padded_element.h"
#include "third_party/blink/renderer/core/mathml/mathml_space_element.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/media_type_names.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/snap_coordinator.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/scoped_css_name.h"
#include "third_party/blink/renderer/core/style/style_initial_data.h"
#include "third_party/blink/renderer/core/style_property_shorthand.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_transition_element.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

bool IsForPseudoElement(const Element& element,
                        const StyleRequest& style_request) {
  return element.IsPseudoElement() || style_request.IsPseudoStyleRequest();
}

bool IsPseudoElementWithUAStyle(PseudoId pseudo_id) {
  switch (pseudo_id) {
    case kPseudoIdMarker:
    case kPseudoIdScrollButtonBlockStart:
    case kPseudoIdScrollButtonInlineStart:
    case kPseudoIdScrollButtonInlineEnd:
    case kPseudoIdScrollButtonBlockEnd:
    case kPseudoIdScrollMarker:
    case kPseudoIdOverscrollAreaParent:
    case kPseudoIdViewTransition:
    case kPseudoIdViewTransitionGroup:
    case kPseudoIdViewTransitionGroupChildren:
    case kPseudoIdViewTransitionImagePair:
    case kPseudoIdViewTransitionOld:
    case kPseudoIdViewTransitionNew:
    case kPseudoIdSkeleton:
      return true;
    default:
      return false;
  }
}

bool ShouldStoreOldStyle(const StyleRecalcContext& style_recalc_context,
                         StyleResolverState& state,
                         const Element& element) {
  // Storing the old style is only relevant if we risk computing the style
  // more than once for the same element. This can happen if we are currently
  // inside a size query container, resolving position-try-fallbacks, retrying
  // display-lock containment validation, or when auto-size mode may trigger
  // another style recalc.
  //
  // For anchored elements that generate pseudo-elements, we also need to store
  // the old style for animating pseudo-elements because style recalc for the
  // originating anchored elements will always update its pseudo-elements,
  // causing the pseudo-element styling to also have multiple passes.
  //
  // If none of the multiple-resolution cases above apply, we can fall back to
  // the default behavior (in CSSAnimations) of using the current style on
  // Element as the old style.
  //
  // TODO(crbug.com/40943044): We also need to check whether we are a descendant
  // of an element with position-try-fallbacks to cover the case where the
  // descendant explicitly inherits insets or other valid @position-try
  // properties from the element with position-try-fallbacks. This applies to
  // descendants of elements with anchor queries as well.
  LocalFrameView* frame_view = state.GetDocument().View();
  return ((frame_view && frame_view->IsAutoSizeModeEnabled()) ||
          style_recalc_context.size_container ||
          style_recalc_context.has_anchored_container ||
          state.StyleBuilder().HasAnchorFunctions() ||
          state.StyleBuilder().PositionAnchor().IsName() ||
          state.GetElement().ImplicitAnchorElement() ||
          ((state.GetElement().IsPseudoElement() ||
            state.IsForPseudoElement()) &&
           (state.ParentStyle()->HasAnchorFunctions() ||
            state.ParentStyle()->PositionAnchor().IsName())) ||
          state.StyleBuilder().GetPositionTryFallbacks() != nullptr ||
          ((state.StyleBuilder().ContentVisibility() !=
                EContentVisibility::kVisible ||
            element.GetDisplayLockContext()) &&
           RuntimeEnabledFeatures::
               DisplayLockLayoutObjectEligibilityEnabled())) &&
         state.CanAffectAnimations();
}

bool ShouldSetPendingUpdate(StyleResolverState& state, Element& element) {
  if (!state.AnimationUpdate().IsEmpty()) {
    return true;
  }
  // Even when the animation update is empty, we must still set the pending
  // update in order to clear PreviousActiveInterpolationsForAnimations.
  //
  // See CSSAnimations::MaybeApplyPendingUpdate
  if (const ElementAnimations* element_animations =
          element.GetElementAnimations()) {
    return element_animations->CssAnimations()
        .HasPreviousActiveInterpolationsForAnimations();
  }
  return false;
}

void SetAnimationUpdateIfNeeded(const StyleRecalcContext& style_recalc_context,
                                StyleResolverState& state,
                                Element& element) {
  if (auto* data = PostStyleUpdateScope::CurrentAnimationData()) {
    if (ShouldStoreOldStyle(style_recalc_context, state, element)) {
      data->StoreOldStyleIfNeeded(element);
    }
  }

  // If any changes to CSS Animations were detected, stash the update away for
  // application after the layout object is updated if we're in the appropriate
  // scope.
  if (!ShouldSetPendingUpdate(state, element)) {
    return;
  }

  if (auto* data = PostStyleUpdateScope::CurrentAnimationData()) {
    data->SetPendingUpdate(element, state.AnimationUpdate());
  }
}

ElementAnimations* GetElementAnimations(const StyleResolverState& state) {
  if (!state.GetAnimatingElement()) {
    return nullptr;
  }
  return state.GetAnimatingElement()->GetElementAnimations();
}

const Element& UltimateOriginatingElementOrSelf(const Element& element) {
  if (!element.IsPseudoElement()) {
    return element;
  }
  return To<PseudoElement>(element).UltimateOriginatingElement();
}

bool CanStartTransitions(const CSSTransitionData* transition_data) {
  if (!transition_data) {
    return false;
  }
  for (wtf_size_t i = 0; i < transition_data->PropertyList().size(); ++i) {
    if (transition_data->PropertyList()[i].property_type ==
        CSSTransitionData::kTransitionNone) {
      continue;
    }
    AnimationTimeDelta delay =
        CSSTimingData::GetRepeated(transition_data->DelayStartList(), i)
            .AsTimeValue();
    AnimationTimeDelta duration = ANIMATION_TIME_DELTA_FROM_SECONDS(
        CSSTimingData::GetRepeated(transition_data->DurationList(), i).value());
    if (delay + duration > AnimationTimeDelta()) {
      return true;
    }
  }
  return false;
}

bool HasAnimationsOrTransitions(const StyleResolverState& state) {
  if (state.StyleBuilder().Animations() ||
      (state.GetAnimatingElement() &&
       state.GetAnimatingElement()->HasAnimations())) {
    return true;
  }
  if (!state.CanTriggerAnimations() ||
      !CSSAnimations::CanStartTransitionsForStyle(state.OldStyle(),
                                                  state.GetDocument())) {
    return false;
  }
  return CanStartTransitions(state.StyleBuilder().Transitions());
}

bool HasTimelines(const StyleResolverState& state) {
  if (state.StyleBuilder().ScrollTimelineName() &&
      !state.StyleBuilder().ScrollTimelineName()->GetNames().empty()) {
    return true;
  }
  if (state.StyleBuilder().ViewTimelineName() &&
      !state.StyleBuilder().ViewTimelineName()->GetNames().empty()) {
    return true;
  }
  if (!state.StyleBuilder().TimelineScope().IsNone()) {
    return true;
  }
  if (ElementAnimations* element_animations = GetElementAnimations(state)) {
    return element_animations->CssAnimations().HasTimelines();
  }
  return false;
}

bool IsAnimationStyleChange(Element& element) {
  if (auto* element_animations = element.GetElementAnimations()) {
    return element_animations->IsAnimationStyleChange();
  }
  return false;
}

// Whether the element declares named triggers (e.g. via timeline-trigger) or
// still has triggers from a previous style.
bool HasNamedTriggers(const StyleResolverState& state) {
  if (const CSSAnimationData* data = state.StyleBuilder().Animations()) {
    if (std::ranges::any_of(
            data->TimelineTriggerNameList(),
            [](const Member<const ScopedCSSName>& name) { return !!name; })) {
      return true;
    }
  }
  const NamedAnimationTriggerMap* triggers =
      state.GetAnimatingElement() ? state.GetAnimatingElement()->NamedTriggers()
                                  : nullptr;
  return triggers && !triggers->empty();
}

#if DCHECK_IS_ON()
// Compare the base computed style with the one we compute to validate that the
// optimization is sound. A return value of g_null_atom means the diff was
// empty (which is what we want).
String ComputeBaseComputedStyleDiff(const ComputedStyle* base_computed_style,
                                    const ComputedStyle& computed_style) {
  using DebugDiff = ComputedStyleBase::DebugDiff;
  using DebugField = ComputedStyleBase::DebugField;

  if (!base_computed_style) {
    return g_null_atom;
  }
  if (*base_computed_style == computed_style) {
    return g_null_atom;
  }

  HashSet<DebugField> exclusions;

  // Under certain conditions ComputedStyle::operator==() may return false for
  // differences that are permitted during an animation.
  // The FontFaceCache version number may be increased without forcing a style
  // recalc (see crbug.com/471079).
  if (!base_computed_style->GetFont()->IsFallbackValid()) {
    exclusions.insert(DebugField::font_);
  }

  // Images use instance equality rather than value equality (see
  // crbug.com/781461).
  if (!CSSPropertyEquality::PropertiesEqual(
          PropertyHandle(CSSProperty::Get(CSSPropertyID::kBackgroundImage)),
          *base_computed_style, computed_style)) {
    exclusions.insert(DebugField::background_);
  }
  if (!CSSPropertyEquality::PropertiesEqual(
          PropertyHandle(CSSProperty::Get(CSSPropertyID::kMaskImage)),
          *base_computed_style, computed_style)) {
    exclusions.insert(DebugField::mask_);
  }
  if (!CSSPropertyEquality::PropertiesEqual(
          PropertyHandle(CSSProperty::Get(CSSPropertyID::kBorderImageSource)),
          *base_computed_style, computed_style)) {
    exclusions.insert(DebugField::border_image_);
  }

  // clip_path_ too, for the reference.
  if (!CSSPropertyEquality::PropertiesEqual(
          PropertyHandle(CSSProperty::Get(CSSPropertyID::kClipPath)),
          *base_computed_style, computed_style)) {
    exclusions.insert(DebugField::clip_path_);
  }

  // Changes to this flag caused by history.pushState do not always mark
  // for recalc in time, yet VisitedLinkState::DetermineLinkState will provide
  // the up-to-date answer when polled.
  //
  // See crbug.com/1158076.
  exclusions.insert(DebugField::inside_link_);

  // HighlightData is calculated after StyleResolver::ResolveStyle, hence any
  // freshly resolved style for diffing purposes will not contain the updated
  // HighlightData. We can safely ignore this because animations and inline
  // styles do not affect the presence or absence of the various highlight
  // styles, and we will invariably update those styles when we return to
  // RecalcOwnStyle, regardless of how ResolveStyle produces its result.
  exclusions.insert(DebugField::highlight_data_);

  // IsCSSInert and IsHTMLInert flags are updated at the end of ResolveStyle,
  // which means the freshly resolved style will not have these flags updated
  // yet. Animations may affect inertness, yet they don't need to know whether
  // inertness has been applied in the base style.
  exclusions.insert(DebugField::is_css_inert_);
  exclusions.insert(DebugField::is_css_inert_is_inherited_);
  exclusions.insert(DebugField::is_html_inert_);
  exclusions.insert(DebugField::is_html_inert_is_inherited_);
  exclusions.insert(DebugField::can_escape_overscroll_inertness_);

  Vector<DebugDiff> diff = base_computed_style->DebugDiffFields(computed_style);

  StringBuilder builder;

  for (const DebugDiff& d : diff) {
    if (exclusions.Contains(d.field)) {
      continue;
    }
    builder.Append(ComputedStyleBase::DebugFieldToString(d.field));
    builder.Append("(was ");
    builder.Append(d.actual.c_str());
    builder.Append(", should be ");
    builder.Append(d.correct.c_str());
    builder.Append(") ");
  }

  if (builder.empty()) {
    return g_null_atom;
  }

  return StrCat({"Field diff: ", builder.ReleaseString()});
}
#endif  // DCHECK_IS_ON()

// When force-computing the base computed style for validation purposes,
// we need to reset the StyleCascade when the base computed style optimization
// is used. This is because we don't want the computation of the base to
// populate the cascade, as they are supposed to be empty when the optimization
// is in use. This is to match the behavior of non-DCHECK builds.
void MaybeResetCascade(StyleCascade& cascade) {
#if DCHECK_IS_ON()
  cascade.Reset();
#endif  // DCHECK_IS_ON()
}

PseudoId GetPseudoId(const Element& element, ElementRuleCollector* collector) {
  if (element.IsPseudoElement()) {
    return element.GetPseudoIdForStyling();
  }

  return collector ? collector->GetPseudoId() : kPseudoIdNone;
}

void UseCountLegacyOverlapping(Document& document,
                               const ComputedStyle& a,
                               const ComputedStyleBuilder& b) {
  if (a.PerspectiveOrigin() != b.PerspectiveOrigin()) {
    document.CountUse(WebFeature::kCSSLegacyPerspectiveOrigin);
  }
  if (a.GetTransformOrigin() != b.GetTransformOrigin()) {
    document.CountUse(WebFeature::kCSSLegacyTransformOrigin);
  }
  if (a.BorderImage() != b.BorderImage()) {
    document.CountUse(WebFeature::kCSSLegacyBorderImage);
  }
  if ((a.BorderTopWidth() != b.BorderTopWidth()) ||
      (a.BorderRightWidth() != b.BorderRightWidth()) ||
      (a.BorderBottomWidth() != b.BorderBottomWidth()) ||
      (a.BorderLeftWidth() != b.BorderLeftWidth())) {
    document.CountUse(WebFeature::kCSSLegacyBorderImageWidth);
  }
}

void ApplyLengthConversionFlags(StyleResolverState& state) {
  using Flags = CSSToLengthConversionData::Flags;
  using Flag = CSSToLengthConversionData::Flag;

  Flags flags = state.TakeLengthConversionFlags();
  if (!flags) {
    return;
  }

  ComputedStyleBuilder& builder = state.StyleBuilder();

  if (flags & static_cast<Flags>(Flag::kEm)) {
    builder.SetHasEmUnits(true);
  }
  if (flags & static_cast<Flags>(Flag::kRootFontRelative)) {
    builder.SetHasRootRelativeUnits(true);
  }
  if (flags & static_cast<Flags>(Flag::kGlyphRelative)) {
    builder.SetHasGlyphRelativeUnits(true);
  }
  if (flags & (static_cast<Flags>(Flag::kViewport) |
               static_cast<Flags>(Flag::kSmallLargeViewport))) {
    builder.SetHasStaticViewportUnits();
  }
  if (flags & static_cast<Flags>(Flag::kDynamicViewport)) {
    builder.SetHasDynamicViewportUnits();
  }
  if (flags & (static_cast<Flags>(Flag::kDynamicViewport) |
               static_cast<Flags>(Flag::kSmallLargeViewport))) {
    UseCounter::CountWebDXFeature(state.GetDocument(),
                                  WebDXFeature::kViewportUnitVariants);
  }
  if (flags & static_cast<Flags>(Flag::kContainerRelative)) {
    builder.SetDependsOnSizeContainerQueries(true);
    builder.SetHasContainerRelativeValue(true);
  }
  if (flags & static_cast<Flags>(Flag::kTreeScopedReference)) {
    state.SetHasTreeScopedReference();
  }
  if (flags & static_cast<Flags>(Flag::kAnchorRelative)) {
    builder.SetHasAnchorFunctions(true);
  }
  if (flags & static_cast<Flags>(Flag::kDefaultAnchorRelative)) {
    builder.SetHasDefaultAnchorFunctions(true);
  }
  if (flags & static_cast<Flags>(Flag::kLogicalDirectionRelative)) {
    builder.SetHasLogicalDirectionRelativeUnits(true);
  }
  if (flags & static_cast<Flags>(Flag::kCapRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasCapUnits);
  }
  if (flags & static_cast<Flags>(Flag::kRcapRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasRcapUnits);
  }
  if (flags & static_cast<Flags>(Flag::kIcRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasIcUnits);
  }
  if (flags & static_cast<Flags>(Flag::kRicRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasRicUnits);
  }
  if (flags & static_cast<Flags>(Flag::kLhRelative)) {
    builder.SetHasLineHeightRelativeUnits(true);
    UseCounter::Count(state.GetDocument(), WebFeature::kHasLhUnits);
  }
  if (flags & static_cast<Flags>(Flag::kRlhRelative)) {
    builder.SetHasLineHeightRelativeUnits(true);
    builder.SetHasRootRelativeUnits(true);
    UseCounter::Count(state.GetDocument(), WebFeature::kHasRlhUnits);
  }
  if (flags & static_cast<Flags>(Flag::kChRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasChUnits);
  }
  if (flags & static_cast<Flags>(Flag::kRchRelative)) {
    UseCounter::Count(state.GetDocument(), WebFeature::kHasRchUnits);
  }
  if (flags & static_cast<Flags>(Flag::kSiblingRelative)) {
    builder.SetHasSiblingFunctions(true);
  }
  if (flags & static_cast<Flags>(Flag::kElementDependentRandom)) {
    builder.SetHasElementDependentRandomFunctions(true);
  }
}

void ApplyInertness(StyleResolverState& state) {
  std::optional<bool> html_inert;
  std::optional<bool> css_inert;

  if (state.StyleBuilder().Interactivity() == EInteractivity::kInert &&
      !state.StyleBuilder().InteractivityIsInherited()) {
    // If we applied interactivity:inert to this element, we also need to
    // set IsCSSInert to true. With this flag set, it is not possible to escape
    // CSS inertness in the subtree with 'interactivity' set to 'auto' in a
    // descendant.
    //
    // TODO(crbug.com/413291835): This is not in line with the current spec.
    //
    // We explicitly set css_inert even if the inherited IsCSSInert is already
    // true because we need independent property inheritance from an ancestor
    // to stop by setting IsCSSInertIsInherited to false.
    css_inert = true;
  }

  const Element& element = state.GetElement();
  Document& document = element.GetDocument();
  const Element* modal_element = document.ActiveModalDialog();
  if (!modal_element) {
    modal_element = Fullscreen::FullscreenElementFrom(document);
  }
  if (modal_element) {
    if (modal_element == element) {
      // Modal elements escape inertness unless the element itself is inerted by
      // an inert attribute or interactivity style.
      if (!html_inert.has_value()) {
        html_inert = false;
      }
      if (!css_inert.has_value()) {
        css_inert = false;
      }
    } else if (element == document.documentElement()) {
      // The rest of the document is inerted by modal dialogs and fullscreen'ed
      // elements.
      html_inert = true;
    }
  }

  if (StyleBaseData* base_data = state.StyleBuilder().BaseData()) {
    if (base_data->GetBaseComputedStyle()->Display() == EDisplay::kNone) {
      // Elements which are transitioning to display:none should become inert:
      // https://github.com/w3c/csswg-drafts/issues/8389
      html_inert = true;
    }
  }

  bool can_escape_overscroll_inertness = false;
  if (state.HasOverscrollContainerAncestor()) {
    StyleAdjuster::AdjustOverscrollInertness(state, html_inert,
                                             can_escape_overscroll_inertness);
  }

  if (html_inert.has_value()) {
    state.StyleBuilder().SetIsHTMLInert(html_inert.value());
    state.StyleBuilder().SetIsHTMLInertIsInherited(false);
  }
  if (css_inert.has_value()) {
    state.StyleBuilder().SetIsCSSInert(css_inert.value());
    state.StyleBuilder().SetIsCSSInertIsInherited(false);
  }
  if (html_inert.has_value() || css_inert.has_value()) {
    state.StyleBuilder().SetCanEscapeOverscrollInertness(
        can_escape_overscroll_inertness && !css_inert.value_or(false));
  }
}

}  // namespace

static CSSPropertyValueSet* LeftToRightDeclaration() {
  static base::NoDestructor<Persistent<MutableCSSPropertyValueSet>>
      left_to_right_decl{
          MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLQuirksMode)};
  CHECK(IsMainThread());
  if ((*left_to_right_decl)->IsEmpty()) {
    (*left_to_right_decl)
        ->SetLonghandProperty(CSSPropertyID::kDirection, CSSValueID::kLtr);
  }
  return *left_to_right_decl;
}

static CSSPropertyValueSet* RightToLeftDeclaration() {
  static base::NoDestructor<Persistent<MutableCSSPropertyValueSet>>
      right_to_left_decl{
          MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLQuirksMode)};
  CHECK(IsMainThread());
  if ((*right_to_left_decl)->IsEmpty()) {
    (*right_to_left_decl)
        ->SetLonghandProperty(CSSPropertyID::kDirection, CSSValueID::kRtl);
  }
  return *right_to_left_decl;
}

static CSSPropertyValueSet* DocumentElementUserAgentDeclarations() {
  static base::NoDestructor<Persistent<MutableCSSPropertyValueSet>>
      document_element_ua_decl{
          MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode)};
  CHECK(IsMainThread());
  if ((*document_element_ua_decl)->IsEmpty()) {
    (*document_element_ua_decl)
        ->SetProperty(CSSPropertyID::kColor, *CSSInitialColorValue::Create());
  }
  return *document_element_ua_decl;
}

// The 'color' property conditionally inherits from the *used* value of its
// parent, and we rely on an explicit value in the cascade to implement this.
// https://drafts.csswg.org/css-color-adjust-1/#propdef-forced-color-adjust
static CSSPropertyValueSet* ForcedColorsUserAgentDeclarations() {
  static base::NoDestructor<Persistent<MutableCSSPropertyValueSet>> decl{
      MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode)};
  CHECK(IsMainThread());
  if ((*decl)->IsEmpty()) {
    (*decl)->SetProperty(CSSPropertyID::kColor, *CSSInheritedValue::Create());
  }
  return *decl;
}

// UA rule: * { overlay: none !important }
static CSSPropertyValueSet* UniversalOverlayUserAgentDeclaration() {
  static base::NoDestructor<Persistent<MutableCSSPropertyValueSet>> decl{
      MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode)};
  CHECK(IsMainThread());

  if ((*decl)->IsEmpty()) {
    (*decl)->SetProperty(CSSPropertyID::kOverlay,
                         *CSSIdentifierValue::Create(CSSValueID::kNone),
                         true /* important */);
  }
  return *decl;
}

static void CollectScopedResolversForHostedShadowTrees(
    const Element& element,
    HeapVector<Member<ScopedStyleResolver>, 8>& resolvers) {
  ShadowRoot* root = element.GetShadowRoot();
  if (!root) {
    return;
  }

  // Adding scoped resolver for active shadow roots for shadow host styling.
  if (ScopedStyleResolver* resolver = root->GetScopedStyleResolver()) {
    resolvers.push_back(resolver);
  }
}

StyleResolver::StyleResolver(Document& document) : document_(document) {
  UpdateMediaType();
}

StyleResolver::~StyleResolver() = default;

void StyleResolver::Dispose() {
  matched_properties_cache_.Clear();
}

void StyleResolver::SetRuleUsageTracker(StyleRuleUsageTracker* tracker) {
  tracker_ = tracker;
}

namespace {

inline ScopedStyleResolver* ScopedResolverFor(const Element& element) {
  TreeScope* tree_scope = &element.GetTreeScope();
  if (const auto* svg_element = DynamicTo<SVGElement>(element)) {
    if (SVGElement* corresponding = svg_element->CorrespondingElement()) {
      tree_scope = &corresponding->GetTreeScope();
    }
  }
  if (ScopedStyleResolver* resolver = tree_scope->GetScopedStyleResolver()) {
    DCHECK(!element.IsVTTElement());
    return resolver;
  }

  return nullptr;
}

struct UAShadowPseudoResult {
  bool use_parent_resolver;
  bool cascade_style_attribute_in_parent_scope;
};

inline UAShadowPseudoResult UAShadowPseudoCascading(const Element& element) {
  // Rules for ::cue and custom pseudo-elements like
  // ::-webkit-meter-bar pierce through a single shadow dom boundary and apply
  // to elements in sub-scopes.
  TreeScope* tree_scope = element.GetTreeScope().ParentTreeScope();
  if (!tree_scope) {
    return {false, false};
  }
  const AtomicString& shadow_pseudo_id = element.ShadowPseudoId();
  bool is_vtt = element.IsVTTElement();
  if (shadow_pseudo_id.empty() && !is_vtt) {
    return {false, false};
  }
  ScopedStyleResolver* parent_resolver = tree_scope->GetScopedStyleResolver();
  if (!parent_resolver) {
    return {true, false};
  }
  // Going forward, for shadow pseudo IDs that we standardize as
  // pseudo-elements, we expect styles specified by the author using the
  // pseudo-element to override styles specified in style attributes in
  // the user agent shadow DOM.  However, since we have a substantial
  // number of existing uses with :-webkit-* and :-internal-* pseudo-
  // elements that do not override the style attribute, we do not apply
  // this (developer-expected) behavior to those existing
  // pseudo-elements.  (It's possible that we could, but it would
  // require a good bit of compatibility analysis.)
  DCHECK(shadow_pseudo_id.empty() || !shadow_pseudo_id.starts_with("-") ||
         shadow_pseudo_id.starts_with("-webkit-") ||
         shadow_pseudo_id.starts_with("-internal-"))
      << "shadow pseudo IDs should either begin with -webkit- or -internal- "
         "or not begin with a -";
  return {true, shadow_pseudo_id.starts_with("-")};
}

// Matches :host and :host-context rules if the element is a shadow host.
// It matches rules from the ShadowHostRules of the ScopedStyleResolver
// of the attached shadow root.
void MatchHostRules(const Element& element,
                    ElementRuleCollector& collector,
                    StyleRuleUsageTracker* tracker) {
  ShadowRoot* shadow_root = element.GetShadowRoot();
  ScopedStyleResolver* resolver =
      shadow_root ? shadow_root->GetScopedStyleResolver() : nullptr;
  if (!resolver) {
    return;
  }
  collector.ClearMatchedRules();
  collector.BeginAddingAuthorRulesForTreeScope(resolver->GetTreeScope());
  resolver->CollectMatchingShadowHostRules(collector);
  collector.SortAndTransferMatchedRules(
      CascadeOrigin::kAuthor, /*is_vtt_embedded_style=*/false, tracker);
}

void MatchSlottedRules(const Element&,
                       ElementRuleCollector&,
                       StyleRuleUsageTracker* tracker);
void MatchSlottedRulesForUAHost(const Element& element,
                                ElementRuleCollector& collector,
                                StyleRuleUsageTracker* tracker) {
  if (shadow_element_utils::PseudoIdForShadowElementName(
          element.ShadowPseudoId()) == kPseudoIdNone) {
    return;
  }

  // We allow UA shadow pseudo-elements such as ::placeholder after ::slotted().
  // Since we are matching such pseudo-elements starting from inside the UA
  // shadow DOM of the element having the placeholder, we need to match
  // ::slotted rules from the scopes to which the placeholder's host element may
  // be slotted.
  //
  // Example:
  //
  // <div id=host>
  //   <:shadow-root>
  //     <style>::slotted(input)::placeholder { color: green }</style>
  //     <slot />
  //   </:shadow-root>
  //   <input placeholder="PLACEHOLDER-TEXT">
  //     <:ua-shadow-root>
  //       ... <placeholder>PLACEHOLDER-TEXT</placeholder> ...
  //     </:ua-shadow-root>
  //   </input>
  // </div>
  //
  // Here we need to match the ::slotted rule from the #host shadow tree where
  // the input is slotted on the placeholder element.
  DCHECK(element.OwnerShadowHost());
  MatchSlottedRules(*element.OwnerShadowHost(), collector, tracker);
}

// Matches `::slotted` selectors. It matches rules in the element's slot's
// scope. If that slot is itself slotted it will match rules in the slot's
// slot's scope and so on. The result is that it considers a chain of scopes
// descending from the element's own scope.
void MatchSlottedRules(const Element& element,
                       ElementRuleCollector& collector,
                       StyleRuleUsageTracker* tracker) {
  MatchSlottedRulesForUAHost(element, collector, tracker);
  HeapVector<std::pair<Member<HTMLSlotElement>, Member<ScopedStyleResolver>>>
      resolvers;
  {
    HTMLSlotElement* slot = element.AssignedSlot();
    if (!slot) {
      return;
    }

    for (; slot; slot = slot->AssignedSlot()) {
      if (ScopedStyleResolver* resolver =
              slot->GetTreeScope().GetScopedStyleResolver()) {
        resolvers.push_back(std::make_pair(slot, resolver));
      }
    }
  }

  for (const auto& [slot, resolver] : std::views::reverse(resolvers)) {
    collector.ClearMatchedRules();
    collector.BeginAddingAuthorRulesForTreeScope(slot->GetTreeScope());
    resolver->CollectMatchingSlottedRules(collector);
    collector.SortAndTransferMatchedRules(
        CascadeOrigin::kAuthor, /*is_vtt_embedded_style=*/false, tracker);
  }
}

const TextTrack* GetTextTrackFromElement(const Element& element) {
  if (auto* vtt_element = DynamicTo<VTTElement>(element)) {
    return vtt_element->GetTrack();
  }
  if (auto* vtt_cue_background_box = DynamicTo<VTTCueBackgroundBox>(element)) {
    return vtt_cue_background_box->GetTrack();
  }
  return nullptr;
}

void MatchVTTRules(const Element& element,
                   ElementRuleCollector& collector,
                   StyleRuleUsageTracker* tracker) {
  const TextTrack* text_track = GetTextTrackFromElement(element);
  if (!text_track) {
    return;
  }
  const HeapVector<Member<CSSStyleSheet>>& styles =
      text_track->GetCSSStyleSheets();
  if (!styles.empty()) {
    collector.ClearMatchedRules();

    StyleEngine& style_engine = element.GetDocument().GetStyleEngine();
    Element* vtt_originating_element =
        style_engine.EnsureVTTOriginatingElement();

    // We could cache the MatchRequests here, but this happens rarely enough
    // that it's not worth it. We just take the performance hit and construct
    // them anew every time.
    unsigned rule_set_group_index = 0;
    RuleSetGroup rule_set_group{rule_set_group_index++};

    for (CSSStyleSheet* style : styles) {
      RuleSet* rule_set = style_engine.RuleSetForSheet(*style, /*mixins=*/{});
      if (!rule_set) {
        continue;
      }
      rule_set_group.AddRuleSet(rule_set);
      if (rule_set_group.IsFull()) {
        MatchRequest match_request(rule_set_group, /*scope=*/nullptr,
                                   vtt_originating_element);
        collector.CollectMatchingRules(match_request,
                                       /*part_names*/ nullptr);
        rule_set_group = RuleSetGroup{rule_set_group_index++};
      }
    }
    if (!rule_set_group.IsEmpty()) {
      MatchRequest match_request(rule_set_group, /*scope=*/nullptr,
                                 vtt_originating_element);
      collector.CollectMatchingRules(match_request,
                                     /*part_names*/ nullptr);
    }

    collector.SortAndTransferMatchedRules(
        CascadeOrigin::kAuthor, true /* is_vtt_embedded_style */, tracker);
  }
}

void MatchHostPartRules(const Element& element,
                        ElementRuleCollector& collector,
                        StyleRuleUsageTracker* tracker) {
  DOMTokenList* part = element.GetPart();
  if (!part || !part->length() || !element.IsInShadowTree()) {
    return;
  }

  PartNames current_names(part->TokenSet());

  // Consider ::part rules in this element’s tree scope, which only match if
  // preceded by a :host or :host() that matches one of its containing shadow
  // hosts (see MatchForRelation).
  TreeScope& tree_scope = element.GetTreeScope();
  if (ScopedStyleResolver* resolver = tree_scope.GetScopedStyleResolver()) {
    resolver->CollectMatchingPartPseudoRules(collector, &current_names);
  }
}

void MatchStyleAttribute(const Element& element,
                         ElementRuleCollector& collector,
                         StyleRuleUsageTracker* tracker) {
  if (element.IsStyledElement() && element.InlineStyle() &&
      collector.GetPseudoId() == kPseudoIdNone) {
    collector.AddElementStyleProperties(
        element.InlineStyle(), CascadeOrigin::kAuthor,
        /*is_cacheable=*/true, /*is_inline_style=*/true);
  }
}

// Matches rules from the element's scope. The selectors may cross shadow
// boundaries during matching, like for :host-context.
void MatchElementScopeRules(const Element& element,
                            ElementRuleCollector& collector,
                            StyleRuleUsageTracker* tracker) {
  ScopedStyleResolver* element_scope_resolver = ScopedResolverFor(element);
  // UA shadow pseudo-element cascading and ::part() rules only apply to
  // elements inside shadow trees.
  const bool in_shadow_tree = element.IsInShadowTree();
  const bool cascade_style_attribute_in_parent_scope =
      in_shadow_tree &&
      UAShadowPseudoCascading(element).cascade_style_attribute_in_parent_scope;

  collector.BeginAddingAuthorRulesForTreeScope(element.GetTreeScope());
  if (element_scope_resolver) {
    ElementRuleCollector::ScopedRuleTreeScope scope(
        collector, element_scope_resolver->GetTreeScope());
    collector.ClearMatchedRules();
    element_scope_resolver->CollectMatchingElementScopeRules(
        element.GetTreeScope().RootNode(), collector,
        /*part_shadow_host*/ nullptr);
    if (in_shadow_tree) {
      MatchHostPartRules(element, collector, tracker);
    }
    collector.SortAndTransferMatchedRules(
        CascadeOrigin::kAuthor, /*is_vtt_embedded_style=*/false, tracker);
  }
  if (!cascade_style_attribute_in_parent_scope) {
    MatchStyleAttribute(element, collector, tracker);
  }
}

void MatchOuterScopeRules(const Element& matching_element,
                          ElementRuleCollector& collector,
                          StyleRuleUsageTracker* tracker) {
  // Because ::part() is never allowed after ::part(), or after another
  // pseudo-element, and because elements (generally those in UA shadow trees,
  // but this is also used for VTT) that are exposed as pseudos ("shadow
  // pseudos") are never exposed as parts, the rules from a particular scope
  // can only be used for one of the states below.
  enum class MatchingState {
    kDone,
    kShadowPseudo,
    kPart,
    kPartAboveShadowPseudo,
  };

  MatchingState state = MatchingState::kDone;

  // Given an element that we're trying to match, and a scope containing
  // style rules, there is only a single set of part names that can
  // match the element in that scope.  (It doesn't depend on the
  // selector.  It only depends on what parts are exported from each
  // scope to the scope outside it, via either part= or exportparts=.)
  //
  // This does depend on the idea (see above) that the same element can't be
  // exposed as both a UA shadow pseudo and as a part.
  //
  // Present when state is kMatchingPart or kMatchingPartAboveShadowPseudo.
  std::optional<PartNames> current_part_names;

  auto set_part_names = [&current_part_names](const Element* element) -> bool {
    if (DOMTokenList* part = element->GetPart()) {
      if (part->length() && element->IsInShadowTree()) {
        current_part_names.emplace(part->TokenSet());
        return true;
      }
    }
    current_part_names.reset();
    return false;
  };

  bool style_attribute_cascaded_in_parent_scope = false;
  if (set_part_names(&matching_element)) {
    state = MatchingState::kPart;
  } else {
    UAShadowPseudoResult spr = UAShadowPseudoCascading(matching_element);
    if (spr.use_parent_resolver) {
      state = MatchingState::kShadowPseudo;
      style_attribute_cascaded_in_parent_scope =
          spr.cascade_style_attribute_in_parent_scope;
    }
  }

  // Consider rules for ::part() and for UA shadow pseudo-elements from scopes
  // outside this tree scope.  Note that :host::part() rules in the element's
  // own scope are considered in MatchElementScopeRules.
  for (const Element* element = matching_element.OwnerShadowHost();
       element && state != MatchingState::kDone;
       element = element->OwnerShadowHost()) {
    // Consider the ::part rules and pseudo-element rules for the given scope.
    TreeScope& tree_scope = element->GetTreeScope();
    if (ScopedStyleResolver* resolver = tree_scope.GetScopedStyleResolver()) {
      collector.ClearMatchedRules();
      collector.BeginAddingAuthorRulesForTreeScope(resolver->GetTreeScope());
      if (state == MatchingState::kPart) {
        resolver->CollectMatchingPartPseudoRules(collector,
                                                 &*current_part_names);
      } else {
        resolver->CollectMatchingElementScopeRules(
            tree_scope.RootNode(), collector,
            base::OptionalToPtr(current_part_names));
      }

      collector.SortAndTransferMatchedRules(
          CascadeOrigin::kAuthor, /*is_vtt_embedded_style=*/false, tracker);

      if (style_attribute_cascaded_in_parent_scope) {
        MatchStyleAttribute(matching_element, collector, tracker);
      }
    }

    if (state == MatchingState::kShadowPseudo) {
      CHECK(!current_part_names);
      // The style attribute only goes in the parent scope (in some legacy
      // cases), never higher.
      style_attribute_cascaded_in_parent_scope = false;

      if (set_part_names(element)) {
        state = MatchingState::kPartAboveShadowPseudo;
      } else {
        // For now we only handle shadow pseudos in the parent scope.
        //
        // TODO(https://crbug.com/356158098): In theory this should be an
        // "else if (element->ShadowPseudoId().empty())", since there could be
        // a chain of pseudo-elements in the next scope outside, and we should
        // continue looping when there are more shadow pseudos to match.
        // However, we don't currently parse any such selectors as valid
        // right now, so it seems wasteful to gather rules from the second
        // outer scope (for example, on an element that's conceptually
        // ::-webkit-media-controls-timeline::-webkit-slider-container) when
        // we know none of them will match.
        state = MatchingState::kDone;
      }
    } else {
      CHECK(current_part_names);
      // Subsequent containing tree scopes require mapping part names through
      // @exportparts before considering ::part rules. If no parts are
      // forwarded, the element is now unreachable and we can stop handling
      // ::part() rules.
      if (element->HasPartNamesMap()) {
        current_part_names->PushMap(*element->PartNamesMap());
      } else {
        state = MatchingState::kDone;
      }
    }
  }
}

}  // namespace

void StyleResolver::MatchPositionTryRules(ElementRuleCollector& collector) {
  collector.AddTryStyleProperties();
  collector.AddTryTacticsStyleProperties();
}

void StyleResolver::MatchAuthorRules(const Element& element,
                                     ElementRuleCollector& collector) {
  const Element& originating_element =
      UltimateOriginatingElementOrSelf(element);
  // Pseudo-elements are in the same tree scope as their originating element.
  const bool in_shadow_tree = originating_element.IsInShadowTree();
  MatchHostRules(originating_element, collector, tracker_);
  // ::slotted() rules can only match slotted elements (children of shadow
  // hosts), or UA shadow pseudo-elements (see MatchSlottedRulesForUAHost()).
  if (in_shadow_tree || IsShadowHost(originating_element.parentElement())) {
    MatchSlottedRules(originating_element, collector, tracker_);
  }
  MatchElementScopeRules(element, collector, tracker_);
  if (in_shadow_tree) {
    MatchOuterScopeRules(originating_element, collector, tracker_);
    MatchVTTRules(element, collector, tracker_);
  }
  MatchPositionTryRules(collector);
}

void StyleResolver::MatchUserRules(ElementRuleCollector& collector) {
  collector.ClearMatchedRules();
  GetDocument().GetStyleEngine().CollectMatchingUserRules(collector);
  collector.SortAndTransferMatchedRules(
      CascadeOrigin::kUser, /*is_vtt_embedded_style=*/false, tracker_);
}

namespace {

bool IsInMediaUAShadow(const Element& element) {
  ShadowRoot* root =
      UltimateOriginatingElementOrSelf(element).ContainingShadowRoot();
  if (!root || !root->IsUserAgent()) {
    return false;
  }
  ShadowRoot* outer_root;
  do {
    outer_root = root;
    root = root->host().ContainingShadowRoot();
  } while (root && root->IsUserAgent());
  return outer_root->host().IsMediaElement();
}

}  // namespace

void StyleResolver::SetZoomedInitialLineWidths(float zoom,
                                               ComputedStyleBuilder& builder) {
  builder.SetBorderTopWidth(StyleBuilderConverter::ClampLineWidth(
      ComputedStyleInitialValues::InitialBorderTopWidth() * zoom));
  builder.SetBorderRightWidth(StyleBuilderConverter::ClampLineWidth(
      ComputedStyleInitialValues::InitialBorderRightWidth() * zoom));
  builder.SetBorderBottomWidth(StyleBuilderConverter::ClampLineWidth(
      ComputedStyleInitialValues::InitialBorderBottomWidth() * zoom));
  builder.SetBorderLeftWidth(StyleBuilderConverter::ClampLineWidth(
      ComputedStyleInitialValues::InitialBorderLeftWidth() * zoom));
  builder.SetOutlineWidth(StyleBuilderConverter::ClampLineWidth(
      ComputedStyleInitialValues::InitialOutlineWidth() * zoom));
  const int initial_gap_rule_width =
      ComputedStyleInitialValues::InitialGapRuleWidth();
  builder.SetColumnRuleWidthInternal(GapDataList<int>(
      StyleBuilderConverter::ClampLineWidth(initial_gap_rule_width * zoom)));
  builder.SetRowRuleWidthInternal(GapDataList<int>(
      StyleBuilderConverter::ClampLineWidth(initial_gap_rule_width * zoom)));
}

template <typename Functor>
void StyleResolver::ForEachUARulesForElement(const Element& element,
                                             ElementRuleCollector* collector,
                                             Functor& func) const {
  CSSDefaultStyleSheets& default_style_sheets =
      CSSDefaultStyleSheets::Instance();
  if (element.IsHTMLElement() || element.IsPseudoElement() ||
      element.IsVTTElement()) [[likely]] {
    func(default_style_sheets.DefaultHtmlStyle(), kHTMLUASheet);
  } else if (element.IsSVGElement()) {
    func(default_style_sheets.DefaultSVGStyle(), kSVGUASheet);
  } else if (element.namespaceURI() == mathml_names::kNamespaceURI) {
    func(default_style_sheets.DefaultMathMLStyle(), kMathMLUASheet);
  }
  if (Fullscreen::HasFullscreenElements()) {
    func(default_style_sheets.DefaultFullscreenStyle(), kFullscreenUASheet);
  }

  // In quirks mode, we match rules from the quirks user agent sheet.
  if (GetDocument().InQuirksMode()) {
    func(default_style_sheets.DefaultHtmlQuirksStyle(), kQuirksUASheet);
  }

  // If document uses view source styles (in view source mode or in xml
  // viewer mode), then we match rules from the view source style sheet.
  if (GetDocument().IsViewSource()) {
    func(default_style_sheets.DefaultViewSourceStyle(), kViewSourceUASheet);
  }

  // If the system is in forced colors mode, match rules from the forced colors
  // style sheet.
  if (IsForcedColorsModeEnabled()) {
    func(default_style_sheets.DefaultForcedColorStyle(), kForcedColorsUASheet);
  }

  if (GetDocument().IsJSONDocument()) {
    func(default_style_sheets.DefaultJSONDocumentStyle(), kJSONUASheet);
  }

  const auto pseudo_id = GetPseudoId(element, collector);
  if (pseudo_id == kPseudoIdNone) {
    return;
  }

  if (IsPseudoElementWithUAStyle(pseudo_id) &&
      default_style_sheets.DefaultPseudoElementStyleOrNull()) {
    func(default_style_sheets.DefaultPseudoElementStyleOrNull(),
         kPseudoElementUASheet);
  }
  if (IsTransitionPseudoElement(pseudo_id)) {
    if (auto* rule_set =
            GetDocument().GetStyleEngine().ActiveViewTransitionStyle(element)) {
      func(rule_set, kViewTransitionUASheet);
    }
  }
}

void StyleResolver::MatchUARules(const Element& element,
                                 ElementRuleCollector& collector) {
  collector.SetMatchingUARules(true);

  // Figure out which UA RuleSets are active for this element right now.
  // We use that to build up a bitmap, which we use as a cache key to avoid
  // recomputing the MatchRequest. If we actually need to make one, we'll
  // do another call to ForEachUARulesForElement() below where we actually
  // care about the RuleSet pointers. (If the RuleSet pointers for a given
  // key change, CSSDefaultStyleSheets will clear the cache for us.)
  unsigned cache_key = 0;
  auto func = [&cache_key](RuleSet* rules, unsigned rule_set_index) {
    cache_key |= 1 << rule_set_index;
  };
  ForEachUARulesForElement(element, &collector, func);

  // View transitions can come and go without much notice for us.
  // Instead of trying to figure out when to invalidate the cache,
  // we just disable it entirely when view transitions are in use.
  const bool can_use_cache = (cache_key & (1 << kViewTransitionUASheet)) == 0;

  RuleSetGroup* rule_set_group = nullptr;
  HeapVector<std::pair<unsigned, RuleSetGroup>>& rule_set_group_cache =
      CSSDefaultStyleSheets::Instance().RuleSetGroupCache();
  for (auto& [key, value] : rule_set_group_cache) {
    if (key == cache_key) {
      rule_set_group = &value;
      break;
    }
  }
  if (rule_set_group == nullptr || !can_use_cache) {
    // We need to create a new RuleSetGroup.
    if (rule_set_group == nullptr) {
      rule_set_group_cache.emplace_back(
          cache_key, RuleSetGroup(/*rule_set_group_index=*/0u));
      rule_set_group = &rule_set_group_cache.back().second;
    } else {
      // Reuse the memory from the previous one, but discard its contents.
      *rule_set_group = RuleSetGroup(/*rule_set_group_index=*/0u);
    }
    auto func2 = [rule_set_group](RuleSet* rules, unsigned rule_set_index) {
      rule_set_group->AddRuleSet(rules);
    };
    ForEachUARulesForElement(element, &collector, func2);
  }

#if DCHECK_IS_ON()
  {
    // Verify that we get the same result as without the cache.
    RuleSetGroup ref(/*rule_set_group_index=*/0u);
    auto func2 = [&ref](RuleSet* rules, unsigned rule_set_index) {
      ref.AddRuleSet(rules);
    };
    ForEachUARulesForElement(element, &collector, func2);
    rule_set_group->AssertEqualTo(ref);
  }
#endif

  if (!rule_set_group->IsEmpty()) {
    collector.ClearMatchedRules();
    MatchRequest match_request(*rule_set_group, /*scope=*/nullptr);
    collector.CollectMatchingRules(match_request, /*part_names*/ nullptr);
    collector.SortAndTransferMatchedRules(
        CascadeOrigin::kUserAgent, /*is_vtt_embedded_style=*/false, tracker_);
  }

  if (IsInMediaUAShadow(element)) {
    RuleSet* rule_set =
        IsForcedColorsModeEnabled()
            ? CSSDefaultStyleSheets::Instance()
                  .DefaultForcedColorsMediaControlsStyle()
            : CSSDefaultStyleSheets::Instance().DefaultMediaControlsStyle();
    // Match media controls UA shadow rules in separate UA origin, as they
    // should override UA styles regardless of specificity.
    if (media_controls_cache_key_ != rule_set) {
      media_controls_cached_rule_set_group_ =
          RuleSetGroup(/*rule_set_group_index=*/0u);
      media_controls_cached_rule_set_group_.AddRuleSet(rule_set);
      media_controls_cache_key_ = rule_set;
    }
    MatchRequest match_request(media_controls_cached_rule_set_group_,
                               /*scope=*/nullptr);
    collector.ClearMatchedRules();
    collector.CollectMatchingRules(match_request,
                                   /*part_names*/ nullptr);
    collector.SortAndTransferMatchedRules(
        CascadeOrigin::kUserAgent, /*is_vtt_embedded_style=*/false, tracker_);
  }

  collector.SetMatchingUARules(false);
}

void StyleResolver::MatchPresentationalHints(StyleResolverState& state,
                                             ElementRuleCollector& collector) {
  Element& element = state.GetElement();
  if (element.IsStyledElement() && !state.IsForPseudoElement()) {
    collector.AddElementStyleProperties(
        element.PresentationAttributeStyle(),
        CascadeOrigin::kAuthorPresentationalHint);

    // Now we check additional mapped declarations.
    // Tables and table cells share an additional mapped rule that must be
    // applied after all attributes, since their mapped style depends on the
    // values of multiple attributes.
    collector.AddElementStyleProperties(
        element.AdditionalPresentationAttributeStyle(),
        CascadeOrigin::kAuthorPresentationalHint);

    if (auto* html_element = DynamicTo<HTMLElement>(element)) {
      if (html_element->HasDirectionAuto()) {
        collector.AddElementStyleProperties(
            html_element->CachedDirectionality() == TextDirection::kLtr
                ? LeftToRightDeclaration()
                : RightToLeftDeclaration(),
            CascadeOrigin::kAuthorPresentationalHint);
      }
    }
  }
}

DISABLE_CFI_PERF
void StyleResolver::MatchAllRules(StyleResolverState& state,
                                  ElementRuleCollector& collector,
                                  bool include_smil_properties) {
  Element& element = state.GetElement();
  MatchUARules(element, collector);
  MatchUserRules(collector);

  // Now check author rules, beginning first with presentational attributes
  // mapped from HTML.
  MatchPresentationalHints(state, collector);

  MatchAuthorRules(element, collector);

  if (element.IsStyledElement() && !state.IsForPseudoElement()) {
    collector.BeginAddingAuthorRulesForTreeScope(element.GetTreeScope());
    // Now check SMIL animation override style.
    auto* svg_element = DynamicTo<SVGElement>(element);
    if (include_smil_properties && svg_element) {
      // Animations cloned into the <use> shadow tree run on the instance
      // elements, so an instance uses its own SMIL properties rather than the
      // referenced element's. See
      // https://svgwg.org/svg2-draft/struct.html#UseAnimations.
      if (!RuntimeEnabledFeatures::SvgUseInstanceAnimationsEnabled()) {
        // Take SMIL properties from the referenced element. The animations are
        // not cloned into the <use> shadow tree, so the instance has none of
        // its own.
        if (SVGElement* corresponding = svg_element->CorrespondingElement()) {
          svg_element = corresponding;
        }
      }
      collector.AddElementStyleProperties(
          svg_element->AnimatedSMILStyleProperties(), CascadeOrigin::kAuthor,
          false /* isCacheable */);
    }
  }
}

const ComputedStyle& StyleResolver::StyleForViewport() {
  ComputedStyleBuilder builder = InitialStyleBuilderForElement();

  builder.SetZIndex(0);
  builder.SetForcesStackingContext(true);
  builder.SetDisplay(EDisplay::kBlock);
  builder.SetPosition(EPosition::kAbsolute);

  // Document::InheritHtmlAndBodyElementStyles will set the final overflow
  // style values, but they should initially be auto to avoid premature
  // scrollbar removal in PaintLayerScrollableArea::UpdateAfterStyleChange.
  builder.SetOverflowX(EOverflow::kAuto);
  builder.SetOverflowY(EOverflow::kAuto);

  GetDocument().GetStyleEngine().ApplyVisionDeficiencyStyle(builder);

  return *builder.TakeStyle();
}

static StyleBaseData* GetBaseData(const StyleResolverState& state) {
  Element* animating_element = state.GetAnimatingElement();
  if (!animating_element) {
    return nullptr;
  }
  auto* old_style = animating_element->GetComputedStyle();
  return old_style ? old_style->BaseData() : nullptr;
}

static const ComputedStyle* CachedAnimationBaseComputedStyle(
    StyleResolverState& state) {
  if (auto* base_data = GetBaseData(state)) {
    return base_data->GetBaseComputedStyle();
  }
  return nullptr;
}

static void IncrementResolvedStyleCounters(const StyleRequest& style_request,
                                           Document& document) {
  document.GetStyleEngine().IncStyleForElementCount();

  if (style_request.IsPseudoStyleRequest()) {
    INCREMENT_STYLE_STATS_COUNTER(document.GetStyleEngine(),
                                  pseudo_elements_styled, 1);
  } else {
    INCREMENT_STYLE_STATS_COUNTER(document.GetStyleEngine(), elements_styled,
                                  1);
  }
}

// This is the core of computing style for a given element, ie., first compute
// base style and then apply animation style. (Not all elements needing style
// recalc ever hit ResolveStyle(); e.g., the “independent inherited properties
// optimization” can cause it to be skipped.)
//
// Generally, when an element is marked for style recalc, we do not reuse any
// style from previous computations, but re-compute from scratch every time.
// However: If possible, we compute base style only once and cache it, and then
// just apply animation style on top of the cached base style. This is because
// it's a common situation that elements have an unchanging base and then some
// independent animation properties that change every frame and don't affect
// any other properties or elements. (The exceptions can be found in
// CanReuseBaseComputedStyle().) This is known as the “base computed style
// optimization”.
const ComputedStyle* StyleResolver::ResolveStyle(
    Element* element,
    const StyleRecalcContext& style_recalc_context,
    const StyleRequest& style_request) {
  if (!element) {
    DCHECK(style_request.IsPseudoStyleRequest());
    return nullptr;
  }

  DCHECK(GetDocument().GetFrame());
  DCHECK(GetDocument().GetSettings());

  // The StyleResolverState is where we actually end up accumulating the
  // computed style. It's just a convenient way of not having to send
  // a lot of input/output variables around between the different functions.
  //
  // For performance avoid stack initialization on this large object.
  STACK_UNINITIALIZED StyleResolverState state(
      GetDocument(), *element, &style_recalc_context, style_request);

  STACK_UNINITIALIZED StyleCascade cascade(state);

  // Compute the base style, or reuse an existing cached base style if
  // applicable (ie., only animation has changed). This is the bulk of the
  // style computation itself, also where the caching for the base
  // computed style optimization happens.
  ApplyBaseStyle(element, style_recalc_context, style_request, state, cascade);

  if (style_recalc_context.is_ensuring_style) {
    state.StyleBuilder().SetIsEnsuredInDisplayNone(true);
  }

  if (IsForPseudoElement(*element, style_request) &&
      state.HadNoMatchedProperties()) {
    DCHECK(!cascade.InlineStyleLost());
    return state.TakeStyle();
  }

  if (ApplyAnimatedStyle(state, cascade, style_recalc_context)) {
    INCREMENT_STYLE_STATS_COUNTER(GetDocument().GetStyleEngine(),
                                  styles_animated, 1);
    StyleAdjuster::AdjustComputedStyle(
        state, IsForPseudoElement(*element, style_request) ? nullptr : element);
    StyleAdjuster::RunUncacheableStyleAdjustment(
        state.StyleBuilder(), *element,
        IsForPseudoElement(*element, style_request) ? state.GetPseudoElement()
                                                    : element,
        state.GetStyledElement(), state.ParentStyle());
  }

  ApplyAnchorData(state);
  ApplyInertness(state);

  IncrementResolvedStyleCounters(style_request, GetDocument());
  if (InvalidationTracingFlag::IsEnabled()) [[unlikely]] {
    Element* styled_element = state.GetStyledElement();
    if (styled_element == nullptr) {
      styled_element = element;
    }
    DEVTOOLS_TIMELINE_TRACE_EVENT_INSTANT_WITH_CATEGORIES(
        TRACE_DISABLED_BY_DEFAULT("devtools.timeline.invalidationTracking"),
        "StyleResolver::ResolveStyle",
        inspector_style_resolver_resolve_style_event::Data, styled_element,
        style_request.pseudo_id);
  }

  if (!IsForPseudoElement(*element, style_request)) {
    if (IsA<HTMLBodyElement>(*element)) {
      GetDocument().GetTextLinkColors().SetTextColor(
          state.StyleBuilder().GetCurrentColor());
    }

    if (IsA<MathMLElement>(element)) {
      ApplyMathMLCustomStyleProperties(element, state);
    }
  } else if (IsHighlightPseudoElement(style_request.pseudo_id)) {
    if (element->GetComputedStyle() &&
        element->GetComputedStyle()->TextShadow() !=
            state.StyleBuilder().TextShadow()) {
      // This counts the usage of text-shadow in CSS highlight pseudos.
      UseCounter::Count(GetDocument(),
                        WebFeature::kTextShadowInHighlightPseudo);
      if (state.StyleBuilder().TextShadow()) {
        // This counts the cases in which text-shadow is not "none" in CSS
        // highlight pseudos, as the most common use case is using it to disable
        // text-shadow, and that won't be need once some painting issues related
        // to highlight pseudos are fixed.
        UseCounter::Count(GetDocument(),
                          WebFeature::kTextShadowNotNoneInHighlightPseudo);
      }
    }
  }

  if (state.CanTriggerAnimations()) {
    if (Element* animating_element = state.GetAnimatingElement()) {
      SetAnimationUpdateIfNeeded(style_recalc_context, state,
                                 *animating_element);
    }
  }

  state.LoadPendingResources();

  PropagateStyleBuilderFlags(state);

  if (state.HasAffectedByHoverAncestor() ||
      !cascade.GetMatchResult().MayPrecomputeHover()) {
    return state.TakeStyle();
  }

  CHECK(RuntimeEnabledFeatures::CompositeHoverStyleEnabled());

  const ComputedStyle* style = state.CloneStyle();
  cascade.ApplyPrecomputedHover();
  if (ValidPrecomputedHoverDiff(state.StyleBuilder(), *style)) {
    PropagateStyleBuilderFlags(state);
    style->AddCachedPseudoElementStyle(state.TakeStyle(),
                                       kPseudoIdPrecomputedHover, g_null_atom);
    // The element is known here, but not when the applied text decorations
    // are built.
    style->CachePrecomputedHoverTextDecoration(*element);
  }
  return style;
}

bool StyleResolver::ValidPrecomputedHoverDiff(
    const ComputedStyleBuilder& builder,
    const ComputedStyle& style) {
  // The assumption below is that we are only able to change color or visibility
  // on/off for text-decorations on the compositor.
  TextDecorationLine hover_line = builder.GetTextDecorationLine();
  TextDecorationLine line = style.GetTextDecorationLine();
  if (!ComputedStyle::IsVisibleTextDecoration(hover_line,
                                              builder.TextDecorationColor()) ||
      !ComputedStyle::IsVisibleTextDecoration(line,
                                              style.TextDecorationColor())) {
    return true;
  }
  // At this point, we know the text-decoration will render both when hovered
  // and not.
  return hover_line == line &&
         builder.TextDecorationStyle() == style.TextDecorationStyle() &&
         builder.GetTextDecorationThickness() ==
             style.GetTextDecorationThickness();
}

void StyleResolver::PropagateStyleBuilderFlags(
    const StyleResolverState& state) {
  GetDocument().AddViewportUnitFlags(state.StyleBuilder().ViewportUnitFlags());

  if (state.StyleBuilder().HasRootRelativeUnits()) {
    GetDocument().GetStyleEngine().SetUsesRootRelativeUnits(true);
  }

  if (state.StyleBuilder().HasGlyphRelativeUnits()) {
    GetDocument().GetStyleEngine().SetUsesGlyphRelativeUnits(true);
    UseCounter::Count(GetDocument(), WebFeature::kHasGlyphRelativeUnits);
  }

  if (state.StyleBuilder().HasLineHeightRelativeUnits()) {
    GetDocument().GetStyleEngine().SetUsesLineHeightUnits(true);
  }

  if (state.StyleBuilder().HasSiblingFunctions()) {
    Element& tree_counting_element =
        state.GetUltimateOriginatingElementOrSelf();
    if (ContainerNode* parent =
            tree_counting_element.ParentElementOrDocumentFragment()) {
      parent->SetChildrenAffectedByForwardPositionalRules();
      parent->SetChildrenAffectedByBackwardPositionalRules();
      GetDocument().GetStyleEngine().SetUsesTreeCountingFunctions();
    }
  }
}

const ComputedStyle& StyleResolver::ResolveBaseStyle(
    Element& element,
    const ComputedStyle* parent_base_style,
    const ComputedStyle* layout_parent_base_style,
    const StyleRecalcContext& style_recalc_context) {
  StyleRequest style_request;
  style_request.parent_override = parent_base_style;
  style_request.layout_parent_override = layout_parent_base_style;
  StyleResolverState state(GetDocument(), element, &style_recalc_context,
                           style_request);
  STACK_UNINITIALIZED StyleCascade cascade(state);
  ApplyBaseStyleNoCache(&element, style_recalc_context, style_request, state,
                        cascade);
  return *state.TakeStyle();
}

static PseudoId FindStyleType(const Element& element,
                              const StyleRequest& style_request) {
  if (element.IsPseudoElement()) {
    return element.GetPseudoIdForStyling();
  } else {
    return style_request.pseudo_id;
  }
}

void StyleResolver::InitStyle(Element& element,
                              const StyleRequest& style_request,
                              const ComputedStyle& source_for_noninherited,
                              const ComputedStyle* parent_style,
                              const ComputedStyle* originating_element_style,
                              StyleResolverState& state) {
  if (state.IsForHighlight()) {
    // When resolving highlight styles, the spec requires that we default
    // all properties (whether or not defined as inherited) to parent values.
    //
    // NOTE: If we don't have any matched properties, and none of the
    // Set*() calls below do anything, then we could in theory just reuse
    // the ComputedStyle wholesale instead of cloning its top level.
    // (The groups are reused in any case.) This probably isn't worth it,
    // since the most common case if so is that there are no matching rules
    // either (not even those that are empty), in which case we skip
    // resolution entirely.
    state.CreateNewClonedStyle(*parent_style);
    state.StyleBuilder().CopyHighlightPropertiesFrom(
        *originating_element_style);
  } else {
    state.CreateNewStyle(source_for_noninherited, *parent_style,
                         (!IsForPseudoElement(element, style_request) &&
                          IsAtShadowBoundary(&element))
                             ? ComputedStyleBuilder::kAtShadowBoundary
                             : ComputedStyleBuilder::kNotAtShadowBoundary);
  }
  state.StyleBuilder().SetStyleType(FindStyleType(element, style_request));

  if (!style_request.IsPseudoStyleRequest() && element.IsLink()) {
    state.StyleBuilder().SetIsLink(true);
  }
}

void StyleResolver::ApplyMathMLCustomStyleProperties(
    Element* element,
    StyleResolverState& state) {
  DCHECK(IsA<MathMLElement>(element));
  ComputedStyleBuilder& builder = state.StyleBuilder();
  if (auto* space = DynamicTo<MathMLSpaceElement>(*element)) {
    space->AddMathBaselineIfNeeded(builder, state.CssToLengthConversionData());
  } else if (auto* padded = DynamicTo<MathMLPaddedElement>(*element)) {
    padded->AddMathBaselineIfNeeded(builder, state.CssToLengthConversionData());
    padded->AddMathPaddedDepthIfNeeded(builder,
                                       state.CssToLengthConversionData());
    padded->AddMathPaddedLSpaceIfNeeded(builder,
                                        state.CssToLengthConversionData());
    padded->AddMathPaddedVOffsetIfNeeded(builder,
                                         state.CssToLengthConversionData());
  } else if (auto* fraction = DynamicTo<MathMLFractionElement>(*element)) {
    fraction->AddMathFractionBarThicknessIfNeeded(
        builder, state.CssToLengthConversionData());
  } else if (auto* operator_element =
                 DynamicTo<MathMLOperatorElement>(*element)) {
    operator_element->AddMathLSpaceIfNeeded(builder,
                                            state.CssToLengthConversionData());
    operator_element->AddMathRSpaceIfNeeded(builder,
                                            state.CssToLengthConversionData());
    operator_element->AddMathMinSizeIfNeeded(builder,
                                             state.CssToLengthConversionData());
    operator_element->AddMathMaxSizeIfNeeded(builder,
                                             state.CssToLengthConversionData());
  }
}

// Incremental style
// Clones the previous ComputedStyle instead of matching stylesheet rules, then
// applies the element's declarations in cascade order:
//
//   1. SVG presentation attributes with SupportsIncrementalStyle(), when
//      SvgIncrementalStyle is enabled (kAuthorPresentationalHint).
//   2. The whole inline style (style="").
//
// All eligible declarations are applied, not just changed ones, so both sets
// can change before one recalc while preserving their cascade order.
//
// Stylesheet contributions remain in the clone. Animation state or base-style
// animation data blocks incremental style. Incremental application bypasses
// StyleCascade, so variable substitution, revert handling and anchor resolution
// block reuse. StyleAdjuster runs again, requiring idempotent declarations. SVG
// position and display are normalized before dependent adjustment decisions.
// Styles with appearance still block reuse because theme adjustment runs
// afterward.
//
// A presentation attribute declaration may safely lose to inline style, which
// is applied last. If inline style ultimately wins, a loss to a stylesheet
// declaration could also be safe, but we conservatively block reuse even then.
// CascadeMap's InlineStyleLost() and PresentationAttributeStyleLost()
// record losses that may make incremental reuse unsafe. These losses set
// HasIncrementalStyleBlocker(), forcing a full cascade.
//
// Examples (assuming an otherwise eligible element):
//   <rect x="10" style="opacity: 0.5">
//     Changing x, opacity, or both stays incremental.
//
//   <rect x="10" style="x: 20px">
//     Changing the x attribute stays incremental: inline x is applied last
//     and still wins with 20px.
//
//   <style>rect { x: 30px }</style> <rect x="10">
//     Changing x requires a full recalc: applying the hint would overwrite
//     the winning author rule (30px), which is not applied incrementally.
//
//   <style>rect { x: 30px }</style> <rect x="10" style="x: 40px">
//     Changing the x attribute still requires a full recalc: loss tracking
//     records the hint's loss to the author rule even though inline x wins
//     with 40px. Reuse is conservatively blocked.
//
// See SVGIncrementalStyleTest for related coverage.

bool CanReapplyPropertySet(const CSSPropertyValueSet* property_set,
                           bool incremental_properties_only,
                           bool is_svg) {
  if (!property_set) {
    return true;
  }
  for (const CSSPropertyValue& property : property_set->Properties()) {
    const CSSProperty& css_property = CSSProperty::Get(property.PropertyID());
    // If a script mutated inline style properties that are not idempotent,
    // we would not normally even reach this path (we wouldn't get a changed
    // signal saying "inline incremental style modified", just "style
    // modified"). However, we could have such properties set on inline style
    // before this calculation, and their continued existence blocks us from
    // reusing the style (because e.g. the StyleAdjuster is not necessarily
    // idempotent in such cases).
    // This also applies to presentation-attribute values retained in the clone:
    // adjustment reruns even for properties that are not reapplied.
    if (!css_property.IsIdempotent()) {
      return false;
    }

    // Loss tracking cannot detect cross-property suppression handled by
    // StyleCascade::ApplyWideOverlapping(). baseline-source participates in
    // that suppression without being marked kOverlapping.
    if (is_svg && ((css_property.GetFlags() & CSSProperty::kOverlapping) ||
                   property.PropertyID() == CSSPropertyID::kBaselineSource)) {
      return false;
    }

    // All properties in a style attribute are reapplied, regardless of whether
    // they support incremental styling. Only presentation-attribute values for
    // supported properties are reapplied; the others remain in the cloned style
    // and do not need the value-resolution checks below.
    if (incremental_properties_only &&
        !css_property.SupportsIncrementalStyle()) {
      continue;
    }

    // Variables and reverts are resolved in StyleCascade, which we don't run
    // in this path; thus, we cannot support them.
    if (property.Value().IsUnparsedDeclaration() ||
        property.Value().IsPendingSubstitutionValue() ||
        property.Value().IsCascadeDependentKeyword()) {
      return false;
    }
    // Even though they are not substitution functions (and therefore not
    // covered by the unparsed/pending-substitution value check above),
    // anchor() and anchor-size() functions can still become IACVT,
    // which must be handled by the StyleCascade.
    if (auto* math_function = DynamicTo<CSSMathFunctionValue>(property.Value());
        math_function && math_function->HasAnchorFunctions()) {
      return false;
    }
  }
  return true;
}

bool CanApplyStyleIncrementally(Element* element,
                                const StyleResolverState& state,
                                const StyleRequest& style_request) {
  // If non-independent properties are modified, we need to do a full
  // recomputation; otherwise, the properties we're setting could affect
  // the interpretation of other properties (e.g. if a script is setting
  // el.style.fontSize = "24px", that could affect the interpretation
  // of "border-width: 0.2em", but our incremental style recalculation
  // won't update border width).
  //
  // This also covers the case where the inline style got new or removed
  // existing property declarations. We cannot say easily how that would
  // affect the cascade, so we do a full recalculation in that case.
  if (element->GetStyleChangeType() != kIndependentStyleChange) {
    return false;
  }

  // We must, obviously, have an existing style to do incremental calculation.
  if (!element->GetComputedStyle()) {
    return false;
  }

  // Pseudo-elements can't have inline styles. We also don't have the old
  // style in this situation (|element| is the originating element in in
  // this case, so using that style would be wrong).
  if (IsForPseudoElement(*element, style_request)) {
    return false;
  }

  // Links have special handling of visited/not-visited colors (they are
  // represented using special -internal-* properties), which happens
  // during expansion of the CSS cascade. Since incremental style doesn't
  // replicate this behavior, we don't try to compute incremental style
  // for anything that is a link or inside a link.
  if (element->GetComputedStyle()->InsideLink() !=
      EInsideLink::kNotInsideLink) {
    return false;
  }

  // If a declaration applied incrementally lost the cascade in the existing
  // style (e.g. inline style lost to an !important stylesheet declaration),
  // applying it directly could overwrite the winning value. Use a full recalc
  // when cascade-loss tracking marks the style as unsafe to reuse.
  if (element->GetComputedStyle()->HasIncrementalStyleBlocker()) {
    return false;
  }

  auto* svg_element = DynamicTo<SVGElement>(element);
  if (svg_element && !RuntimeEnabledFeatures::SvgIncrementalStyleEnabled()) {
    return false;
  }

  // Custom style callbacks can do style adjustment after style resolution.
  // SVGElement's callback only invalidates its cached SMIL base style.
  if (element->HasCustomStyleCallbacks() && !svg_element) {
    return false;
  }

  // We don't bother with the root element; it's a special case.
  if (!state.ParentStyle()) {
    return false;
  }

  // We don't currently support combining incremental style and the
  // base computed style animation; we'd have to apply the incremental
  // style onto the base as opposed to the computed style itself,
  // and we don't support that. It should be rare to animate elements
  // _both_ with animations and mutating inline style anyway.
  //
  // Elements that merely declare animations or transitions (without any
  // running) do not get a BaseData (see ApplyAnimatedStyle()), but the
  // incremental change may still start a transition, which needs a populated
  // StyleCascade. Hence the explicit Animations()/Transitions() checks.
  if (GetElementAnimations(state) || element->GetComputedStyle()->BaseData() ||
      element->GetComputedStyle()->Animations() ||
      CanStartTransitions(element->GetComputedStyle()->Transitions())) {
    return false;
  }

  // ComputedStyles produced by OOF-interleaving (StyleEngine::
  // UpdateStyleAndLayoutTreeForOutOfFlow) have this flag set. We can not apply
  // the style incrementally on top of this, because ComputedStyles produced by
  // normal style recalcs should not have this flag.
  if (element->GetComputedStyle()->HasAnchorEvaluator()) {
    return false;
  }

  if (svg_element) {
    // Theme adjustment still runs after decoration propagation and can
    // override SVG display even when the effective appearance is none.
    if (StyleAdjuster::MayAdjustStyleForTheme(*element->GetComputedStyle())) {
      return false;
    }
    // Attribute invalidation does not upgrade an already pending independent
    // change for attr() dependencies. Recompute those values through the
    // cascade.
    if (element->GetComputedStyle()->HasAttrFunction() ||
        element->PseudoElementStylesDependOnAttr()) {
      return false;
    }
    // SMIL override values need the full cascade. Otherwise, presentation-
    // attribute values must be safe to retain or reapply without that cascade.
    if (svg_element->HasSMILAnimations() ||
        !CanReapplyPropertySet(element->PresentationAttributeStyle(),
                               /*incremental_properties_only=*/true,
                               /*is_svg=*/true)) {
      return false;
    }
  }

  // Forced backgrounds depend on the text color. Reapply the cascade to
  // restore the UA background when a system text color may be replaced.
  // In forced colors mode, background colors may depend on the text color,
  // so if we are in that mode, the style defined text color was a system color,
  // and the new inline/presentation style includes a color property, we
  // conservatively return false to force a full style recomputation. If the old
  // color style was removed, that was handled above by the
  // kIndependentStyleChange check. If the old color style was not a system
  // color but the new one is, that will be handled by
  // StyleAdjuster::AdjustComputedStyle().
  //
  // If this is ever found to be too impactful on performance, it could be
  // further limited to only cases where the color property actually changed,
  // but that would require additional complexity that is not currently expected
  // to be needed.
  if (element->GetComputedStyle()->InForcedColorsMode() &&
      element->GetComputedStyle()->ForcedColorAdjust() ==
          EForcedColorAdjust::kAuto &&
      ColorPropertyFunctions::GetUnvisitedColor(GetCSSPropertyColor(),
                                                *element->GetComputedStyle())
          .value()
          .IsSystemColor()) {
    const CSSPropertyValueSet* inline_style = element->InlineStyle();
    const CSSPropertyValueSet* presentation_style =
        svg_element ? element->PresentationAttributeStyle() : nullptr;
    if ((inline_style && inline_style->HasProperty(CSSPropertyID::kColor)) ||
        (presentation_style &&
         presentation_style->HasProperty(CSSPropertyID::kColor))) {
      return false;
    }
  }

  return CanReapplyPropertySet(element->InlineStyle(),
                               /*incremental_properties_only=*/false,
                               /*is_svg=*/svg_element != nullptr);
}

// This is the core of computing base style for a given element, ie., the style
// that does not depend on animations. For our purposes, style consists of three
// parts:
//
//  A. Properties inherited from the parent (parent style).
//  B. Properties that come from the defaults (initial style).
//  C. Properties from CSS rules that apply from this element
//     (matched properties).
//
// The typical flow (barring special rules for pseudo-elements and similar) is:
//
//   1. Collect all CSS rules that apply to this element
//      (MatchAllRules(), into ElementRuleCollector).
//   2. Figure out where we should get parent style (A) from, and where we
//      should get initial style (B) from; typically the parent element and
//      the global initial style, respectively.
//   3. Construct a new ComputedStyle, merging the two sources (InitStyle()).
//   4. Apply all the found properties (C) in the correct order
//      (ApplyPropertiesFromCascade(), using StyleCascade).
//
// However, the MatchedPropertiesCache can often give us A+B with the correct
// parts of C pre-applied (an MPC hit). Thus, after step 1, we look up the
// set of properties we've collected in the MPC, and if we have an MPC hit,
// we use it for both A and B in step 2, and stop after step 3. (This is the
// reason why step 1 needs to be first.) The MPC thus allows us to skip step 4,
// but equally important, it allows us to reuse subgroups of ComputedStyle
// so that we use less RAM.
//
// The base style is cached by the caller if possible (see ResolveStyle() on
// the “base computed style optimization”).
void StyleResolver::ApplyBaseStyleNoCache(
    Element* element,
    const StyleRecalcContext& style_recalc_context,
    const StyleRequest& style_request,
    StyleResolverState& state,
    StyleCascade& cascade) {
  // For some very special elements (e.g. <video>): Ensure internal UA style
  // rules that are relevant for the element exist in the stylesheet.
  GetDocument().GetStyleEngine().EnsureUAStyleForElement(*element);

  if (!style_request.IsPseudoStyleRequest()) {
    if (IsForcedColorsModeEnabled()) {
      cascade.MutableMatchResult().AddMatchedProperties(
          ForcedColorsUserAgentDeclarations(),
          /*mixin_parameter_bindings=*/nullptr,
          {.origin = CascadeOrigin::kUserAgent});
    }

    if (RuntimeEnabledFeatures::OverlayPropertyEnabled() &&
        !RuntimeEnabledFeatures::OverlayGlobalRuleRemovalEnabled()) {
      // UA rule: * { overlay: none !important }
      // Implemented here because DCHECKs ensures we don't add universal rules
      // to the UA sheets. Note that this is a universal rule in any namespace.
      // Adding this to the html.css would only do the override in the HTML
      // namespace since the sheet has a default namespace.
      cascade.MutableMatchResult().AddMatchedProperties(
          UniversalOverlayUserAgentDeclaration(),
          /*mixin_parameter_bindings=*/nullptr,
          {.origin = CascadeOrigin::kUserAgent});
    }

    // This adds a CSSInitialColorValue to the cascade for the document
    // element. The CSSInitialColorValue will resolve to a color-scheme
    // sensitive color in Color::ApplyValue. It is added at the start of the
    // MatchResult such that subsequent declarations (even from the UA sheet)
    // get a higher priority.
    //
    // TODO(crbug.com/1046753): Remove this when canvastext is supported.
    if (element == state.GetDocument().documentElement()) {
      cascade.MutableMatchResult().AddMatchedProperties(
          DocumentElementUserAgentDeclarations(),
          /*mixin_parameter_bindings=*/nullptr,
          {.origin = CascadeOrigin::kUserAgent});
    }
  }

  if (!state.ParentStyle()) {
    // We have no parent so use the initial style as the parent. Note that we
    // need to do this before ElementRuleCollector (which evaluates
    // state.InsideLink()) and MPC lookup, so that the parent comparison (to
    // determine if we have a hit on inherited properties) is correctly
    // determined.
    state.SetParentStyle(InitialStyleForElement());
    state.SetLayoutParentStyle(state.ParentStyle());

    if (!IsForPseudoElement(*element, style_request) &&
        *element != GetDocument().documentElement()) {
      // Strictly, we should only allow the root element to inherit from
      // initial styles, but we allow getComputedStyle() for connected
      // elements outside the flat tree rooted at an unassigned shadow host
      // child or a slot fallback element.
      DCHECK((IsShadowHost(element->parentNode()) ||
              IsA<HTMLSlotElement>(element->parentNode())) &&
             !LayoutTreeBuilderTraversal::ParentElement(*element));
    }
  }

  // For performance avoid stack initialization on this large object.
  STACK_UNINITIALIZED ElementRuleCollector collector(
      state.ElementContext(), style_recalc_context, selector_filter_,
      cascade.MutableMatchResult(), state.InsideLink());

  if (element->IsPseudoElement()) {
    GetDocument().GetStyleEngine().EnsureUAStyleForPseudoElement(
        element->GetPseudoIdForStyling());
  } else if (style_request.IsPseudoStyleRequest()) {
    collector.SetPseudoElementStyleRequest(style_request);
    GetDocument().GetStyleEngine().EnsureUAStyleForPseudoElement(
        style_request.pseudo_id);
  }

  if (style_request.rules_to_include == StyleRequest::kUAOnly) {
    MatchUARules(*element, collector);
  } else {
    MatchAllRules(
        state, collector,
        style_request.matching_behavior != kMatchAllRulesExcludingSMIL);
  }

  const MatchResult& match_result = cascade.GetMatchResult();

  if (IsForPseudoElement(*element, style_request)) {
    if (!match_result.HasMatchedProperties()) {
      state.SetHadNoMatchedProperties();
    }
  }

  StyleAdjuster::ElementTypeForCache element_type_for_cache;
  CacheSuccess cache_success = ApplyMatchedCache(
      state, style_request, match_result, element_type_for_cache);
  ComputedStyleBuilder& builder = state.StyleBuilder();

  Element* element_if_not_pseudo =
      IsForPseudoElement(*element, style_request) ? nullptr : element;
  if (cache_success.IsHit()) {
    if (!cache_success.IsStyleAdjusted()) {
      StyleAdjuster::AdjustComputedStyle(state, element_if_not_pseudo);
    }
  } else {
    ApplyPropertiesFromCascade(state, cascade);

    // Cache whether our original display is inline. (This needs to be done
    // after the properties have been applied, and before the StyleAdjuster
    // modifies Display(). On a cache hit, we'll just copy this value
    // from the cached element.)
    builder.SetIsOriginalDisplayInlineType(
        ComputedStyle::IsDisplayInlineType(builder.Display()));

    if (element_type_for_cache.CacheEntryIsStyleAdjusted()) {
      StyleAdjuster::AdjustComputedStyle(state, element_if_not_pseudo);
      MaybeAddToMatchedPropertiesCache(state, cache_success.key,
                                       element_type_for_cache);
    } else {
      MaybeAddToMatchedPropertiesCache(state, cache_success.key,
                                       /*element_type=*/{});
      StyleAdjuster::AdjustComputedStyle(state, element_if_not_pseudo);
    }
  }

  StyleAdjuster::RunUncacheableStyleAdjustment(
      builder, *element,
      state.IsForPseudoElement() ? state.GetPseudoElement() : element,
      state.GetStyledElement(), state.ParentStyle());

  // Everything below here depends on the MatchResult flags
  // (e.g., what selectors were used to find the matched properties),
  // not the matched properties themselves. Thus, we should not cache them
  // in the MPC, which is primarily keyed by which properties matched.

  // TODO(crbug.com/1024156): do this for CustomHighlightNames too, so we
  // can remove the cache-busting for ::highlight() in IsStyleCacheable
  builder.SetHasNonUniversalHighlightPseudoStyles(
      match_result.HasNonUniversalHighlightPseudoStyles());
  builder.SetHasNonUaHighlightPseudoStyles(
      match_result.HasNonUaHighlightPseudoStyles());
  builder.SetHasCustomHighlightUniversalSelector(
      match_result.HasCustomHighlightUniversalSelector());
  builder.SetHighlightsDependOnSizeContainerQueries(
      match_result.HighlightsDependOnSizeContainerQueries());

  if (match_result.HasFlag(MatchFlag::kAffectedByDrag)) {
    builder.SetAffectedByDrag(true);
  }
  if (match_result.HasFlag(MatchFlag::kAffectedByFocusWithin)) {
    builder.SetAffectedByFocusWithin(true);
  }
  if (match_result.HasFlag(MatchFlag::kAffectedByHover)) {
    builder.SetAffectedByHover(true);
  }
  if (match_result.HasFlag(MatchFlag::kAffectedByNonSubjectHoverSelector)) {
    builder.SetAffectedByNonSubjectHoverSelector(true);
  }
  if (match_result.HasFlag(MatchFlag::kAffectedByActive)) {
    builder.SetAffectedByActive(true);
  }
  if (match_result.HasFlag(MatchFlag::kAffectedByStartingStyle)) {
    builder.SetIsStartingStyle(true);
  }
  if (match_result.DependsOnSizeContainerQueries()) {
    builder.SetDependsOnSizeContainerQueries(true);
  }
  if (match_result.DependsOnStyleContainerQueries()) {
    builder.SetDependsOnStyleContainerQueries(true);
  }
  if (match_result.DependsOnScrollStateContainerQueries()) {
    builder.SetDependsOnScrollStateContainerQueries(true);
  }
  if (match_result.DependsOnAnchoredContainerQueries()) {
    builder.SetDependsOnAnchoredContainerQueries(true);
  }
  if (match_result.FirstLineDependsOnSizeContainerQueries()) {
    builder.SetFirstLineDependsOnSizeContainerQueries(true);
  }
  if (match_result.DependsOnStaticViewportUnits()) {
    builder.SetHasStaticViewportUnits();
  }
  if (match_result.DependsOnDynamicViewportUnits()) {
    builder.SetHasDynamicViewportUnits();
  }
  if (match_result.DependsOnRootUnitContainerQueries()) {
    builder.SetHasRootRelativeUnits(true);
  }
  if (match_result.ConditionallyAffectsAnimations()) {
    state.SetConditionallyAffectsAnimations();
  }
  if (!match_result.CustomHighlightNames().empty()) {
    builder.SetCustomHighlightNames(match_result.CustomHighlightNames());
  }
  builder.SetPseudoElementStyles(match_result.PseudoElementStyles().Bits());

  // Now we're done with all operations that may overwrite InsideLink,
  // so we can set it once and for all.
  builder.SetInsideLink(state.InsideLink());

  // Finally, some random stuff not related to neither MatchResult nor
  // the matched properties.

  ApplyCallbackSelectors(state);
  if (element->IsLink() && (element->HasTagName(html_names::kATag) ||
                            element->HasTagName(html_names::kAreaTag))) {
    ApplyDocumentRulesSelectors(state, To<ContainerNode>(&element->TreeRoot()));
  }

  ApplyAnchorData(state);
}

// In the normal case, just a forwarder to ApplyBaseStyleNoCache(); see that
// function for the meat of the computation. However, this is where the
// “computed base style optimization” is applied if possible, and also
// incremental style updates:
//
// If we have an existing computed style and the only changes are eligible
// independent mutations (see CanApplyStyleIncrementally()), we can clone the
// previous style and apply the element's style values on top of it. This skips
// matching stylesheet rules and computing the full cascade, which can be a
// significant win when animating elements via inline style from JavaScript.
void StyleResolver::ApplyBaseStyle(
    Element* element,
    const StyleRecalcContext& style_recalc_context,
    const StyleRequest& style_request,
    StyleResolverState& state,
    StyleCascade& cascade) {
  DCHECK(style_request.pseudo_id != kPseudoIdFirstLineInherited);

  if (state.CanTriggerAnimations() && CanReuseBaseComputedStyle(state)) {
    const ComputedStyle* animation_base_computed_style =
        CachedAnimationBaseComputedStyle(state);
    DCHECK(animation_base_computed_style);
#if DCHECK_IS_ON()
    // The invariant in the base computed style optimization is that as long as
    // |IsAnimationStyleChange| is true, the computed style that would be
    // generated by the style resolver is equivalent to the one we hold
    // internally. To ensure this, we always compute a new style here
    // disregarding the fact that we have a base computed style when DCHECKs are
    // enabled, and call ComputeBaseComputedStyleDiff() to check that the
    // optimization was sound.
    ApplyBaseStyleNoCache(element, style_recalc_context, style_request, state,
                          cascade);
    const ComputedStyle* style_snapshot = state.StyleBuilder().CloneStyle();
    DCHECK_EQ(g_null_atom, ComputeBaseComputedStyleDiff(
                               animation_base_computed_style, *style_snapshot));
#endif

    state.CreateNewClonedStyle(*animation_base_computed_style);
    state.StyleBuilder().SetBaseData(GetBaseData(state));
    if (element->IsPseudoElement()) {
      state.StyleBuilder().SetStyleType(element->GetPseudoIdForStyling());
    } else {
      state.StyleBuilder().SetStyleType(style_request.pseudo_id);
    }
    if (!state.ParentStyle()) {
      state.SetParentStyle(InitialStyleForElement());
      state.SetLayoutParentStyle(state.ParentStyle());
    }
    MaybeResetCascade(cascade);
    INCREMENT_STYLE_STATS_COUNTER(GetDocument().GetStyleEngine(),
                                  base_styles_used, 1);
    return;
  }

  if (style_recalc_context.can_use_incremental_style &&
      CanApplyStyleIncrementally(element, state, style_request)) {
    // Reuse the previous style and apply the whole inline style, not just the
    // changed properties: invalidation does not track individual declarations.
    // This optimization is also known as MISU (More Incremental Style Updates).
    state.CreateNewClonedStyle(*element->GetComputedStyle());

    // This is always false when creating a new style, but is not reset
    // when copying the style, so it needs to happen here. After us,
    // Element::StyleForLayoutObject() will call AdjustElementStyle(),
    // which sets it to true if applicable.
    state.StyleBuilder().ResetSkipsContents();

    CSSProperty::Flags author_flags = 0;

    bool applied_svg_presentation_attribute_style = false;
    if (IsA<SVGElement>(*element)) {
      const CSSPropertyValueSet* presentation_style =
          element->PresentationAttributeStyle();
      if (presentation_style) {
        for (const CSSPropertyValue& property :
             presentation_style->Properties()) {
          if (!CSSProperty::Get(property.PropertyID())
                   .SupportsIncrementalStyle()) {
            continue;
          }
          // Match the full cascade's document scope for presentation hints,
          // unlike inline style, which uses the element's tree scope.
          StyleBuilder::ApplyProperty(
              property.Name(), state,
              property.Value().EnsureScopedValue(&element->GetDocument()));
          applied_svg_presentation_attribute_style = true;
        }
      }
    }

    const CSSPropertyValueSet* inline_style = element->InlineStyle();
    if (inline_style) {
      for (const CSSPropertyValue& property : inline_style->Properties()) {
        StyleBuilder::ApplyProperty(
            property.Name(), state,
            property.Value().EnsureScopedValue(&element->GetTreeScope()));
        author_flags |= CSSProperty::Get(property.PropertyID()).GetFlags();
      }
    }

    // If certain properties went from an unset special value
    // (such as “revert”) to a value, then the author flags could
    // have changed and we need to make sure we set the ComputedStyle
    // flags (HasAuthorBackground etc.) here.
    //
    // We can never go the other way (from a set value to unset value)
    // because we disable this path if the new value is “revert” or similar.
    // Thus, we do not need to reset the author flags; they can only go
    // from unset to set or from set to set.
    state.SetComputedStyleFlagsFromAuthorFlags(author_flags);
    if (applied_svg_presentation_attribute_style) {
      INCREMENT_STYLE_STATS_COUNTER(GetDocument().GetStyleEngine(),
                                    svg_presentation_attribute_styles_used, 1);
    }

    // Sets flags related to length unit conversions which may have taken
    // place during StyleBuilder::ApplyProperty.
    ApplyLengthConversionFlags(state);

    StyleAdjuster::AdjustComputedStyle(
        state, IsForPseudoElement(*element, style_request) ? nullptr : element);
    StyleAdjuster::RunUncacheableStyleAdjustment(
        state.StyleBuilder(), *element,
        IsForPseudoElement(*element, style_request) ? state.GetPseudoElement()
                                                    : element,
        state.GetStyledElement(), state.ParentStyle());

    // Normally done by StyleResolver::MaybeAddToMatchedPropertiesCache(),
    // when applying the cascade. Note that this is probably redundant
    // (we'll be loading pending resources later), but not doing so would
    // currently create diffs below.
    state.LoadPendingResources();

    ApplyAnchorData(state);

#if DCHECK_IS_ON()
    // Verify that we got the right answer.
    const ComputedStyle* incremental_style = state.TakeStyle();
    ApplyBaseStyleNoCache(element, style_recalc_context, style_request, state,
                          cascade);

    // Having false positives here is OK (and can happen if an inline style
    // element used to be “inherit” but no longer is); it is only used to see
    // whether parent elements need to propagate inherited properties down to
    // children or not. We'd be doing too much work in such cases, but still
    // maintain correctness.
    if (incremental_style->HasExplicitInheritance()) {
      state.StyleBuilder().SetHasExplicitInheritance(true);
    }

    // Similarly, if a style went from using viewport units to not,
    // the flags can stick around in the incremental version. This can cause
    // invalidations when none are needed, but is otherwise harmless.
    state.StyleBuilder().SetViewportUnitFlags(
        state.StyleBuilder().ViewportUnitFlags() |
        incremental_style->ViewportUnitFlags());

    const ComputedStyle* style_snapshot = state.StyleBuilder().CloneStyle();
    DCHECK_EQ(g_null_atom,
              ComputeBaseComputedStyleDiff(incremental_style, *style_snapshot));
    // The incremental style must not contain BaseData, otherwise we'd risk
    // creating an infinite chain of BaseData/ComputedStyle in
    // ApplyAnimatedStyle.
    DCHECK(!incremental_style->BaseData());
#endif
    return;
  }

  // None of the caches applied, so we need a full recalculation.
  ApplyBaseStyleNoCache(element, style_recalc_context, style_request, state,
                        cascade);
}

CompositorKeyframeValue* StyleResolver::CreateCompositorKeyframeValueSnapshot(
    Element& element,
    const ComputedStyle& base_style,
    const ComputedStyle* parent_style,
    const PropertyHandle& property,
    const CSSValue* value,
    double offset) {
  // TODO(alancutter): Avoid creating a StyleResolverState just to apply a
  // single value on a ComputedStyle.
  StyleResolverState state(element.GetDocument(), element,
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(parent_style));
  state.CreateNewClonedStyle(base_style);
  if (value) {
    STACK_UNINITIALIZED StyleCascade cascade(state);
    auto* set =
        MakeGarbageCollected<MutableCSSPropertyValueSet>(state.GetParserMode());
    set->SetProperty(property.GetCSSPropertyName(), *value);
    cascade.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(
        element.GetTreeScope());
    cascade.MutableMatchResult().AddMatchedProperties(
        set, /*mixin_parameter_bindings=*/nullptr,
        {.origin = CascadeOrigin::kAuthor});
    cascade.Apply(element.GetCascadeFilter());
  }
  const ComputedStyle* style = state.TakeStyle();
  return CompositorKeyframeValueFactory::Create(property, *style, offset);
}

// For now, viewport units are resolved differently for page / page margin
// contexts [1], compared to when inside actual document contents [2]. Should we
// be able to start resolving them the same way, this size change scope class
// could go away.
//
// See https://github.com/w3c/csswg-drafts/issues/5437
//
// [1] The default page *box* size from print parameters, i.e. ignoring any
// @page rules. This is inspired by what
// https://drafts.csswg.org/mediaqueries-5/#width says for @media width, and
// https://drafts.csswg.org/css-page-3/#page-size-prop ("Media queries do not
// honor size: they assume the paper size that would be chosen if no @page rules
// were specified"). It's important here that any @page rules are ignored, since
// the 'size' property may also use viewport units, and then there would be
// circular dependencies.
//
// [2] The actual page *area* size of the first page (after having taken @page
// rules into account and considered named pages), aka the initial containing
// block.
class ViewportSizeChangeScopeForPrinting {
  STACK_ALLOCATED();

 public:
  explicit ViewportSizeChangeScopeForPrinting(Document* document)
      : document_(document) {
    // TODO(crbug.com/41477900): Being here without being in print mode seems
    // kind of pointless, but InitiateStyleOrLayoutDependentLoadForPrint() in
    // Document does that.
    if (!document_->Printing()) {
      return;
    }

    LayoutView* layout_view = document_->GetLayoutView();
    document_icb_size_ = layout_view->InitialContainingBlockSizeForPrinting();

    const LocalFrame* frame = document_->GetFrame();
    auto page_context_viewport_size = PhysicalSize::FromSizeFRound(
        frame->GetPrintParams().default_page_description.size);
    layout_view->SetInitialContainingBlockSizeForPrinting(
        page_context_viewport_size);
    document->GetStyleEngine().UpdateViewportSize();
  }
  ~ViewportSizeChangeScopeForPrinting() {
    if (!document_icb_size_) {
      return;
    }
    document_->GetLayoutView()->SetInitialContainingBlockSizeForPrinting(
        *document_icb_size_);
    document_->GetStyleEngine().UpdateViewportSize();
  }

 private:
  Document* document_;
  std::optional<PhysicalSize> document_icb_size_;
};

const ComputedStyle& StyleResolver::StyleForPage(uint32_t page_index,
                                                 const AtomicString& page_name,
                                                 float page_fitting_scale,
                                                 bool ignore_author_style) {
  // The page context inherits from the root element.
  Element* root_element = GetDocument().documentElement();
  if (!root_element) {
    return InitialStyleForElement();
  }
  DCHECK(!GetDocument().NeedsLayoutTreeUpdateForNode(*root_element));
  const ComputedStyle* parent_style =
      ComputedStyle::NullifyEnsured(root_element->GetComputedStyle());
  if (!parent_style) {
    // The root is display:none. One page box will still be created, but no
    // properties should apply.
    return InitialStyleForElement();
  }
  StyleResolverState state(GetDocument(), *root_element,
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(parent_style));
  state.CreateNewStyle(InitialStyleForElement(), *parent_style);

  auto& builder = state.StyleBuilder();
  // Page boxes are blocks.
  builder.SetDisplay(EDisplay::kBlock);

  // Temporarily set the viewport size to the size of the default page box
  // specified in the print parameters.
  ViewportSizeChangeScopeForPrinting use_default_page_box_size(&GetDocument());

  STACK_UNINITIALIZED StyleCascade cascade(state);

  PageRuleCollector collector(parent_style, CSSAtRuleID::kCSSAtRulePage,
                              page_index, page_name,
                              cascade.MutableMatchResult());

  collector.MatchPageRules(CSSDefaultStyleSheets::Instance().DefaultHtmlStyle(),
                           CascadeOrigin::kUserAgent, nullptr /* tree_scope */,
                           nullptr /* layer_map */);

  // Calling this function without being in print mode is unusual and special,
  // but it happens from unit tests, if nothing else.
  if (GetDocument().Printing()) {
    auto* value = CSSNumericLiteralValue::Create(
        page_fitting_scale, CSSPrimitiveValue::UnitType::kNumber);
    StyleBuilder::ApplyProperty(GetCSSPropertyZoom(), state, *value);

    const WebPrintParams& params = GetDocument().GetFrame()->GetPrintParams();
    const WebPrintPageDescription& description =
        params.default_page_description;
    // Set margins from print settings. They may be overridden by author styles,
    // unless params.ignore_css_margins is set.
    auto* set =
        MakeGarbageCollected<MutableCSSPropertyValueSet>(kHTMLStandardMode);
    value = CSSNumericLiteralValue::Create(
        description.margin_top, CSSPrimitiveValue::UnitType::kPixels);
    set->SetProperty(CSSPropertyID::kMarginTop, *value,
                     /*important=*/params.ignore_css_margins);
    value = CSSNumericLiteralValue::Create(
        description.margin_right, CSSPrimitiveValue::UnitType::kPixels);
    set->SetProperty(CSSPropertyID::kMarginRight, *value,
                     /*important=*/params.ignore_css_margins);
    value = CSSNumericLiteralValue::Create(
        description.margin_bottom, CSSPrimitiveValue::UnitType::kPixels);
    set->SetProperty(CSSPropertyID::kMarginBottom, *value,
                     /*important=*/params.ignore_css_margins);
    value = CSSNumericLiteralValue::Create(
        description.margin_left, CSSPrimitiveValue::UnitType::kPixels);
    set->SetProperty(CSSPropertyID::kMarginLeft, *value,
                     /*important=*/params.ignore_css_margins);
    cascade.MutableMatchResult().AddMatchedProperties(
        set, /*mixin_parameter_bindings=*/nullptr,
        {.origin = CascadeOrigin::kUserAgent});
  }

  if (!ignore_author_style) {
    if (ScopedStyleResolver* scoped_resolver =
            GetDocument().GetScopedStyleResolver()) {
      scoped_resolver->MatchPageRules(collector);
    }
  }

  cascade.Apply();

  state.LoadPendingResources();

  // Now return the style.
  return *state.TakeStyle();
}

void StyleResolver::StyleForPageMargins(const ComputedStyle& page_style,
                                        uint32_t page_index,
                                        const AtomicString& page_name,
                                        PageMarginsStyle* margins_style) {
  Element* root_element = GetDocument().documentElement();
  if (!root_element) {
    return;
  }

  struct Entry {
    PageMarginsStyle::MarginSlot slot;
    CSSAtRuleID at_rule_id;
  };
  const Entry table[] = {
      {PageMarginsStyle::TopLeft, CSSAtRuleID::kCSSAtRuleTopLeft},
      {PageMarginsStyle::TopCenter, CSSAtRuleID::kCSSAtRuleTopCenter},
      {PageMarginsStyle::TopRight, CSSAtRuleID::kCSSAtRuleTopRight},
      {PageMarginsStyle::RightTop, CSSAtRuleID::kCSSAtRuleRightTop},
      {PageMarginsStyle::RightMiddle, CSSAtRuleID::kCSSAtRuleRightMiddle},
      {PageMarginsStyle::RightBottom, CSSAtRuleID::kCSSAtRuleRightBottom},
      {PageMarginsStyle::BottomLeft, CSSAtRuleID::kCSSAtRuleBottomLeft},
      {PageMarginsStyle::BottomCenter, CSSAtRuleID::kCSSAtRuleBottomCenter},
      {PageMarginsStyle::BottomRight, CSSAtRuleID::kCSSAtRuleBottomRight},
      {PageMarginsStyle::LeftTop, CSSAtRuleID::kCSSAtRuleLeftTop},
      {PageMarginsStyle::LeftMiddle, CSSAtRuleID::kCSSAtRuleLeftMiddle},
      {PageMarginsStyle::LeftBottom, CSSAtRuleID::kCSSAtRuleLeftBottom},
      {PageMarginsStyle::TopLeftCorner, CSSAtRuleID::kCSSAtRuleTopLeftCorner},
      {PageMarginsStyle::TopRightCorner, CSSAtRuleID::kCSSAtRuleTopRightCorner},
      {PageMarginsStyle::BottomRightCorner,
       CSSAtRuleID::kCSSAtRuleBottomRightCorner},
      {PageMarginsStyle::BottomLeftCorner,
       CSSAtRuleID::kCSSAtRuleBottomLeftCorner}};

  // Temporarily set the viewport size to the size of the default page box
  // specified in the print parameters.
  ViewportSizeChangeScopeForPrinting use_default_page_box_size(&GetDocument());

  for (const Entry& entry : table) {
    StyleResolverState margin_state(GetDocument(), *root_element,
                                    /*StyleRecalcContext=*/nullptr,
                                    StyleRequest(&page_style));
    margin_state.CreateNewStyle(InitialStyleForElement(), page_style);
    margin_state.StyleBuilder().SetDisplay(EDisplay::kBlock);
    margin_state.StyleBuilder().SetIsPageMarginBox(true);

    STACK_UNINITIALIZED StyleCascade margin_cascade(margin_state);
    PageRuleCollector margin_rule_collector(
        &page_style, entry.at_rule_id, page_index, page_name,
        margin_cascade.MutableMatchResult());
    margin_rule_collector.MatchPageRules(
        CSSDefaultStyleSheets::Instance().DefaultHtmlStyle(),
        CascadeOrigin::kUserAgent, /*tree_scope=*/nullptr,
        /*layer_map=*/nullptr);

    if (ScopedStyleResolver* scoped_resolver =
            GetDocument().GetScopedStyleResolver()) {
      scoped_resolver->MatchPageRules(margin_rule_collector);
    }

    margin_cascade.Apply();

    margin_state.LoadPendingResources();

    (*margins_style)[entry.slot] = margin_state.TakeStyle();
  }
}

void StyleResolver::LoadPaginationResources() {
  // Compute style for pages and page margins (LoadPendingResources()), to
  // initiate loading of resources only needed by printing.
  //
  // TODO(crbug.com/346799729): Make sure that all resources needed are
  // loaded. As it is now, only resources needed on the first page (with no page
  // name) will be loaded. Any resource inside a non-empty @page selector
  // (unless it happens to match the first page) will be missing.
  const ComputedStyle& page_style = StyleForPage(0, /*page_name=*/g_null_atom);
  PageMarginsStyle ignored;
  StyleForPageMargins(page_style, 0, /*page_name=*/g_null_atom, &ignored);
}

const ComputedStyle& StyleResolver::InitialStyle() const {
  if (!initial_style_) {
    initial_style_ = CreateInitialStyle();
  }
  return *initial_style_;
}

void StyleResolver::InvalidateInitialStyle() {
  initial_style_ = nullptr;
}

ComputedStyleBuilder StyleResolver::CreateComputedStyleBuilder() const {
  return ComputedStyleBuilder(InitialStyle());
}

ComputedStyleBuilder StyleResolver::CreateComputedStyleBuilderInheritingFrom(
    const ComputedStyle& parent_style) const {
  return ComputedStyleBuilder(InitialStyle(), parent_style);
}

float StyleResolver::InitialZoom() const {
  const Document& document = GetDocument();
  if (const LocalFrame* frame = document.GetFrame()) {
    return !document.Printing() ? frame->LayoutZoomFactor() : 1;
  }
  return 1;
}

const ComputedStyle& StyleResolver::CreateInitialStyle() const {
  ComputedStyleBuilder builder(ComputedStyle::GetInitialStyleSingleton());
  SetZoomedInitialLineWidths(InitialZoom(), builder);
  return *builder.TakeStyle();
}

ComputedStyleBuilder StyleResolver::InitialStyleBuilderForElement() const {
  StyleEngine& engine = GetDocument().GetStyleEngine();

  ComputedStyleBuilder builder = CreateComputedStyleBuilder();
  builder.SetRtlOrdering(GetDocument().VisuallyOrdered() ? EOrder::kVisual
                                                         : EOrder::kLogical);
  builder.SetZoom(InitialZoom());
  builder.SetEffectiveZoom(InitialZoom());
  builder.SetInForcedColorsMode(GetDocument().InForcedColorsMode());
  if (GetDocument().GetFrame() &&
      GetDocument().GetFrame()->IsInCanvasSubtree()) {
    builder.SetIsInCanvasSubtree(true);
  }
  builder.SetTapHighlightColor(
      ComputedStyleInitialValues::InitialTapHighlightColor());

  builder.SetUsedColorScheme(engine.GetPageColorSchemes(),
                             engine.GetPreferredColorScheme(),
                             engine.GetForceDarkModeEnabled());

  FontDescription document_font_description = builder.GetFontDescription();
  document_font_description.SetLocale(
      LayoutLocale::Get(GetDocument().ContentLanguage()));

  builder.SetFontDescription(document_font_description);
  builder.SetUserModify(GetDocument().InDesignMode() ? EUserModify::kReadWrite
                                                     : EUserModify::kReadOnly);
  FontBuilder(&GetDocument()).CreateInitialFont(builder);

  if (StyleInitialData* initial_data = engine.MaybeCreateAndGetInitialData()) {
    builder.SetInitialData(initial_data);
  }

  if (RuntimeEnabledFeatures::PreferDefaultScrollbarStylesEnabled()) {
    Settings* settings = GetDocument().GetSettings();
    if (settings && settings->GetPrefersDefaultScrollbarStyles()) {
      builder.SetPrefersDefaultScrollbarStyles(true);
    }
  }

  return builder;
}

const ComputedStyle& StyleResolver::InitialStyleForElement() const {
  return *InitialStyleBuilderForElement().TakeStyle();
}

const ComputedStyle* StyleResolver::StyleForText(Text* text_node) {
  DCHECK(text_node);
  if (Element* parent = LayoutTreeBuilderTraversal::ParentElement(*text_node)) {
    const ComputedStyle* style = parent->GetComputedStyle();
    if (style && !style->IsEnsuredInDisplayNone()) {
      return style;
    }
  }
  return nullptr;
}

StyleRuleList* StyleResolver::StyleRulesForElement(Element* element,
                                                   unsigned rules_to_include) {
  DCHECK(element);
  StyleResolverState state(GetDocument(), *element);
  MatchResult match_result;
  ElementRuleCollector collector(
      state.ElementContext(), StyleRecalcContext::FromAncestors(*element),
      selector_filter_, match_result, EInsideLink::kNotInsideLink);
  collector.SetMode(SelectorChecker::kCollectingStyleRules);
  collector.SetSuppressVisited(true);
  CollectPseudoRulesForElement(*element, collector, kPseudoIdNone, g_null_atom,
                               rules_to_include);
  return collector.MatchedStyleRuleList();
}

HeapHashMap<CSSPropertyName, Member<const CSSValue>>
StyleResolver::CascadedValuesForElement(Element* element, PseudoId pseudo_id) {
  StyleResolverState state(GetDocument(), *element);
  state.CreateNewClonedStyle(InitialStyle());

  STACK_UNINITIALIZED StyleCascade cascade(state);
  ElementRuleCollector collector(state.ElementContext(),
                                 StyleRecalcContext::FromAncestors(*element),
                                 selector_filter_, cascade.MutableMatchResult(),
                                 EInsideLink::kNotInsideLink);
  collector.SetPseudoElementStyleRequest(StyleRequest(pseudo_id, nullptr));
  MatchAllRules(state, collector, false /* include_smil_properties */);

  cascade.Apply();
  return cascade.GetCascadedValues();
}

Element* StyleResolver::FindContainerForElement(
    Element* element,
    const ContainerSelector& container_selector) {
  CHECK(element);
  Element* start_candidate = FlatTreeTraversal::ParentElement(*element);
  if (PseudoElement* pseudo_element = DynamicTo<PseudoElement>(element)) {
    // Size and anchored containers can not have child elements generating
    // sibling boxes querying them as that would create layout cycles.
    //
    // See:
    // https://crbug.com/595873331
    // https://github.com/w3c/csswg-drafts/issues/11213
    // https://github.com/w3c/csswg-drafts/issues/14976
    if (pseudo_element->IsLayoutSiblingOfOriginatingElement() &&
        (container_selector.SelectsSizeContainers() ||
         container_selector.SelectsAnchoredContainers() ||
         pseudo_element->GetPseudoId() == kPseudoIdSkeleton)) {
      start_candidate = FlatTreeTraversal::ParentElement(*start_candidate);
    }
  }
  return ContainerQueryEvaluator::FindContainer(start_candidate,
                                                container_selector);
}

RuleIndexList* StyleResolver::PseudoCSSRulesForElement(
    Element* element,
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument,
    unsigned rules_to_include) {
  if (!element || !element->isConnected()) {
    return nullptr;
  }
  StyleResolverState state(GetDocument(), *element);
  MatchResult match_result;
  StyleRecalcContext style_recalc_context =
      StyleRecalcContext::FromAncestors(*element);
  ElementRuleCollector collector(state.ElementContext(), style_recalc_context,
                                 selector_filter_, match_result,
                                 state.ElementLinkState());
  collector.SetMode(SelectorChecker::kCollectingCSSRules);
  CollectPseudoRulesForElement(*element, collector, pseudo_id, pseudo_argument,
                               rules_to_include);
  return collector.MatchedCSSRuleList();
}

RuleIndexList* StyleResolver::CssRulesForElement(Element* element,
                                                 unsigned rules_to_include) {
  return PseudoCSSRulesForElement(element, kPseudoIdNone, g_null_atom,
                                  rules_to_include);
}

void StyleResolver::CollectPseudoRulesForElement(
    const Element& element,
    ElementRuleCollector& collector,
    PseudoId pseudo_id,
    const AtomicString& pseudo_argument,
    unsigned rules_to_include) {
  StyleRequest style_request{pseudo_id,
                             /* parent_style */ nullptr,
                             /* originating_element_style */ nullptr,
                             pseudo_argument};
  if (pseudo_id == kPseudoIdSearchText) {
    // TODO(crbug.com/339298411): handle :current?
    style_request.search_text_request = StyleRequest::kNotCurrent;
  }

  if (IsTransitionPseudoElement(pseudo_id) &&
      pseudo_id != kPseudoIdViewTransition) {
    // Check view transition classes in addition to view transition names.
    auto* view_transition_element =
        element.GetPseudoElement(kPseudoIdViewTransition);
    if (view_transition_element) {
      auto* view_transition_group_element =
          To<ViewTransitionTransitionElement>(*view_transition_element)
              .FindViewTransitionGroupPseudoElement(pseudo_argument);
      if (view_transition_group_element) {
        style_request.pseudo_ident_list =
            To<ViewTransitionPseudoElementBase>(*view_transition_group_element)
                .ViewTransitionClassList();
      }
    }
  }

  collector.SetPseudoElementStyleRequest(style_request);

  if (rules_to_include & kUACSSRules) {
    MatchUARules(element, collector);
  }

  if (rules_to_include & kUserCSSRules) {
    MatchUserRules(collector);
  }

  if (rules_to_include & kAuthorCSSRules) {
    MatchAuthorRules(element, collector);
  }
}

bool StyleResolver::ApplyAnimatedStyle(
    StyleResolverState& state,
    StyleCascade& cascade,
    const StyleRecalcContext& style_recalc_context) {
  Element& element = state.GetUltimateOriginatingElementOrSelf();

  // The animating element may be this element, the pseudo-element we are
  // resolving style for, or null if we are resolving style for a pseudo-
  // element which is not represented by a PseudoElement like scrollbar pseudo-
  // elements.
  Element* animating_element = state.GetAnimatingElement();

  if (!animating_element) {
    return false;
  }

  StyleEngine::InApplyAnimatedStyleScope in_apply_animated_style_scope(
      GetDocument().GetStyleEngine());

  if (state.CanTriggerAnimations() && HasTimelines(state)) {
    CSSAnimations::CalculateTimelineUpdate(
        state.AnimationUpdate(), *animating_element, state.StyleBuilder());
  }

  // Animation style changes reuse the base style, so they can't change the
  // declared triggers.
  if (RuntimeEnabledFeatures::AnimationTriggerEnabled() &&
      state.CanTriggerAnimations() &&
      !IsAnimationStyleChange(*animating_element) && HasNamedTriggers(state)) {
    CSSAnimations::CalculateNamedTriggerUpdate(
        state.AnimationUpdate(), *animating_element, state.StyleBuilder());
  }

  if (!HasAnimationsOrTransitions(state)) {
    return false;
  }

  // TODO(crbug.com/1276575) : This assert is currently hit for nested ::marker
  // pseudo-elements.
  DCHECK(
      animating_element == &element ||
      (animating_element->IsSVGElement() &&
       To<SVGElement>(animating_element)->CorrespondingElement() == &element) ||
      DynamicTo<PseudoElement>(animating_element)
              ->UltimateOriginatingElement() == &element);

  if (!IsAnimationStyleChange(*animating_element) ||
      !state.StyleBuilder().BaseData()) {
    state.StyleBuilder().SetBaseData(StyleBaseData::Create(
        state.StyleBuilder().CloneStyle(), cascade.ReleaseImportantSet()));
  }

  CSSAnimations::CalculateAnimationUpdate(
      state.AnimationUpdate(), *animating_element, element,
      state.StyleBuilder(), state.OldStyle(), state.ParentStyle(), this,
      state.CanTriggerAnimations());
  CSSAnimations::CalculateTransitionUpdate(
      state.AnimationUpdate(), *animating_element, state.StyleBuilder(),
      state.OldStyle(), style_recalc_context, state.CanTriggerAnimations());

  bool apply = state.AnimationUpdate().HasActiveInterpolations();
  if (!apply && !animating_element->HasAnimations() &&
      state.AnimationUpdate().IsEmpty()) {
    state.StyleBuilder().SetBaseData(nullptr);
    return false;
  }
  if (apply) {
    const ActiveInterpolationsMap& animations =
        state.AnimationUpdate().ActiveInterpolationsForAnimations();
    const ActiveInterpolationsMap& transitions =
        state.AnimationUpdate().ActiveInterpolationsForTransitions();

    cascade.AddInterpolations(&animations, CascadeOrigin::kAnimation);
    cascade.AddInterpolations(&transitions, CascadeOrigin::kTransition);

    // Note: this applies the same filter to pseudo-elements as its originating
    // element since state.GetElement() returns the originating element when
    // resolving style for pseudo-elements.
    CascadeFilter filter =
        UltimateOriginatingElementOrSelf(state.GetElement()).GetCascadeFilter();
    if (state.StyleBuilder().StyleType() == kPseudoIdMarker) {
      filter = filter.Add(CSSProperty::kValidForMarker);
    }
    if (IsHighlightPseudoElement(state.StyleBuilder().StyleType())) {
      filter = filter.Add(
          RuntimeEnabledFeatures::CSSCustomHighlightExtensionsEnabled()
              ? CSSProperty::kValidForHighlightWithExtensions
              : CSSProperty::kValidForHighlight);
    }
    filter = filter.Add(CSSProperty::kNotAnimation);

    const auto animates_color = [&state](const ActiveInterpolationsMap& map) {
      return map.Contains(PropertyHandle(GetCSSPropertyColor())) ||
             (state.StyleBuilder().HasVariableReference() &&
              std::ranges::any_of(map, [](const auto& entry) {
                return entry.key.IsCSSCustomProperty();
              }));
    };
    if (state.StyleBuilder().InForcedColorsMode() &&
        state.StyleBuilder().ForcedColorAdjust() == EForcedColorAdjust::kAuto &&
        (state.StyleBuilder().Color().IsSystemColor() ||
         state.StyleBuilder().InternalVisitedColor().IsSystemColor()) &&
        (animates_color(animations) || animates_color(transitions))) {
      // Animating color, including through a custom property, can invalidate
      // the paired backgrounds. Restore UA defaults before recascading.
      state.StyleBuilder().SetInternalForcedBackgroundColor(
          ComputedStyleInitialValues::InitialInternalForcedBackgroundColor());
      state.StyleBuilder().SetInternalForcedVisitedBackgroundColor(
          ComputedStyleInitialValues::
              InitialInternalForcedVisitedBackgroundColor());
    }

    cascade.Apply(filter);

    // Start loading resources used by animations.
    state.LoadPendingResources();

    // Apply any length conversion flags produced by CSS/Web animations (e.g.
    // animations involving viewport units would set such flags).
    ApplyLengthConversionFlags(state);

    DCHECK(!state.GetFontBuilder().FontDirty());
  }

  // Only mutate compositor animation state and keyframe snapshots when
  // CanTriggerAnimations() is true. Otherwise we only apply active animations
  // and update flags on the resolved ComputedStyle (and this may run outside
  // style recalc, e.g. during paint).
  if (state.CanTriggerAnimations()) {
    if (ElementAnimations* animations =
            animating_element->GetElementAnimations()) {
      if (StyleBaseData* base_data = state.StyleBuilder().BaseData()) {
        if (const CSSBitset* important_set = base_data->GetBaseImportantSet()) {
          animations->CancelCompositedAnimationsAffectingProperties(
              *important_set);
        }
      }
    }
    CSSAnimations::CalculateCompositorAnimationUpdate(
        state.AnimationUpdate(), *animating_element, element,
        *state.StyleBuilder().GetBaseComputedStyle(), state.OldStyle(),
        state.ParentStyle(), WasViewportResized(),
        state.AffectsCompositorSnapshots());
    CSSAnimations::SnapshotCompositorKeyframes(
        *animating_element, state.AnimationUpdate(),
        *state.StyleBuilder().GetBaseComputedStyle(), state.ParentStyle());
  }
  CSSAnimations::UpdateAnimationFlags(
      *animating_element, state.AnimationUpdate(), state.StyleBuilder());

  return apply;
}

void StyleResolver::ApplyAnchorData(StyleResolverState& state) {
  if (AnchorEvaluator* evaluator = state.GetAnchorEvaluator()) {
    // Pre-compute anchor-center offset so that the OOF layout code does not
    // need to set up an AnchorEvaluator but simply retrieve the offsets from
    // the ComputedStyle.
    if (std::optional<PhysicalOffset> offset =
            evaluator->ComputeAnchorCenterOffsets(state.StyleBuilder());
        offset.has_value()) {
      state.StyleBuilder().SetAnchorCenterOffset(offset);
    }

    // See ComputedStyle::HasAnchorFunctionsWithoutEvaluator.
    state.StyleBuilder().SetHasAnchorEvaluator(true);
  }
}

StyleResolver::FindKeyframesRuleResult StyleResolver::FindKeyframesRule(
    const Element* element,
    const Element* animating_element,
    const AtomicString& animation_name,
    const TreeScope* name_tree_scope) {
  HeapVector<Member<ScopedStyleResolver>, 8> resolvers;

  if (name_tree_scope) {
    // When a specific tree scope is provided (e.g. from a ::part() rule),
    // look up @keyframes in that scope rather than the element's.
    if (ScopedStyleResolver* resolver =
            name_tree_scope->GetScopedStyleResolver()) {
      resolvers.push_back(resolver);
    }
  }
  if (resolvers.empty()) {
    CollectScopedResolversForHostedShadowTrees(*element, resolvers);
    if (ScopedStyleResolver* scoped_resolver = ScopedResolverFor(*element)) {
      resolvers.push_back(scoped_resolver);
    }
  }

  for (auto& resolver : resolvers) {
    if (StyleRuleKeyframes* keyframes_rule =
            resolver->KeyframeStylesForAnimation(animation_name)) {
      return FindKeyframesRuleResult{keyframes_rule, &resolver->GetTreeScope()};
    }
  }

  if (StyleRuleKeyframes* keyframes_rule =
          GetDocument().GetStyleEngine().KeyframeStylesForAnimation(
              animation_name)) {
    return FindKeyframesRuleResult{keyframes_rule, nullptr};
  }

  // Match UA keyframe rules after user and author rules.
  StyleRuleKeyframes* matched_keyframes_rule = nullptr;
  auto func = [&matched_keyframes_rule, &animation_name](
                  RuleSet* rules, unsigned rule_set_index) {
    const HeapVector<CascadeLayered<StyleRuleKeyframes>>& keyframes_rules =
        rules->KeyframesRules();
    for (const CascadeLayered<StyleRuleKeyframes>& keyframes_rule :
         keyframes_rules) {
      if (keyframes_rule.value->GetName() == animation_name) {
        matched_keyframes_rule = keyframes_rule.value;
      }
    }
  };
  ForEachUARulesForElement(*animating_element, nullptr, func);
  if (matched_keyframes_rule) {
    return FindKeyframesRuleResult{matched_keyframes_rule, nullptr};
  }

  for (auto& resolver : resolvers) {
    resolver->SetHasUnresolvedKeyframesRule();
  }
  return FindKeyframesRuleResult();
}

void StyleResolver::InvalidateMatchedPropertiesCache() {
  matched_properties_cache_.Clear();
}

void StyleResolver::InvalidateMatchedPropertiesCacheForViewportUnits() {
  matched_properties_cache_.ClearViewportDependent();
}

void StyleResolver::SetResizedForViewportUnits() {
  was_viewport_resized_ = true;
  matched_properties_cache_.ClearViewportDependent();
}

void StyleResolver::ClearResizedForViewportUnits() {
  was_viewport_resized_ = false;
}

StyleResolver::CacheSuccess StyleResolver::ApplyMatchedCache(
    StyleResolverState& state,
    const StyleRequest& style_request,
    const MatchResult& match_result,
    StyleAdjuster::ElementTypeForCache& element_type_for_style_adjuster) {
  Element& element = state.GetElement();

  // Add in a couple of fields from the parent to the hash; this reduces the
  // number of differs-by-inherited-fields mismatches the MPC needs to filter
  // out. We pick out a couple of fields that seem to be commonly causing
  // mismatches (from eyeballing some test suite data) and are cheap to hash;
  // it would be nice to add e.g. Color() too, but it's much more expensive.
  unsigned inherited_hash =
      state.IsForHighlight()
          ? state.OriginatingElementStyle()->InheritedVariables().GetHash()
          : state.ParentStyle()->InheritedVariables().GetHash();
  inherited_hash ^= state.ParentStyle()->HashInheritedBitFields();
  inherited_hash ^=
      state.ParentStyle()->IndependentInheritedAnimatedSources().GetHash();
  inherited_hash ^= state.ParentStyle()->InheritedAnimatedSources().GetHash();
  inherited_hash ^=
      state.ParentStyle()->NonInheritedAnimatedSources().GetHash();
  inherited_hash ^= HashFloat(
      state.ParentStyle()->GetFont()->GetFontDescription().ComputedSize());
  // Used by the StyleAdjuster.
  inherited_hash ^= HashInt(state.LayoutParentStyle()->Display());
  MatchedPropertiesCache::Key key(
      match_result,
      MatchedPropertiesCache::Key::AdditionalHash(inherited_hash));

  bool can_use_cache = match_result.IsCacheable();
  // NOTE: Do not add anything here without also adding it to
  // MatchedPropertiesCache::IsCacheable(); you would be inserting
  // elements that can never be fetched.
  if (!state.GetElement().GetCascadeFilter().IsEmpty()) {
    // The result of applying properties with the same matching declarations can
    // be different if the cascade filter is different.
    can_use_cache = false;
  }

  element_type_for_style_adjuster =
      StyleAdjuster::GetElementTypeCacheKey(state);

  PseudoId style_type = FindStyleType(element, style_request);
  MatchedPropertiesCache::FindResult find_result =
      can_use_cache
          ? matched_properties_cache_.Find(key, element_type_for_style_adjuster,
                                           style_type, state)
          : MatchedPropertiesCache::FindResult{};

  if (find_result) {
    INCREMENT_STYLE_STATS_COUNTER(GetDocument().GetStyleEngine(),
                                  matched_property_cache_hit, 1);

    const ComputedStyle* style_to_clone = find_result.computed_style;

    InitStyle(element, style_request, *style_to_clone, style_to_clone,
              style_to_clone, state);

    ComputedStyleBuilder& builder = state.StyleBuilder();

    if (style_to_clone->CanAffectAnimations()) {
      // Need to set this flag from the cached ComputedStyle to make
      // ShouldStoreOldStyle() correctly return true. We do not collect matching
      // rules when the cache is hit, and the flag is set as part of that
      // process for the full style resolution.
      builder.SetCanAffectAnimations(true);
    }

    // See the non-MPC-hit case in ApplyBaseStyleNoCache for comments.
    // (It is possible that we should just copy almost all extra_fields
    // on an MPC hit?)
    builder.SetIsOriginalDisplayInlineType(
        style_to_clone->IsOriginalDisplayInlineType());

    // If the cache item parent style has identical inherited properties to
    // the current parent style then the resulting style will be identical
    // too. We copied the inherited properties over from the cache, so we
    // are done.
    //
    // If the child style is a cache hit, we'll never reach StyleBuilder::
    // ApplyProperty, hence we'll never set the flag on the parent.
    // (We do the same thing for independently inherited properties in
    // Element::RecalcOwnStyle().)
    if (builder.HasExplicitInheritance()) {
      state.ParentStyle()->SetChildHasExplicitInheritance();
    }
    state.UpdateFont();
  } else {
    // Initialize a new, plain ComputedStyle with only initial
    // style and inheritance accounted for. We'll return a cache
    // miss, which will cause the caller to apply all the matched
    // properties on top of it.
    InitStyle(element, style_request, InitialStyle(), state.ParentStyle(),
              state.OriginatingElementStyle(), state);

    // Initial <line-width>s come from `InitialStyle()` zoomed by
    // `InitialZoom()`. Re-zoom them for an inherited effective zoom (e.g. from
    // an ancestor's CSS zoom). Highlights clone the parent style instead, and
    // the element's own zoom is handled later in the cascade.
    if (!state.IsForHighlight() &&
        state.ParentStyle()->EffectiveZoom() != InitialZoom()) {
      SetZoomedInitialLineWidths(state.ParentStyle()->EffectiveZoom(),
                                 state.StyleBuilder());
    }

    ExpandInheritedVisitedProperties(state);

    // contenteditable attribute (implemented by -webkit-user-modify) should
    // be propagated from shadow host to distributed node.
    //
    // This can be overridden by matched properties, so we don't want to do
    // it when we have a cache hit; both this fixup and any overriding of it
    // have already been applied in the cached data.
    if (!IsForPseudoElement(element, style_request)) {
      if (Element* parent = element.parentElement()) {
        if (IsShadowHost(*parent) && element.AssignedSlot()) {
          if (!RuntimeEnabledFeatures::
                  InheritUserModifyWithoutContenteditableEnabled() ||
              !element.FastHasAttribute(html_names::kContenteditableAttr)) {
            if (const ComputedStyle* shadow_host_style =
                    parent->GetComputedStyle()) {
              state.StyleBuilder().SetUserModify(
                  shadow_host_style->UserModify());
            }
          }
        }
      }
    }
  }

  return CacheSuccess(key, find_result);
}

void StyleResolver::MaybeAddToMatchedPropertiesCache(
    StyleResolverState& state,
    const MatchedPropertiesCache::Key& key,
    StyleAdjuster::ElementTypeForCache element_type) {
  state.LoadPendingResources();

  if (key.IsCacheable() && MatchedPropertiesCache::IsCacheable(state)) {
    INCREMENT_STYLE_STATS_COUNTER(GetDocument().GetStyleEngine(),
                                  matched_property_cache_added, 1);
    matched_properties_cache_.Add(
        key, element_type, state.StyleBuilder().CloneStyle(),
        state.ParentStyle(), state.LayoutParentStyle(),
        state.IsForHighlight() ? state.OriginatingElementStyle() : nullptr);
  }
}

bool StyleResolver::CanReuseBaseComputedStyle(const StyleResolverState& state) {
  ElementAnimations* element_animations = GetElementAnimations(state);
  if (!element_animations || !element_animations->IsAnimationStyleChange()) {
    return false;
  }

  StyleBaseData* base_data = GetBaseData(state);
  const ComputedStyle* base_style =
      base_data ? base_data->GetBaseComputedStyle() : nullptr;
  if (!base_style) {
    return false;
  }

  // Animating a custom property can have side effects on other properties
  // via variable references. Disallow base computed style optimization in such
  // cases.
  if (CSSAnimations::IsAnimatingCustomProperties(element_animations)) {
    return false;
  }

  // We need to build the cascade to know what to revert to.
  if (CSSAnimations::IsAnimatingRevert(element_animations)) {
    return false;
  }

  // When applying an animation or transition for a font affecting property,
  // font-relative units (e.g. em, ex) in the base style must respond to the
  // animation. We cannot use the base computed style optimization in such
  // cases.
  if (CSSAnimations::IsAnimatingFontAffectingProperties(element_animations)) {
    if (base_style->HasFontRelativeUnits()) {
      return false;
    }
  }

  // Likewise, When applying an animation or transition for line-height, lh unit
  // lengths in the base style must respond to the animation.
  if (CSSAnimations::IsAnimatingLineHeightProperty(element_animations)) {
    if (base_style->HasLineHeightRelativeUnits()) {
      return false;
    }
  }

  // Zoom scales every length resolved against the base style (unlike the
  // narrower font / line-height cases above), so any interpolated zoom value
  // makes the cached lengths stale.
  if (RuntimeEnabledFeatures::CSSZoomAnimationEnabled() &&
      CSSAnimations::IsAnimatingZoomProperty(element_animations)) {
    return false;
  }

  // High-priority properties (such as color-scheme, accent-color, math-depth,
  // appearance, etc.) are applied early in the cascade because other properties
  // can depend on them, so animating them can make the cached base style stale.
  if (CSSAnimations::IsAnimatingHighPriorityProperties(element_animations)) {
    return false;
  }

  // When accent-color depends on currentcolor, AccentColor/AccentColorText
  // keywords resolve against the element's color at computed-value time.
  if (RuntimeEnabledFeatures::CSSAccentColorKeywordEnabled() &&
      !base_style->AccentColor().IsAutoColor() &&
      base_style->AccentColor().DependsOnCurrentColor() &&
      CSSAnimations::IsAnimatingColorProperty(element_animations)) {
    return false;
  }

  // Normally, we apply all active animation effects on top of the style created
  // by regular CSS declarations. However, !important declarations have a
  // higher priority than animation effects [1]. If we're currently animating
  // (not transitioning) a property which was declared !important in the base
  // style, we disable the base computed style optimization.
  // [1] https://drafts.csswg.org/css-cascade-4/#cascade-origin
  if (CSSAnimations::IsAnimatingStandardProperties(
          element_animations, base_data->GetBaseImportantSet(),
          KeyframeEffect::kDefaultPriority)) {
    return false;
  }

  // TODO(crbug.com/40943044): If we need to disable the optimization for
  // elements with position-fallback/anchor(), we probably need to disable
  // for descendants of such elements as well.
  if (base_style->GetPositionTryFallbacks() != nullptr) {
    return false;
  }

  if (base_style->HasAnchorFunctions() || base_style->HasAnchorEvaluator()) {
    // TODO(crbug.com/41483417): Enable this optimization for styles with
    // anchor queries.
    return false;
  }

  // If the base style was generated for 'display: none', resources (StyleImage
  // etc) may still be pending. Animating the 'display' property in such a case
  // can produce a computed style with pending resources. See also comment in
  // `StyleResolverState::LoadPendingResources`.
  if (base_style->Display() == EDisplay::kNone) {
    if (CSSAnimations::IsAnimatingDisplayProperty(element_animations)) {
      return false;
    }
  }

  // If we are in forced color mode and the foreground color is a system color
  // keyword that is being animated, it also impacts the background color
  // chosen, so we cannot reuse the base computed style.
  if (base_style->InForcedColorsMode() &&
      base_style->ForcedColorAdjust() == EForcedColorAdjust::kAuto &&
      (ColorPropertyFunctions::GetUnvisitedColor(GetCSSPropertyColor(),
                                                 *base_style)
           .value()
           .IsSystemColor() ||
       ColorPropertyFunctions::GetVisitedColor(GetCSSPropertyColor(),
                                               *base_style)
           .value()
           .IsSystemColor()) &&
      element_animations->GetEffectStack().AffectsProperties(
          [](const PropertyHandle& property) {
            return property == PropertyHandle(GetCSSPropertyColor());
          })) {
    return false;
  }

  return true;
}

const CSSValue* StyleResolver::ComputeValue(
    Element* element,
    const CSSPropertyName& property_name,
    const CSSValue& value) {
  CSSToLengthConversionData::Flags flags;
  return ComputeValue(element, property_name, value, flags);
}

const CSSValue* StyleResolver::ComputeValue(
    Element* element,
    const CSSPropertyName& property_name,
    const CSSValue& value,
    CSSToLengthConversionData::Flags& flags) {
  bool has_random = false;
  bool has_attr = false;
  return ComputeValue(element, property_name, value, flags, has_random,
                      has_attr);
}

const CSSValue* StyleResolver::ComputeValue(
    Element* element,
    const CSSPropertyName& property_name,
    const CSSValue& value,
    CSSToLengthConversionData::Flags& flags,
    bool& has_random,
    bool& has_attr) {
  if (!element) {
    return nullptr;
  }
  const ComputedStyle* base_style = element->GetComputedStyle();
  if (!base_style) {
    return nullptr;
  }
  Document& document = element->GetDocument();
  document.GetStyleEngine().UpdateViewportSize();
  // Doing style resolution on a dirty tree is dangerous.
  // Slot re-assignments may cause UAF.
  CHECK(!RuntimeEnabledFeatures::CSSComputeValueCHECKEnabled() ||
        document.InStyleRecalc() || !document.NeedsLayoutTreeUpdate() ||
        document.GetStyleEngine().AllowCollectRulesWithDirtyTree());
  StyleResolverState state(document, *element);
  state.EnsureParentStyle();
  STACK_UNINITIALIZED StyleCascade cascade(state);
  state.CreateNewClonedStyle(*base_style);
  // This method does not load any resources, which means that the ComputedStyle
  // contains StylePendingImages. As those are not expected to exist on style
  // for rendered elements, there is a DCHECK that is triggered when trying to
  // read out computed <image> values. Work around that DCHECK by saying this
  // style is not for a rendered element.
  state.StyleBuilder().SetIsEnsuredInDisplayNone(true);

  // Pre-resolve any var() references in the value against the element's
  // already-computed style. This avoids a false cycle detection that would
  // occur when the value references the same custom property it's being set on
  // (e.g. evaluating style(--foo: var(--foo)) in a container query).
  const CSSValue* resolved_value = &value;
  if (property_name.IsCustomProperty()) {
    if (const auto* unparsed = DynamicTo<CSSUnparsedDeclarationValue>(value)) {
      CHECK(unparsed->VariableDataValue());
      if (unparsed->VariableDataValue()->NeedsVariableResolution()) {
        const CSSUnparsedDeclarationValue* substituted =
            StyleCascade::ResolveSubstitutions(
                state, *unparsed, &element->GetTreeScope(),
                /*mixin_parameter_bindings=*/nullptr);
        if (substituted) {
          resolved_value = substituted;
        }
      }
    }
  }

  if (resolved_value && resolved_value->HasRandomFunctions()) {
    has_random = true;
  }

  auto* set =
      MakeGarbageCollected<MutableCSSPropertyValueSet>(state.GetParserMode());
  set->SetProperty(property_name, *resolved_value);
  cascade.MutableMatchResult().BeginAddingAuthorRulesForTreeScope(
      element->GetTreeScope());
  cascade.MutableMatchResult().AddMatchedProperties(
      set, /*mixin_parameter_bindings=*/nullptr,
      {.origin = CascadeOrigin::kAuthor});
  cascade.Apply();

  flags = state.TakeLengthConversionFlags();
  has_attr = state.HasAttrFunction();
  if (state.HasUnsupportedGuaranteedInvalid()) {
    return nullptr;
  }
  CSSPropertyRef property_ref(&property_name, document);
  const ComputedStyle* style = state.TakeStyle();
  const CSSValue* computed_value = ComputedStyleUtils::ComputedPropertyValue(
      property_ref.GetProperty(), *style);
  if (computed_value && computed_value->HasRandomFunctions()) {
    has_random = true;
  }
  return computed_value;
}

const CSSValue* StyleResolver::ResolveValue(
    Element& element,
    const ComputedStyle& style,
    const CSSPropertyName& property_name,
    const CSSValue& value) {
  Document& document = element.GetDocument();
  document.GetStyleEngine().UpdateViewportSize();
  StyleResolverState state(document, element);
  state.CreateNewClonedStyle(style);
  return StyleCascade::Resolve(state, property_name, value,
                               /*tree_scope=*/&document,
                               /*mixin_parameter_bindings=*/nullptr);
}

FilterOperations StyleResolver::ComputeFilterOperations(
    Element* element,
    const Font& font,
    const CSSValue& filter_value) {
  ComputedStyleBuilder parent_builder = CreateComputedStyleBuilder();
  parent_builder.SetFont(const_cast<Font*>(&font));
  const ComputedStyle* parent = parent_builder.TakeStyle();

  StyleResolverState state(GetDocument(), *element,
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(parent));

  GetDocument().GetStyleEngine().UpdateViewportSize();
  state.CreateNewClonedStyle(*parent);

  StyleBuilder::ApplyProperty(GetCSSPropertyFilter(), state,
                              filter_value.EnsureScopedValue(&GetDocument()));

  state.LoadPendingResources();

  const ComputedStyle* style = state.TakeStyle();
  return style->Filter();
}

const ComputedStyle* StyleResolver::StyleForInterpolations(
    Element& element,
    ActiveInterpolationsMap& interpolations) {
  StyleRecalcContext style_recalc_context =
      StyleRecalcContext::FromAncestors(element);
  StyleRequest style_request;
  StyleResolverState state(GetDocument(), element, &style_recalc_context,
                           style_request);
  STACK_UNINITIALIZED StyleCascade cascade(state);

  ApplyBaseStyle(&element, style_recalc_context, style_request, state, cascade);
  state.StyleBuilder().SetBaseData(StyleBaseData::Create(
      state.StyleBuilder().CloneStyle(), cascade.ReleaseImportantSet()));

  ApplyInterpolations(state, cascade, interpolations);
  return state.TakeStyle();
}

void StyleResolver::ApplyInterpolations(
    StyleResolverState& state,
    StyleCascade& cascade,
    ActiveInterpolationsMap& interpolations) {
  cascade.AddInterpolations(&interpolations, CascadeOrigin::kAnimation);
  cascade.Apply();
}

const ComputedStyle* StyleResolver::BeforeChangeStyleForTransitionUpdate(
    Element& element,
    const ComputedStyle& base_style,
    ActiveInterpolationsMap& transition_interpolations) {
  StyleResolverState state(GetDocument(), element);
  STACK_UNINITIALIZED StyleCascade cascade(state);
  state.CreateNewClonedStyle(base_style);

  // Various property values may depend on the parent style. A valid parent
  // style is required, even if animating the root element, in order to
  // handle these dependencies. The root element inherits from initial
  // styles.
  if (!state.ParentStyle()) {
    if (element != GetDocument().documentElement()) {
      // Do not apply interpolations to a detached element.
      return state.TakeStyle();
    }
    state.SetParentStyle(InitialStyleForElement());
    state.SetLayoutParentStyle(state.ParentStyle());
  }

  state.StyleBuilder().SetBaseData(StyleBaseData::Create(&base_style, nullptr));

  // TODO(crbug.com/1098937): Include active CSS animations in a separate
  // interpolations map and add each map at the appropriate CascadeOrigin.
  ApplyInterpolations(state, cascade, transition_interpolations);
  StyleAdjuster::AdjustComputedStyle(
      state, element.IsPseudoElement() ? nullptr : &element);
  return state.TakeStyle();
}

void StyleResolver::ApplyPropertiesFromCascade(StyleResolverState& state,
                                               StyleCascade& cascade) {
  const ComputedStyle* old_style = nullptr;
  if (count_computed_style_bytes_) {
    old_style = state.StyleBuilder().CloneStyle();
  }

  // Note: this applies the same filter to pseudo-elements as its originating
  // element since state.GetElement() returns the originating element when
  // resolving style for pseudo-elements.
  CascadeFilter filter = state.GetElement().GetCascadeFilter();

  // In order to use-count whether or not legacy overlapping properties
  // made a real difference to the ComputedStyle, we first apply the cascade
  // while filtering out such properties. If the filter did reject
  // any legacy overlapping properties, we apply all overlapping properties
  // again to get the correct result.
  cascade.Apply(filter.Add(CSSProperty::kNotLegacyOverlapping));

  if (state.RejectedLegacyOverlapping()) {
    const ComputedStyle* non_legacy_style = state.StyleBuilder().CloneStyle();
    // Re-apply all overlapping properties (both legacy and non-legacy).
    cascade.Apply(filter.Add(CSSProperty::kOverlapping));
    UseCountLegacyOverlapping(GetDocument(), *non_legacy_style,
                              state.StyleBuilder());
  }

  if (count_computed_style_bytes_) {
    constexpr size_t kOilpanOverheadBytes =
        sizeof(void*);  // See cppgc::internal::HeapObjectHeader.
    const ComputedStyle* new_style = state.StyleBuilder().CloneStyle();
    for (const auto& [group_name, size] :
         old_style->FindChangedGroups(*new_style)) {
      computed_style_bytes_used_ += size + kOilpanOverheadBytes;
    }
    computed_style_bytes_used_ += sizeof(*new_style) + kOilpanOverheadBytes;
  }

  // Set cascade-loss and length-conversion flags before caching the style.
  // MatchedProperties::Data::is_svg_presentation_hint keeps SVG loss flags
  // out of HTML cache hits.
  state.StyleBuilder().SetHasIncrementalStyleBlocker(
      cascade.InlineStyleLost() ||
      (state.GetElement().IsSVGElement() &&
       RuntimeEnabledFeatures::SvgIncrementalStyleEnabled() &&
       cascade.PresentationAttributeStyleLost()));
  ApplyLengthConversionFlags(state);

  DCHECK(!state.GetFontBuilder().FontDirty());
}

void StyleResolver::ApplyCallbackSelectors(StyleResolverState& state) {
  StyleRuleList* rules = CollectMatchingRulesFromUnconnectedRuleSet(
      state, GetDocument().GetStyleEngine().WatchedSelectorsRuleSet(),
      /*scope=*/nullptr);
  if (!rules) {
    return;
  }
  for (const auto& rule : *rules) {
    state.StyleBuilder().AddCallbackSelector(rule->SelectorsText());
  }
}

void StyleResolver::ApplyDocumentRulesSelectors(StyleResolverState& state,
                                                ContainerNode* scope) {
  StyleRuleList* rules = CollectMatchingRulesFromUnconnectedRuleSet(
      state, GetDocument().GetStyleEngine().DocumentRulesSelectorsRuleSet(),
      scope);
  if (!rules) {
    return;
  }
  for (const auto& rule : *rules) {
    state.StyleBuilder().AddDocumentRulesSelector(rule);
  }
}

StyleRuleList* StyleResolver::CollectMatchingRulesFromUnconnectedRuleSet(
    StyleResolverState& state,
    RuleSet* rule_set,
    ContainerNode* scope) {
  if (!rule_set) {
    return nullptr;
  }

  MatchResult match_result;
  ElementRuleCollector collector(state.ElementContext(), StyleRecalcContext(),
                                 selector_filter_, match_result,
                                 state.InsideLink());
  collector.SetMatchingRulesFromNoStyleSheet(true);
  collector.SetMode(SelectorChecker::kCollectingStyleRules);
  rule_set->CompactRulesIfNeeded();
  RuleSetGroup rule_set_group(/*rule_set_group_index=*/0u);
  rule_set_group.AddRuleSet(rule_set);
  collector.CollectMatchingRules(MatchRequest(rule_set_group, scope),
                                 /*part_names=*/nullptr);
  collector.SortAndTransferMatchedRules(
      CascadeOrigin::kAuthor, /*is_vtt_embedded_style=*/false, tracker_);
  collector.SetMatchingRulesFromNoStyleSheet(false);

  return collector.MatchedStyleRuleList();
}

// Font properties are also handled by FontStyleResolver outside the main
// thread. If you add/remove properties here, make sure they are also properly
// handled by FontStyleResolver.
Font* StyleResolver::ComputeFont(Element& element,
                                 const ComputedStyle& style,
                                 const CSSPropertyValueSet& property_set) {
  static const CSSProperty* properties[6] = {
      &GetCSSPropertyFontSize(),        &GetCSSPropertyFontFamily(),
      &GetCSSPropertyFontStretch(),     &GetCSSPropertyFontStyle(),
      &GetCSSPropertyFontVariantCaps(), &GetCSSPropertyFontWeight(),
  };

  // TODO(timloh): This is weird, the style is being used as its own parent
  StyleResolverState state(GetDocument(), element,
                           nullptr /* StyleRecalcContext */,
                           StyleRequest(&style));
  GetDocument().GetStyleEngine().UpdateViewportSize();
  state.CreateNewClonedStyle(style);
  if (const ComputedStyle* parent_style = element.GetComputedStyle()) {
    state.SetParentStyle(*parent_style);
  }

  for (const CSSProperty* property : properties) {
    // TODO(futhark): If we start supporting fonts on ShadowRoot.fonts in
    // addition to Document.fonts, we need to pass the correct TreeScope instead
    // of GetDocument() in the EnsureScopedValue below.
    StyleBuilder::ApplyProperty(
        *property, state,
        property_set.GetPropertyCSSValue(property->PropertyID())
            ->EnsureScopedValue(&GetDocument()));
  }
  state.UpdateFont();
  const ComputedStyle* font_style = state.TakeStyle();
  return font_style->GetFont();
}

void StyleResolver::UpdateMediaType() {
  if (LocalFrameView* view = GetDocument().View()) {
    bool was_print = print_media_type_;
    print_media_type_ =
        EqualIgnoringAsciiCase(view->MediaType(), media_type_names::kPrint);
    if (was_print != print_media_type_) {
      matched_properties_cache_.ClearViewportDependent();
    }
  }
}

void StyleResolver::Trace(Visitor* visitor) const {
  visitor->Trace(matched_properties_cache_);
  visitor->Trace(initial_style_);
  visitor->Trace(selector_filter_);
  visitor->Trace(document_);
  visitor->Trace(tracker_);
  visitor->Trace(media_controls_cache_key_);
  visitor->Trace(media_controls_cached_rule_set_group_);
}

bool StyleResolver::IsForcedColorsModeEnabled() const {
  return GetDocument().InForcedColorsMode();
}

// Expand inherited visited properties at link boundaries.
//
// This expansion normally happens cascade-time (see ExpandCascade),
// but for performance reasons we only do this when we're inside a link.
// This causes problems when inheriting colors (or other affected properties)
// into a link, since the visited color fields weren't expanded higher up in
// the ancestor chain. We must expand for both visited and unvisited links so
// that computed visited slots do not depend on :visited state (e.g. for CSS
// transition equality).
void StyleResolver::ExpandInheritedVisitedProperties(
    StyleResolverState& state) {
  if (state.ParentStyle() &&
      state.ParentStyle()->InsideLink() == EInsideLink::kNotInsideLink &&
      state.InsideLink() != EInsideLink::kNotInsideLink) {
    state.StyleBuilder().SetInternalVisitedColor(state.StyleBuilder().Color());
    state.StyleBuilder().SetInternalVisitedCaretColor(
        state.StyleBuilder().CaretColor());
    state.StyleBuilder().SetInternalVisitedFillPaint(
        state.StyleBuilder().FillPaint());
    state.StyleBuilder().SetInternalVisitedStrokePaint(
        state.StyleBuilder().StrokePaint());
    state.StyleBuilder().SetInternalVisitedTextEmphasisColor(
        state.StyleBuilder().TextEmphasisColor());
    state.StyleBuilder().SetInternalVisitedTextFillColor(
        state.StyleBuilder().TextFillColor());
    state.StyleBuilder().SetInternalVisitedTextStrokeColor(
        state.StyleBuilder().TextStrokeColor());
  }
}

ComputedStyleBuilder StyleResolver::CreateAnonymousStyleBuilderWithDisplay(
    const ComputedStyle& parent_style,
    EDisplay display) {
  ComputedStyleBuilder builder(InitialStyle(), parent_style);
  builder.SetUnicodeBidi(parent_style.GetUnicodeBidi());
  builder.SetBaseTextDecorationData(parent_style.AppliedTextDecorationData());
  builder.SetDisplay(display);
  return builder;
}

const ComputedStyle& StyleResolver::CreateAnonymousStyleWithDisplay(
    const ComputedStyle& parent_style,
    EDisplay display) {
  return *CreateAnonymousStyleBuilderWithDisplay(parent_style, display)
              .TakeStyle();
}

const ComputedStyle* StyleResolver::CreateInheritedDisplayContentsStyleIfNeeded(
    const ComputedStyle& parent_style,
    const ComputedStyle& layout_parent_style) {
  if (parent_style.InheritedEqual(layout_parent_style)) {
    return nullptr;
  }
  return &CreateAnonymousStyleWithDisplay(parent_style, EDisplay::kInline);
}

#define PROPAGATE_FROM(source, getter, setter, initial) \
  PROPAGATE_VALUE(source ? source->getter() : initial, getter, setter);

#define PROPAGATE_VALUE(value, getter, setter)            \
  if ((new_viewport_style_builder.getter()) != (value)) { \
    new_viewport_style_builder.setter(value);             \
    changed = true;                                       \
  }

namespace {

bool PropagateScrollSnapStyleToViewport(
    Document& document,
    const ComputedStyle* document_element_style,
    ComputedStyleBuilder& new_viewport_style_builder) {
  bool changed = false;
  // We only propagate the properties related to snap container since viewport
  // defining element cannot be a snap area.
  PROPAGATE_FROM(document_element_style, GetScrollSnapType, SetScrollSnapType,
                 cc::ScrollSnapType());
  PROPAGATE_FROM(document_element_style, ScrollPaddingTop, SetScrollPaddingTop,
                 Length());
  PROPAGATE_FROM(document_element_style, ScrollPaddingRight,
                 SetScrollPaddingRight, Length());
  PROPAGATE_FROM(document_element_style, ScrollPaddingBottom,
                 SetScrollPaddingBottom, Length());
  PROPAGATE_FROM(document_element_style, ScrollPaddingLeft,
                 SetScrollPaddingLeft, Length());

  return changed;
}

}  // namespace

bool StyleResolver::ShouldStopBodyPropagation(const Element& body_or_html) {
  DCHECK(!body_or_html.NeedsReattachLayoutTree())
      << "This method relies on LayoutObject to be attached and up-to-date";
  DCHECK(IsA<HTMLBodyElement>(body_or_html) ||
         IsA<HTMLHtmlElement>(body_or_html));
  LayoutObject* layout_object = body_or_html.GetLayoutObject();
  if (!layout_object) {
    return true;
  }
  bool contained = layout_object->ShouldApplyAnyContainment();
  if (contained) {
    UseCounter::Count(GetDocument(), IsA<HTMLHtmlElement>(body_or_html)
                                         ? WebFeature::kHTMLRootContained
                                         : WebFeature::kHTMLBodyContained);
  }
  DCHECK_EQ(contained,
            layout_object->Style().ShouldApplyAnyContainment(body_or_html))
      << "Applied containment must give the same result from LayoutObject and "
         "ComputedStyle";
  return contained;
}

void StyleResolver::PropagateStyleToViewport() {
  DCHECK(GetDocument().InStyleRecalc());
  Element* document_element = GetDocument().documentElement();
  const ComputedStyle* document_element_style =
      document_element && document_element->GetLayoutObject()
          ? document_element->GetComputedStyle()
          : nullptr;
  const ComputedStyle* body_style = nullptr;
  if (HTMLBodyElement* body = GetDocument().FirstBodyElement()) {
    if (!ShouldStopBodyPropagation(*document_element) &&
        !ShouldStopBodyPropagation(*body)) {
      body_style = body->GetComputedStyle();
    }
  }

  const ComputedStyle& viewport_style = GetDocument().GetLayoutView()->Style();
  ComputedStyleBuilder new_viewport_style_builder(viewport_style);
  bool changed = false;
  bool update_scrollbar_style = false;

  // Writing mode and direction
  {
    const ComputedStyle* direction_style =
        body_style ? body_style : document_element_style;
    PROPAGATE_FROM(direction_style, GetWritingMode, SetWritingMode,
                   WritingMode::kHorizontalTb);
    PROPAGATE_FROM(direction_style, Direction, SetDirection,
                   TextDirection::kLtr);
  }

  // Background
  {
    const ComputedStyle* background_style = document_element_style;
    // http://www.w3.org/TR/css3-background/#body-background
    // <html> root element with no background steals background from its first
    // <body> child.
    // Also see LayoutBoxModelObject::BackgroundTransfersToView()
    if (body_style && !background_style->HasBackground()) {
      background_style = body_style;
    }

    Color background_color = Color::kTransparent;
    FillLayer background_layers(EFillLayerType::kBackground, true);
    EImageRendering image_rendering = EImageRendering::kAuto;
    if (background_style) {
      // CSS Image Animation intentionally not support propagation from body
      // https://drafts.csswg.org/css-image-animation-1/#image-animation
      if (document_element_style && document_element_style->ImageAnimation() !=
                                        ImageAnimationEnum::kNormal) {
        new_viewport_style_builder.SetImageAnimation(
            document_element_style->ImageAnimation());
        changed = true;
      }
      background_color = background_style->VisitedDependentColor(
          GetCSSPropertyBackgroundColor());
      background_layers = background_style->BackgroundLayers();
      for (auto* current_layer = &background_layers; current_layer;
           current_layer = current_layer->Next()) {
        // http://www.w3.org/TR/css3-background/#root-background
        // The root element background always have painting area of the whole
        // canvas.
        current_layer->SetClip(EFillBox::kBorder);

        // The root element doesn't scroll. It always propagates its layout
        // overflow to the viewport. Positioning background against either box
        // is equivalent to positioning against the scrolled box of the
        // viewport.
        if (current_layer->Attachment() == EFillAttachment::kScroll) {
          current_layer->SetAttachment(EFillAttachment::kLocal);
        }
      }
      image_rendering = background_style->ImageRendering();
    }

    if (viewport_style.VisitedDependentColor(GetCSSPropertyBackgroundColor()) !=
            background_color ||
        viewport_style.BackgroundLayers() != background_layers ||
        viewport_style.ImageRendering() != image_rendering) {
      changed = true;
      new_viewport_style_builder.SetBackgroundColor(
          StyleColor(background_color));
      new_viewport_style_builder.AccessBackgroundLayers() = background_layers;
      new_viewport_style_builder.SetImageRendering(image_rendering);
    }

    // https://github.com/w3c/csswg-drafts/issues/6307
    // In forced colors mode, the internal forced background color is
    // propagated from the root element to the viewport.
    if (IsForcedColorsModeEnabled()) {
      Color internal_forced_background_color =
          document_element_style
              ? document_element_style->VisitedDependentColor(
                    GetCSSPropertyInternalForcedBackgroundColor())
              : Color::kTransparent;
      if (viewport_style.VisitedDependentColor(
              GetCSSPropertyInternalForcedBackgroundColor()) !=
          internal_forced_background_color) {
        changed = true;
        new_viewport_style_builder.SetInternalForcedBackgroundColor(
            StyleColor(internal_forced_background_color));
      }
    }
  }

  // Overflow
  {
    const ComputedStyle* overflow_style = document_element_style;
    if (body_style) {
      if (document_element_style->IsOverflowVisibleAlongBothAxes()) {
        overflow_style = body_style;
      } else if (body_style->IsScrollContainer()) {
        // The body element has its own scrolling box, independent from the
        // viewport.  This is a bit of a weird edge case in the CSS spec that
        // we might want to try to eliminate some day (e.g. for
        // ScrollTopLeftInterop - see http://crbug.com/157855).
        UseCounter::Count(GetDocument(),
                          WebFeature::kBodyScrollsInAdditionToViewport);
      }
    }

    // TODO(954423): overscroll-behavior (and most likely overflow-anchor)
    // should be propagated from the document element and not the viewport
    // defining element.
    const ComputedStyle* overscroll_behavior_style =
        RuntimeEnabledFeatures::PropagateOverscrollBehaviorFromRootEnabled()
            ? document_element_style
            : overflow_style;
    PROPAGATE_FROM(overscroll_behavior_style, OverscrollBehaviorX,
                   SetOverscrollBehaviorX, EOverscrollBehavior::kAuto);
    PROPAGATE_FROM(overscroll_behavior_style, OverscrollBehaviorY,
                   SetOverscrollBehaviorY, EOverscrollBehavior::kAuto);

    // Counts any time overscroll behavior break if we change its viewport
    // propagation logic. Overscroll behavior only breaks if the body style
    // (i.e. non-document style) was propagated to the viewport and the
    // body style has a different overscroll behavior from the document one.
    // TODO(954423): Remove once propagation logic change is complete.
    if (document_element_style && overflow_style &&
        overflow_style != document_element_style) {
      EOverscrollBehavior document_x =
          document_element_style->OverscrollBehaviorX();
      EOverscrollBehavior document_y =
          document_element_style->OverscrollBehaviorY();
      EOverscrollBehavior body_x = overflow_style->OverscrollBehaviorX();
      EOverscrollBehavior body_y = overflow_style->OverscrollBehaviorY();
      // Document style is auto but body is not: fixing crbug.com/954423 might
      // break the page.
      if ((document_x == EOverscrollBehavior::kAuto && document_x != body_x) ||
          (document_y == EOverscrollBehavior::kAuto && document_y != body_y)) {
        UseCounter::Count(GetDocument(),
                          WebFeature::kOversrollBehaviorOnViewportBreaks);
      }
      // Body style is auto but document is not: currently we are showing the
      // wrong behavior, and fixing crbug.com/954423 gives the correct behavior.
      if ((body_x == EOverscrollBehavior::kAuto && document_x != body_x) ||
          (body_y == EOverscrollBehavior::kAuto && document_y != body_y)) {
        UseCounter::Count(GetDocument(),
                          WebFeature::kOverscrollBehaviorWillBeFixed);
      }
    }

    if (overscroll_behavior_style) {
      if (GetDocument().IsInOutermostMainFrame()) {
        using OverscrollBehaviorType = cc::OverscrollBehavior::Type;
        GetDocument().GetPage()->GetChromeClient().SetOverscrollBehavior(
            *GetDocument().GetFrame(),
            cc::OverscrollBehavior(
                static_cast<OverscrollBehaviorType>(
                    overscroll_behavior_style->OverscrollBehaviorX()),
                static_cast<OverscrollBehaviorType>(
                    overscroll_behavior_style->OverscrollBehaviorY())));
      }
    }

    EOverflow overflow_x = EOverflow::kAuto;
    EOverflow overflow_y = EOverflow::kAuto;
    EOverflowAnchor overflow_anchor = EOverflowAnchor::kAuto;

    if (overflow_style) {
      overflow_x = overflow_style->OverflowX();
      overflow_y = overflow_style->OverflowY();
      overflow_anchor = overflow_style->OverflowAnchor();
      // Visible overflow on the viewport is meaningless, and the spec says to
      // treat it as 'auto'. The spec also says to treat 'clip' as 'hidden'.
      if (overflow_x == EOverflow::kVisible) {
        overflow_x = EOverflow::kAuto;
      } else if (overflow_x == EOverflow::kClip) {
        overflow_x = EOverflow::kHidden;
      }
      if (overflow_y == EOverflow::kVisible) {
        overflow_y = EOverflow::kAuto;
      } else if (overflow_y == EOverflow::kClip) {
        overflow_y = EOverflow::kHidden;
      }
      if (overflow_anchor == EOverflowAnchor::kVisible) {
        overflow_anchor = EOverflowAnchor::kAuto;
      }

      if (overflow_style->HasCustomScrollbarStyle(document_element)) {
        update_scrollbar_style = true;
      }
    }

    PROPAGATE_VALUE(overflow_x, OverflowX, SetOverflowX)
    PROPAGATE_VALUE(overflow_y, OverflowY, SetOverflowY)
    PROPAGATE_VALUE(overflow_anchor, OverflowAnchor, SetOverflowAnchor);
  }

  // Color
  {
    Color color = StyleColor(CSSValueID::kCanvastext).GetColor();
    if (document_element_style) {
      color =
          document_element_style->VisitedDependentColor(GetCSSPropertyColor());
    }
    if (viewport_style.VisitedDependentColor(GetCSSPropertyColor()) != color) {
      changed = true;
      new_viewport_style_builder.SetColor(StyleColor(color));
    }
  }

  // Misc
  {
    PROPAGATE_FROM(document_element_style, EffectiveTouchAction,
                   SetEffectiveTouchAction, TouchAction::kAuto);
    PROPAGATE_FROM(document_element_style, GetScrollBehavior, SetScrollBehavior,
                   mojom::blink::ScrollBehavior::kAuto);
    PROPAGATE_FROM(document_element_style, DarkColorScheme, SetDarkColorScheme,
                   false);
    PROPAGATE_FROM(document_element_style, ColorSchemeForced,
                   SetColorSchemeForced, false);
    PROPAGATE_FROM(document_element_style, ScrollbarGutter, SetScrollbarGutter,
                   kScrollbarGutterAuto);
    PROPAGATE_FROM(document_element_style, ScrollbarWidth, SetScrollbarWidth,
                   EScrollbarWidth::kAuto);
    PROPAGATE_FROM(document_element_style, ScrollbarColor, SetScrollbarColor,
                   nullptr);
    PROPAGATE_FROM(document_element_style, ForcedColorAdjust,
                   SetForcedColorAdjust, EForcedColorAdjust::kAuto);
    PROPAGATE_FROM(document_element_style, ColorSchemeFlagsIsNormal,
                   SetColorSchemeFlagsIsNormal, false);
    PROPAGATE_FROM(document_element_style, ScrollAxisLock, SetScrollAxisLock,
                   EScrollAxisLock::kAuto);
  }

  changed |= PropagateScrollSnapStyleToViewport(
      GetDocument(), document_element_style, new_viewport_style_builder);

  if (changed) {
    new_viewport_style_builder.UpdateFontOrientation();
    FontBuilder(&GetDocument()).CreateInitialFont(new_viewport_style_builder);
  }
  if (changed || update_scrollbar_style) {
    GetDocument().GetLayoutView()->SetStyle(
        *new_viewport_style_builder.TakeStyle());
  }
}
#undef PROPAGATE_VALUE
#undef PROPAGATE_FROM

static Font* ComputeInitialLetterFont(const ComputedStyle& style,
                                      const ComputedStyle& paragraph_style) {
  const StyleInitialLetter& initial_letter = style.InitialLetter();
  DCHECK(!initial_letter.IsNormal());
  Font* font = style.GetFont();

  const FontMetrics& metrics = font->PrimaryFont()->GetFontMetrics();
  const float cap_height = metrics.CapHeight();
  const float line_height = paragraph_style.ComputedLineHeight();
  const float cap_height_of_para =
      paragraph_style.GetFont()->PrimaryFont()->GetFontMetrics().CapHeight();

  // See https://drafts.csswg.org/css-inline/#sizing-initial-letter
  const float desired_cap_height =
      line_height * (initial_letter.Size() - 1) + cap_height_of_para;
  float adjusted_font_size =
      desired_cap_height * style.ComputedFontSize() / cap_height;

  FontDescription adjusted_font_description = style.GetFontDescription();
  adjusted_font_description.SetComputedSize(adjusted_font_size);
  adjusted_font_description.SetSpecifiedSize(adjusted_font_size);
  while (adjusted_font_size > 1) {
    Font* actual_font = MakeGarbageCollected<Font>(adjusted_font_description,
                                                   font->GetFontSelector());
    const float actual_cap_height =
        actual_font->PrimaryFont()->GetFontMetrics().CapHeight();
    if (actual_cap_height <= desired_cap_height) {
      return actual_font;
    }
    --adjusted_font_size;
    adjusted_font_description.SetComputedSize(adjusted_font_size);
    adjusted_font_description.SetSpecifiedSize(adjusted_font_size);
  }
  return font;
}

// https://drafts.csswg.org/css-inline/#initial-letter-layout
// 7.5.1. Properties Applying to Initial Letters
// All properties that apply to an inline box also apply to an inline initial
// letter except for
//  * vertical-align and its sub-properties
//  * font-size,
//  * line-height,
//  * text-edge
//  * inline-sizing.
// Additionally, all of the sizing properties and box-sizing also apply to
// initial letters (see [css-sizing-3]).
const ComputedStyle& StyleResolver::StyleForInitialLetterText(
    const ComputedStyle& initial_letter_box_style,
    const ComputedStyle& paragraph_style) {
  DCHECK(paragraph_style.InitialLetter().IsNormal());
  DCHECK(!initial_letter_box_style.InitialLetter().IsNormal());
  ComputedStyleBuilder builder =
      CreateComputedStyleBuilderInheritingFrom(initial_letter_box_style);
  builder.SetFont(
      ComputeInitialLetterFont(initial_letter_box_style, paragraph_style));
  builder.SetLineHeight(Length::Fixed(builder.FontHeight()));
  builder.SetVerticalAlign(EVerticalAlign::kBaseline);
  builder.SetBaseTextDecorationData(
      initial_letter_box_style.AppliedTextDecorationData());
  builder.SetStyleType(initial_letter_box_style.StyleType());
  return *builder.TakeStyle();
}

StyleRulePositionTry* StyleResolver::ResolvePositionTryRule(
    const TreeScope* tree_scope,
    AtomicString position_try_name) {
  if (!tree_scope) {
    tree_scope = &GetDocument();
  }

  StyleRulePositionTry* position_try_rule = nullptr;
  for (; tree_scope; tree_scope = tree_scope->ParentTreeScope()) {
    if (ScopedStyleResolver* resolver = tree_scope->GetScopedStyleResolver()) {
      position_try_rule = resolver->PositionTryForName(position_try_name);
      if (position_try_rule) {
        break;
      }
    }
  }

  // Try UA rules if no author rule matches
  if (!position_try_rule) {
    for (const CascadeLayered<StyleRulePositionTry>& rule :
         CSSDefaultStyleSheets::Instance()
             .DefaultHtmlStyle()
             ->PositionTryRules()) {
      if (position_try_name == rule.value->Name()) {
        position_try_rule = rule.value;
        break;
      }
    }
  }

  return position_try_rule;
}

}  // namespace blink
