/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2003, 2004, 2005, 2006, 2007, 2008, 2009, 2010, 2011 Apple Inc.
 * All rights reserved.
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

#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"

#include "base/no_destructor.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/animation/css/css_animations.h"
#include "third_party/blink/renderer/core/css/css_crossfade_value.h"
#include "third_party/blink/renderer/core/css/css_gradient_value.h"
#include "third_party/blink/renderer/core/css/css_identifier_value.h"
#include "third_party/blink/renderer/core/css/css_image_set_value.h"
#include "third_party/blink/renderer/core/css/css_image_value.h"
#include "third_party/blink/renderer/core/css/css_light_dark_value_pair.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/css_uri_value.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/style_color.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/highlight/highlight_pseudo_element.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/style/computed_style.h"

namespace blink {

namespace {

bool MayReturnNullRenderingStyleForPseudoElement(
    PseudoId pseudo_id,
    const ComputedStyle* parent_style) {
  switch (pseudo_id) {
    // We always create styles for ::column pseudo-elements to collect
    // pseudo-element styles even if there are no matched properties.
    // E.g. if we only have ::column::scroll-marker {} rule, we need to create
    // a style for ::column.
    case kPseudoIdColumn: {
      return false;
    }
    // We always create styles for ::scroll-marker-group pseudo-elements
    // if there is 'scroll-marker-group' property specified on the parent.
    case kPseudoIdScrollMarkerGroup: {
      CHECK(parent_style);
      return parent_style->ScrollMarkerGroupNone();
    }
    default:
      return true;
  }
}

Element* ComputeStyledElement(const StyleRequest& style_request,
                              Element& element) {
  Element* styled_element = style_request.styled_element;
  if (!styled_element) {
    styled_element = &element;
  }
  if (style_request.IsPseudoStyleRequest()) {
    if (IsHighlightPseudoElement(style_request.pseudo_id)) {
      return HighlightPseudoElement::FindTarget(*styled_element, style_request);
    }
    styled_element = styled_element->GetStyledPseudoElement(
        style_request.pseudo_id, style_request.pseudo_argument);
  }
  return styled_element;
}

// image(transparent) is used to substitute 'none' inside light-dark() image
// values per CSS Color 5.
// https://drafts.csswg.org/css-color-5/#valdef-light-dark-none
cssvalue::CSSColorImageValue& TransparentImage() {
  static base::NoDestructor<Persistent<cssvalue::CSSColorImageValue>> image(
      MakeGarbageCollected<cssvalue::CSSColorImageValue>(
          CSSIdentifierValue::Create(CSSValueID::kTransparent)));
  CHECK(IsMainThread());
  return **image;
}

bool IsNoneValue(const CSSValue& value) {
  const auto* ident = DynamicTo<CSSIdentifierValue>(value);
  return ident && ident->GetValueID() == CSSValueID::kNone;
}

}  // namespace

StyleResolverState::StyleResolverState(
    Document& document,
    Element& element,
    const StyleRecalcContext* style_recalc_context,
    const StyleRequest& style_request)
    : element_context_(element),
      style_recalc_context_(style_recalc_context),
      document_(&document),
      css_to_length_conversion_data_(&element),
      parent_style_(style_request.parent_override),
      layout_parent_style_(style_request.layout_parent_override),
      old_style_(style_recalc_context ? style_recalc_context->old_style
                                      : nullptr),
      pseudo_request_type_(style_request.type),
      font_builder_(&document),
      styled_element_(ComputeStyledElement(style_request, element)),
      element_style_resources_(
          GetStyledElement() ? *GetStyledElement() : GetElement(),
          document.DevicePixelRatio()),
      pseudo_id_(style_request.pseudo_id),
      originating_element_style_(style_request.originating_element_style),
      is_for_highlight_(
          IsHighlightPseudoElement(style_request.IsPseudoStyleRequest()
                                       ? style_request.pseudo_id
                                       : element.GetPseudoIdForStyling())),
      can_trigger_animations_(style_request.can_trigger_animations) {
  DCHECK(!!parent_style_ == !!layout_parent_style_);

  if (is_for_highlight_) {
    DCHECK(originating_element_style_);
  } else {
    if (!parent_style_) {
      parent_style_ = element_context_.ParentStyle();
    }
    if (!layout_parent_style_) {
      layout_parent_style_ = element_context_.LayoutParentStyle();
    }
  }

  if (!layout_parent_style_) {
    layout_parent_style_ = parent_style_;
  }

  DCHECK(document.IsActive());
}

StyleResolverState::~StyleResolverState() {
  // For performance reasons, explicitly clear HeapVectors and
  // HeapHashMaps to avoid giving a pressure on Oilpan's GC.
  animation_update_.Clear();
}

bool StyleResolverState::CanExposeSystemAccentColor() const {
  return GetDocument().IsInWebAppScope() && GetDocument().IsInitialProfile();
}

ColorThemeInfo StyleResolverState::GetColorThemeInfo() const {
  const mojom::blink::ColorScheme color_scheme =
      StyleBuilder().UsedColorScheme();
  return {
      .color_provider = GetDocument().GetColorProviderForPainting(color_scheme),
      .color_scheme = color_scheme,
      .in_forced_colors = GetDocument().InForcedColorsMode(),
      .accent_color = StyleBuilder().ResolveMirroredAccentColor(color_scheme),
      .can_expose_system_accent_color = CanExposeSystemAccentColor()};
}

bool StyleResolverState::IsInheritedForUnset(
    const CSSProperty& property) const {
  return property.IsInherited() || IsForHighlight();
}

EInsideLink StyleResolverState::InsideLink() const {
  if (inside_link_.has_value()) {
    return *inside_link_;
  }
  if (ParentStyle()) {
    inside_link_ = ParentStyle()->InsideLink();
  } else {
    inside_link_ = EInsideLink::kNotInsideLink;
  }
  if (!IsForPseudoElement() && GetElement().IsLink()) {
    inside_link_ = ElementLinkState();
  } else if (IsForHighlight()) {
    // Highlight pseudo-elements acquire the link status of the originating
    // element. Note that highlight pseudo-elements do not *inherit* from
    // the originating element [1], and therefore ParentStyle()->InsideLink()
    // would otherwise always be kNotInsideLink.
    //
    // [1] https://drafts.csswg.org/css-pseudo-4/#highlight-cascade
    inside_link_ = ElementLinkState();
  }
  if (*inside_link_ == EInsideLink::kInsideVisitedLink && IsInCanvasSubtree()) {
    inside_link_ = EInsideLink::kInsideUnvisitedLink;
  }
  return *inside_link_;
}

bool StyleResolverState::IsInCanvasSubtree() const {
  return (ParentStyle() && ParentStyle()->IsInCanvasSubtree()) ||
         (OriginatingElementStyle() &&
          OriginatingElementStyle()->IsInCanvasSubtree()) ||
         IsA<HTMLCanvasElement>(ParentElement()) ||
         (IsForPseudoElement() && IsA<HTMLCanvasElement>(GetElement()));
}

const ComputedStyle* StyleResolverState::TakeStyle() {
  if (had_no_matched_properties_ &&
      MayReturnNullRenderingStyleForPseudoElement(
          element_context_.GetElement().GetPseudoIdForStyling(),
          parent_style_) &&
      pseudo_request_type_ == StyleRequest::kForRenderer) {
    return nullptr;
  }
  return style_builder_->TakeStyle();
}

const ComputedStyle* StyleResolverState::CloneStyle() const {
  if (had_no_matched_properties_ &&
      pseudo_request_type_ == StyleRequest::kForRenderer) {
    return nullptr;
  }
  return style_builder_->CloneStyle();
}

void StyleResolverState::UpdateLengthConversionData() const {
  if (!style_builder_) [[unlikely]] {
    css_to_length_conversion_data_dirty_ = false;
    element_style_resources_.UpdateLengthConversionData(
        &css_to_length_conversion_data_);
    return;
  }
  css_to_length_conversion_data_ = CSSToLengthConversionData(
      *style_builder_, ParentStyle(), RootElementStyle(),
      {
          .viewport_size = GetDocument().GetStyleEngine().GetViewportSize(),
          .container_sizes =
              CSSToLengthConversionData::ContainerSizes(ContainerUnitContext()),
          .anchor_data = CSSToLengthConversionData::AnchorData(
              GetAnchorEvaluator(), StyleBuilder().GetDefaultAnchorData(),
              StyleBuilder().PositionAreaOffsets()),
          .zoom = StyleBuilder().EffectiveZoom(),
          .flags = &length_conversion_flags_,
          .element = &GetElement(),
      });
  if (should_update_line_height_) {
    css_to_length_conversion_data_.SetLineHeightSize(
        CSSToLengthConversionData::LineHeightSize(
            style_builder_->GetFontSizeStyle(),
            GetDocument().documentElement()->GetComputedStyle()));
    should_update_line_height_ = false;
  }
  css_to_length_conversion_data_dirty_ = false;
  element_style_resources_.UpdateLengthConversionData(
      &css_to_length_conversion_data_);
}

CSSToLengthConversionData StyleResolverState::UnzoomedLengthConversionData(
    const FontSizeStyle& font_size_style) {
  const ComputedStyle* root_font_style = RootElementStyle();
  return CSSToLengthConversionData(
      StyleBuilder().GetWritingMode(),
      CSSToLengthConversionData::FontSizes(font_size_style, root_font_style),
      CSSToLengthConversionData::LineHeightSize(
          ParentStyle() ? ParentStyle()->GetFontSizeStyle()
                        : style_builder_->GetFontSizeStyle(),
          root_font_style),
      {
          .viewport_size = CSSToLengthConversionData::ViewportSize(
              GetDocument().GetLayoutView()),
          .container_sizes =
              CSSToLengthConversionData::ContainerSizes(ContainerUnitContext()),
          .anchor_data = CSSToLengthConversionData::AnchorData(
              GetAnchorEvaluator(), StyleBuilder().GetDefaultAnchorData(),
              StyleBuilder().PositionAreaOffsets()),
          .flags = &length_conversion_flags_,
          .element = &GetElement(),
      });
}

CSSToLengthConversionData StyleResolverState::FontSizeConversionData() {
  return UnzoomedLengthConversionData(ParentStyle()->GetFontSizeStyle());
}

CSSToLengthConversionData StyleResolverState::UnzoomedLengthConversionData() {
  return UnzoomedLengthConversionData(style_builder_->GetFontSizeStyle());
}

Element* StyleResolverState::ContainerUnitContext() const {
  // StyleRecalcContext caches the closest ancestor size_container candidate.
  // If that is not available, use the closest flat tree ancestor as the start
  // candidate to search from.
  return style_recalc_context_ ? style_recalc_context_->size_container
                               : FlatTreeTraversal::ParentElement(GetElement());
}

AnchorEvaluator* StyleResolverState::GetAnchorEvaluator() const {
  // We only have a non-null AnchorEvaluator when we are in an interleaved style
  // recalc for anchor positioning.
  return style_recalc_context_ ? style_recalc_context_->anchor_evaluator
                               : nullptr;
}

void StyleResolverState::SetParentStyle(const ComputedStyle& parent_style) {
  parent_style_ = &parent_style;
  if (style_builder_) {
    // Need to update conversion data for 'lh' units.
    InvalidateLengthConversionData();
  }
}

void StyleResolverState::EnsureParentStyle() {
  if (!ParentStyle()) {
    SetParentStyle(StyleResolver(GetDocument()).InitialStyleForElement());
    SetLayoutParentStyle(ParentStyle());
  }
}

void StyleResolverState::SetLayoutParentStyle(
    const ComputedStyle* parent_style) {
  layout_parent_style_ = parent_style;
}

void StyleResolverState::LoadPendingResources() {
  if (!element_style_resources_.HasPendingResources()) {
    return;
  }
  if (pseudo_request_type_ == StyleRequest::kForComputedStyle ||
      (ParentStyle() && ParentStyle()->IsEnsuredInDisplayNone())) {
    return;
  }
  if (StyleBuilder().Display() == EDisplay::kNone && GetStyledElement() &&
      !GetStyledElement()->LayoutObjectIsNeeded(
          style_builder_->GetDisplayStyle())) {
    // Don't load resources for display:none elements unless we are animating
    // display. If we are animating display, we might otherwise have ended up
    // caching a base style with pending images.
    Element* animating_element = GetAnimatingElement();
    if (!animating_element || !CSSAnimations::IsAnimatingDisplayProperty(
                                  animating_element->GetElementAnimations())) {
      // A default-styled <area> has no box, but its cursor applies while
      // hovering the region of the <img> that uses its <map>. Its other
      // resources are never rendered.
      if (IsA<HTMLAreaElement>(GetStyledElement())) {
        element_style_resources_.LoadPendingCursorImages(
            StyleBuilder(), CssToLengthConversionData());
      }
      return;
    }
  }

  if (StyleBuilder().StyleType() == kPseudoIdSearchText ||
      StyleBuilder().StyleType() == kPseudoIdTargetText) {
    // Do not load any resources for these pseudos, since that could leak text
    // content to external stylesheets.
    return;
  }

  element_style_resources_.LoadPendingResources(StyleBuilder(),
                                                CssToLengthConversionData());
}

StyleImage* StyleResolverState::GetStyleImage(CSSPropertyID property_id,
                                              const CSSValue& value) {
  const CSSValue& resolved_value = ResolveGradients(value);
  if (property_id == CSSPropertyID::kMaskImage) {
    // Local mask-image references resolve against the element's
    // OriginatingTreeScope() in ElementStyleResources::LoadMaskSource(), so
    // the resulting style cannot be cached in the MatchedPropertiesCache.
    if (const auto* image_value = DynamicTo<CSSImageValue>(resolved_value);
        image_value && image_value->IsLocal(GetDocument())) {
      SetHasTreeScopedReference();
    }
  }
  return element_style_resources_.GetStyleImage(property_id, resolved_value);
}

SVGResource* StyleResolverState::GetSVGResource(
    CSSPropertyID property_id,
    const cssvalue::CSSURIValue& value) {
  SVGResource* resource =
      element_style_resources_.GetSVGResourceFromValue(property_id, value);
  if (resource && value.IsLocal(GetDocument())) {
    SetHasTreeScopedReference();
  }
  return resource;
}

const FontDescription& StyleResolverState::ParentFontDescription() const {
  return parent_style_->GetFontDescription();
}

void StyleResolverState::SetZoom(float f) {
  float parent_effective_zoom = ParentStyle()
                                    ? ParentStyle()->EffectiveZoom()
                                    : ComputedStyleInitialValues::InitialZoom();

  StyleBuilder().SetZoom(f);

  if (f != 1.f) {
    GetDocument().CountUse(WebFeature::kCascadedCSSZoomNotEqualToOne);
  }

  if (StyleBuilder().SetEffectiveZoom(parent_effective_zoom * f)) {
    font_builder_.DidChangeEffectiveZoom();
  }
}

void StyleResolverState::SetEffectiveZoom(float f) {
  if (StyleBuilder().SetEffectiveZoom(f)) {
    font_builder_.DidChangeEffectiveZoom();
  }
}

void StyleResolverState::SetWritingMode(WritingMode new_writing_mode) {
  if (StyleBuilder().GetWritingMode() == new_writing_mode) {
    return;
  }
  StyleBuilder().SetWritingMode(new_writing_mode);
  InvalidateLengthConversionData();
  font_builder_.DidChangeWritingMode();
}

void StyleResolverState::SetTextSizeAdjust(
    TextSizeAdjust new_text_size_adjust) {
  if (StyleBuilder().GetTextSizeAdjust() == new_text_size_adjust) {
    return;
  }

  if (!new_text_size_adjust.IsAuto()) {
    GetDocument().CountUse(WebFeature::kTextSizeAdjustNotAuto);
    if (new_text_size_adjust.Multiplier() != 1.f) {
      GetDocument().CountUse(WebFeature::kTextSizeAdjustPercentNot100);
    }
  }

  StyleBuilder().SetTextSizeAdjust(new_text_size_adjust);

  // text-size-adjust affects font-size during style building.
  InvalidateLengthConversionData();
  font_builder_.DidChangeTextSizeAdjust();
}

void StyleResolverState::SetTextOrientation(ETextOrientation text_orientation) {
  if (StyleBuilder().GetTextOrientation() != text_orientation) {
    StyleBuilder().SetTextOrientation(text_orientation);
    font_builder_.DidChangeTextOrientation();
  }
}

void StyleResolverState::SetPositionAnchor(
    const StylePositionAnchor& position_anchor) {
  if (StyleBuilder().PositionAnchor() == position_anchor) {
    return;
  }

  StyleBuilder().SetPositionAnchor(position_anchor);
  MutableCssToLengthConversionData().SetAnchorData(
      CSSToLengthConversionData::AnchorData(
          GetAnchorEvaluator(), StyleBuilder().GetDefaultAnchorData(),
          StyleBuilder().PositionAreaOffsets()));
}

void StyleResolverState::SetPositionArea(PositionArea position_area) {
  if (StyleBuilder().GetPositionArea() == position_area) {
    return;
  }

  // Update the position-area.
  StyleBuilder().SetPositionArea(position_area);
  MutableCssToLengthConversionData().SetAnchorData(
      CSSToLengthConversionData::AnchorData(
          GetAnchorEvaluator(), StyleBuilder().GetDefaultAnchorData(),
          StyleBuilder().PositionAreaOffsets()));

  if (position_area.IsNone()) {
    return;
  }
  StyleBuilder().SetHasAnchorFunctions(true);

  // Now update the position-area offsets.
  AnchorEvaluator* evaluator = GetAnchorEvaluator();
  if (!evaluator) {
    return;
  }

  const std::optional<PositionAreaOffsets> position_area_offsets =
      evaluator->ComputePositionAreaOffsetsForLayout(
          StyleBuilder().GetDefaultAnchorData());
  if (StyleBuilder().PositionAreaOffsets() == position_area_offsets) {
    return;
  }

  StyleBuilder().SetPositionAreaOffsets(position_area_offsets);
  MutableCssToLengthConversionData().SetAnchorData(
      CSSToLengthConversionData::AnchorData(
          evaluator, StyleBuilder().GetDefaultAnchorData(),
          position_area_offsets));
}

WritingDirectionMode StyleResolverState::GetAnchoredContainerWritingDirection()
    const {
  AnchorEvaluator* anchor_evaluator = GetAnchorEvaluator();
  CHECK(anchor_evaluator)
      << "Should only be invoked for flips, which only happen from "
         "UpdateStyleAndLayoutTreeForOutOfFlow() for which we always have a "
         "non-null AnchorEvaluator";
  return anchor_evaluator->GetContainerWritingDirection();
}

CSSParserMode StyleResolverState::GetParserMode() const {
  return GetDocument().InQuirksMode() ? kHTMLQuirksMode : kHTMLStandardMode;
}

Element* StyleResolverState::GetAnimatingElement() const {
  // When querying pseudo-element styles for an element that does not generate
  // such a pseudo-element, the styled_element_ is the originating element. Make
  // sure we only do animations for true pseudo-elements.
  return IsForPseudoElement() ? GetPseudoElement() : styled_element_;
}

PseudoElement* StyleResolverState::GetPseudoElement() const {
  return DynamicTo<PseudoElement>(styled_element_);
}

const CSSValue& StyleResolverState::ResolveLightDarkPair(
    const CSSValue& value) const {
  if (const auto* pair = DynamicTo<CSSLightDarkValuePair>(value)) {
    const CSSValue& resolved =
        StyleBuilder().UsedColorScheme() == mojom::blink::ColorScheme::kLight
            ? pair->First()
            : pair->Second();
    // Recurse to handle nested light-dark() pairs.
    return ResolveLightDarkPair(resolved);
  }
  return value;
}

const CSSValue& StyleResolverState::ResolveGradients(
    const CSSValue& value) const {
  const bool was_light_dark_pair = IsA<CSSLightDarkValuePair>(value);
  const CSSValue& resolved_value = ResolveLightDarkPair(value);
  // Per CSS Color 5: 'none' inside a light-dark() image value computes to
  // image(transparent).
  // https://drafts.csswg.org/css-color-5/#valdef-light-dark-none
  if (was_light_dark_pair && IsNoneValue(resolved_value)) {
    return TransparentImage();
  }
  if (const auto* gradient_value =
          DynamicTo<cssvalue::CSSGradientValue>(resolved_value)) {
    return gradient_value->ResolveValuesIfNeeded(*this);
  }
  if (const auto* image_set_value =
          DynamicTo<CSSImageSetValue>(resolved_value)) {
    return image_set_value->ResolveValuesIfNeeded(*this);
  }
  if (const auto* cross_fade_value =
          DynamicTo<cssvalue::CSSCrossfadeValue>(resolved_value)) {
    return cross_fade_value->ResolveValuesIfNeeded(*this);
  }
  return resolved_value;
}

CSSValue& StyleResolverState::ResolveGradients(CSSValue& value) const {
  const bool was_light_dark_pair = IsA<CSSLightDarkValuePair>(value);
  CSSValue& resolved_value = const_cast<CSSValue&>(ResolveLightDarkPair(value));
  if (was_light_dark_pair && IsNoneValue(resolved_value)) {
    return TransparentImage();
  }
  if (auto* gradient_value =
          DynamicTo<cssvalue::CSSGradientValue>(resolved_value)) {
    return gradient_value->ResolveValuesIfNeeded(*this);
  }
  if (auto* image_set_value = DynamicTo<CSSImageSetValue>(resolved_value)) {
    return image_set_value->ResolveValuesIfNeeded(*this);
  }
  if (auto* cross_fade_value =
          DynamicTo<cssvalue::CSSCrossfadeValue>(resolved_value)) {
    return cross_fade_value->ResolveValuesIfNeeded(*this);
  }
  return resolved_value;
}

void StyleResolverState::UpdateFont() {
  GetFontBuilder().CreateFont(StyleBuilder(), ParentStyle());
  if (css_to_length_conversion_data_dirty_) {
    // Mutating values on css_to_length_conversion_data_ is pointless,
    // they will be overwritten next time anyone asks for the object anyways.
  } else {
    SetConversionFontSizes(CSSToLengthConversionData::FontSizes(
        style_builder_->GetFontSizeStyle(), RootElementStyle()));
    SetConversionZoom(StyleBuilder().EffectiveZoom());
  }
}

void StyleResolverState::UpdateLineHeight() {
  if (css_to_length_conversion_data_dirty_) {
    // We need to defer this until we actually have
    // css_to_length_conversion_data_.
    should_update_line_height_ = true;
  } else {
    MutableCssToLengthConversionData().SetLineHeightSize(
        CSSToLengthConversionData::LineHeightSize(
            style_builder_->GetFontSizeStyle(),
            GetDocument().documentElement()->GetComputedStyle()));
  }
}

bool StyleResolverState::CanAffectAnimations() const {
  const Element* animating_element = GetAnimatingElement();
  return conditionally_affects_animations_ ||
         StyleBuilder().CanAffectAnimations() ||
         (animating_element && animating_element->HasAnimations());
}

void StyleResolverState::SetComputedStyleFlagsFromAuthorFlags(
    CSSProperty::Flags author_flags) {
  // These three flags are only used if HasAppearance() is set
  // (they are used for knowing whether appearance: auto is to be overridden),
  // but we compute them nevertheless, to avoid suddenly having to compute them
  // after-the-fact if inline style is updated incrementally.
  if (author_flags & CSSProperty::kBackground) {
    StyleBuilder().SetHasAuthorBackground(true);
  }
  if (author_flags & CSSProperty::kBorder) {
    StyleBuilder().SetHasAuthorBorder(true);
  }
  if (author_flags & CSSProperty::kBorderRadius) {
    StyleBuilder().SetHasAuthorBorderRadius(true);
  }

  if ((InsideLink() != EInsideLink::kInsideVisitedLink &&
       (author_flags & CSSProperty::kHighlightColors)) ||
      (InsideLink() == EInsideLink::kInsideVisitedLink &&
       (author_flags & CSSProperty::kVisitedHighlightColors))) {
    StyleBuilder().SetHasAuthorHighlightColors(true);
  }
}

}  // namespace blink
