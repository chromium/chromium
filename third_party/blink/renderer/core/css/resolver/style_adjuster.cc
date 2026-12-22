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
 * Copyright (C) 2013 Google Inc. All rights reserved.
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

#include "third_party/blink/renderer/core/css/resolver/style_adjuster.h"

#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver_state.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/container_node.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/layout_tree_builder_traversal.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/event_handler_registry.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/fenced_frame/html_fenced_frame_element.h"
#include "third_party/blink/renderer/core/html/forms/html_field_set_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_legend_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_br_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_frame_element.h"
#include "third_party/blink/renderer/core/html/html_frame_set_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_marquee_element.h"
#include "third_party/blink/renderer/core/html/html_meter_element.h"
#include "third_party/blink/renderer/core/html/html_olist_element.h"
#include "third_party/blink/renderer/core/html/html_plugin_element.h"
#include "third_party/blink/renderer/core/html/html_progress_element.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html/html_table_cell_element.h"
#include "third_party/blink/renderer/core/html/html_table_element.h"
#include "third_party/blink/renderer/core/html/html_ulist_element.h"
#include "third_party/blink/renderer/core/html/html_wbr_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_utils.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/layout/layout_text_combine.h"
#include "third_party/blink/renderer/core/layout/layout_theme.h"
#include "third_party/blink/renderer/core/layout/list/list_marker.h"
#include "third_party/blink/renderer/core/mathml/mathml_element.h"
#include "third_party/blink/renderer/core/mathml/mathml_table_cell_element.h"
#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_base_constants.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/style_intrinsic_length.h"
#include "third_party/blink/renderer/core/svg/svg_foreign_object_element.h"
#include "third_party/blink/renderer/core/svg/svg_g_element.h"
#include "third_party/blink/renderer/core/svg/svg_svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_text_element.h"
#include "third_party/blink/renderer/core/svg/svg_tspan_element.h"
#include "third_party/blink/renderer/core/svg/svg_use_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/geometry/length.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/transforms/transform_operations.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "ui/base/ui_base_features.h"

namespace blink {

using mojom::blink::FormControlType;

namespace {

// System color pairings:
// https://drafts.csswg.org/css-color-4/#system-color-pairings
CSSValueID GetPairedSystemColor(CSSValueID color) {
  switch (color) {
    case CSSValueID::kAccentcolor:
      return CSSValueID::kAccentcolortext;
    case CSSValueID::kAccentcolortext:
      return CSSValueID::kAccentcolor;

    case CSSValueID::kActivetext:
    case CSSValueID::kLinktext:
    case CSSValueID::kVisitedtext:
      return CSSValueID::kCanvas;

    case CSSValueID::kButtonborder:
      // Per spec, ButtonBorder is allowed to be paired with ButtonFace, Canvas,
      // or Field. Chromium has chosen ButtonFace.
      return CSSValueID::kButtonface;

    case CSSValueID::kButtonface:
      return CSSValueID::kButtontext;
    case CSSValueID::kButtontext:
      return CSSValueID::kButtonface;

    case CSSValueID::kCanvas:
      return CSSValueID::kCanvastext;
    case CSSValueID::kCanvastext:
      return CSSValueID::kCanvas;

    case CSSValueID::kField:
      return CSSValueID::kFieldtext;
    case CSSValueID::kFieldtext:
      return CSSValueID::kField;

    case CSSValueID::kHighlight:
      return CSSValueID::kHighlighttext;
    case CSSValueID::kHighlighttext:
      return CSSValueID::kHighlight;

    case CSSValueID::kMark:
      return CSSValueID::kMarktext;
    case CSSValueID::kMarktext:
      return CSSValueID::kMark;

    case CSSValueID::kSelecteditem:
      return CSSValueID::kSelecteditemtext;
    case CSSValueID::kSelecteditemtext:
      return CSSValueID::kSelecteditem;

    case CSSValueID::kGraytext:
    case CSSValueID::kInternalGrammarErrorColor:
    case CSSValueID::kInternalSpellingErrorColor:
    case CSSValueID::kInternalSearchColor:
    case CSSValueID::kInternalSearchTextColor:
    case CSSValueID::kInternalCurrentSearchColor:
    case CSSValueID::kInternalCurrentSearchTextColor:
      return CSSValueID::kInvalid;

    default:
      NOTREACHED();
  }
}

bool IsOverflowClipOrVisible(EOverflow overflow) {
  return overflow == EOverflow::kClip || overflow == EOverflow::kVisible;
}

// True if |element| is the document's primary <body> element and its overflow
// is propagated to the viewport rather than scrolling its own box (see
// Document::ViewportDefiningElement()).
template <typename BodyStyleType>
bool BodyPropagatesOverflowToViewportInternal(
    const BodyStyleType& body_style,
    const ComputedStyle& document_element_style,
    const Element* element) {
  if (!element || element != element->GetDocument().FirstBodyElement()) {
    return false;
  }
  Element* document_element = element->GetDocument().documentElement();
  if (!document_element ||
      !document_element_style.IsOverflowVisibleAlongBothAxes() ||
      document_element_style.ShouldApplyAnyContainment(*document_element)) {
    return false;
  }
  // Do not include `HasLayoutContainmentForOverscrollContainer()` when checking
  // `body_style`'s containment:
  // 1. For overscroll containers, that bit is computed by calling this function
  //    in `AdjustComputedStyle()` (and when called from
  //    `Element::RecalcOwnStyle()` after `<html>`'s style changes, `body_style`
  //    still has the bit from `<html>`'s old style).
  // 2. For non-overscroll containers, this function is still used for other
  //    adjustments (such as `touch-action`) and that bit is not set.
  unsigned body_effective_containment = ComputedStyle::EffectiveContainment(
      body_style.Contain(), body_style.ContainerType(),
      body_style.ContentVisibility(), body_style.SkipsContents(),
      body_style.HasSizeContainmentForViewTransitionScope() &&
          RuntimeEnabledFeatures::ScopedViewTransitionSizeContainmentEnabled(),
      /*has_layout_containment_for_overscroll_container=*/false,
      body_style.HasLayoutContainmentForViewTransitionScope());
  return !ComputedStyle::ShouldApplyAnyContainment(
      *element, body_style.GetDisplayStyle(), body_effective_containment);
}

TouchAction AdjustTouchActionForElement(TouchAction touch_action,
                                        const ComputedStyleBuilder& builder,
                                        const ComputedStyle& parent_style,
                                        Element* element) {
  Element* document_element = element->GetDocument().documentElement();
  bool scrolls_overflow = builder.ScrollsOverflow() &&
                          !StyleAdjuster::BodyPropagatesOverflowToViewport(
                              builder, parent_style, element);
  bool is_child_document =
      element == document_element && element->GetDocument().LocalOwner();
  if (scrolls_overflow || is_child_document) {
    // Only re-enable panning along axes the user can actually scroll:
    // overflow: hidden is a scroll container, but is not user scrollable.
    TouchAction enabled_touch_action = TouchAction::kNone;
    if (is_child_document ||
        ComputedStyle::ScrollsOverflow(builder.OverflowX())) {
      enabled_touch_action |=
          TouchAction::kPanX | TouchAction::kInternalPanXScrolls;
    }
    if (is_child_document ||
        ComputedStyle::ScrollsOverflow(builder.OverflowY())) {
      enabled_touch_action |= TouchAction::kPanY;
    }
    return touch_action | enabled_touch_action |
           TouchAction::kInternalNotWritable;
  }
  return touch_action;
}

bool HostIsInputFile(const Element* element) {
  if (!element || !element->IsInUserAgentShadowRoot()) {
    return false;
  }
  if (const Element* shadow_host = element->OwnerShadowHost()) {
    if (const auto* input = DynamicTo<HTMLInputElement>(shadow_host)) {
      return input->FormControlType() == FormControlType::kInputFile;
    }
  }
  return false;
}

// We need to avoid to inlinify children of <fieldset>, <audio>, and <video>.
// They create dedicated LayoutObjects, and assume only block children.
bool ShouldBeInlinified(const Element* element) {
  if (!element) {
    return true;
  }
  const Element* parent = FlatTreeTraversal::ParentElement(*element);
  for (; parent; parent = FlatTreeTraversal::ParentElement(*parent)) {
    const ComputedStyle* parent_style = parent->GetComputedStyle();
    if (!parent_style || parent_style->Display() != EDisplay::kContents) {
      break;
    }
  }
  return !IsA<HTMLFieldSetElement>(parent) && !IsA<HTMLMediaElement>(parent);
}

}  // namespace

void StyleAdjuster::AdjustStyleForSvgElement(
    const SVGElement& element,
    const SVGElement* styled_element,
    ComputedStyleBuilder& builder,
    const ComputedStyle& layout_parent_style) {
  if (builder.Display() != EDisplay::kNone) {
    // Disable some of text decoration properties.
    //
    // Note that SetFooBar() is more efficient than ResetFooBar() if the current
    // value is same as the reset value.
    builder.SetTextDecorationSkipInk(ETextDecorationSkipInk::kAuto);
    if (!RuntimeEnabledFeatures::SvgEnableTextDecorationCssStylingEnabled()) {
      builder.SetTextDecorationStyle(
          ETextDecorationStyle::kSolid);  // crbug.com/1246719
    }
    builder.SetTextEmphasisMark(TextEmphasisMark::kNone);
    builder.SetTextUnderlineOffset(Length());  // crbug.com/1247912
    builder.SetTextUnderlinePosition(TextUnderlinePosition::kAuto);
  }

  bool is_svg_root = styled_element->IsOutermostSVGSVGElement();

  if (builder.Display() == EDisplay::kContents &&
      (is_svg_root ||
       (!IsA<SVGSVGElement>(element) && !IsA<SVGGElement>(element) &&
        !IsA<SVGUseElement>(element) && !IsA<SVGTSpanElement>(element)))) {
    // According to the CSS Display spec[1], nested <svg> elements, <g>,
    // <use>, and <tspan> elements are not rendered and their children are
    // "hoisted". For other elements display:contents behaves as display:none.
    //
    // [1] https://drafts.csswg.org/css-display/#unbox-svg
    builder.SetDisplay(EDisplay::kNone);
  }

  // SVG text layout code expects us to be a block-level style element.
  if ((IsA<SVGForeignObjectElement>(element) || IsA<SVGTextElement>(element)) &&
      builder.IsDisplayInlineType()) {
    builder.SetDisplay(EDisplay::kBlock);
  }

  // Columns don't apply to svg text elements.
  if (IsA<SVGTextElement>(element)) {
    AdjustForSVGTextElement(builder);
  }

  // Copy DominantBaseline to CssDominantBaseline without 'no-change',
  // 'reset-size', and 'use-script'.
  auto baseline = builder.DominantBaseline();
  if (baseline == EDominantBaseline::kUseScript) {
    // TODO(fs): The dominant-baseline and the baseline-table components
    // are set by determining the predominant script of the character data
    // content.
    baseline = EDominantBaseline::kAlphabetic;
  } else if (baseline == EDominantBaseline::kNoChange ||
             baseline == EDominantBaseline::kResetSize) {
    baseline = layout_parent_style.CssDominantBaseline();
  }
  builder.SetCssDominantBaseline(baseline);
}

// https://drafts.csswg.org/css-display/#transformations
static EDisplay EquivalentBlockDisplay(EDisplay display) {
  switch (display) {
    case EDisplay::kFlowRootListItem:
    case EDisplay::kBlock:
    case EDisplay::kTable:
    case EDisplay::kWebkitBox:
    case EDisplay::kFlex:
    case EDisplay::kGrid:
    case EDisplay::kBlockMath:
    case EDisplay::kBlockRuby:
    case EDisplay::kListItem:
    case EDisplay::kFlowRoot:
    case EDisplay::kLayoutCustom:
    case EDisplay::kGridLanes:
      return display;
    case EDisplay::kInlineTable:
      return EDisplay::kTable;
    case EDisplay::kWebkitInlineBox:
      return EDisplay::kWebkitBox;
    case EDisplay::kInlineFlex:
      return EDisplay::kFlex;
    case EDisplay::kInlineGrid:
      return EDisplay::kGrid;
    case EDisplay::kMath:
      return EDisplay::kBlockMath;
    case EDisplay::kRuby:
      return EDisplay::kBlockRuby;
    case EDisplay::kInlineLayoutCustom:
      return EDisplay::kLayoutCustom;
    case EDisplay::kInlineListItem:
      return EDisplay::kListItem;
    case EDisplay::kInlineFlowRootListItem:
      return EDisplay::kFlowRootListItem;
    case EDisplay::kInlineGridLanes:
      return EDisplay::kGridLanes;

    case EDisplay::kContents:
    case EDisplay::kInline:
    case EDisplay::kInlineBlock:
    case EDisplay::kTableRowGroup:
    case EDisplay::kTableHeaderGroup:
    case EDisplay::kTableFooterGroup:
    case EDisplay::kTableRow:
    case EDisplay::kTableColumnGroup:
    case EDisplay::kTableColumn:
    case EDisplay::kTableCell:
    case EDisplay::kTableCaption:
    case EDisplay::kRubyText:
      return EDisplay::kBlock;
    case EDisplay::kNone:
      NOTREACHED();
  }
  NOTREACHED();
}

// https://drafts.csswg.org/css-display/#inlinify
static EDisplay EquivalentInlineDisplay(EDisplay display) {
  switch (display) {
    case EDisplay::kFlowRootListItem:
      return EDisplay::kInlineFlowRootListItem;
    case EDisplay::kBlock:
    case EDisplay::kFlowRoot:
      return EDisplay::kInlineBlock;
    case EDisplay::kTable:
      return EDisplay::kInlineTable;
    case EDisplay::kWebkitBox:
      return EDisplay::kWebkitInlineBox;
    case EDisplay::kFlex:
      return EDisplay::kInlineFlex;
    case EDisplay::kGrid:
      return EDisplay::kInlineGrid;
    case EDisplay::kGridLanes:
      return EDisplay::kInlineGridLanes;
    case EDisplay::kBlockMath:
      return EDisplay::kMath;
    case EDisplay::kBlockRuby:
      return EDisplay::kRuby;
    case EDisplay::kListItem:
      return EDisplay::kInlineListItem;
    case EDisplay::kLayoutCustom:
      return EDisplay::kInlineLayoutCustom;

    case EDisplay::kInlineFlex:
    case EDisplay::kInlineFlowRootListItem:
    case EDisplay::kInlineGrid:
    case EDisplay::kInlineLayoutCustom:
    case EDisplay::kInlineListItem:
    case EDisplay::kInlineGridLanes:
    case EDisplay::kInlineTable:
    case EDisplay::kMath:
    case EDisplay::kRuby:
    case EDisplay::kWebkitInlineBox:

    case EDisplay::kContents:
    case EDisplay::kInline:
    case EDisplay::kInlineBlock:
    case EDisplay::kTableRowGroup:
    case EDisplay::kTableHeaderGroup:
    case EDisplay::kTableFooterGroup:
    case EDisplay::kTableRow:
    case EDisplay::kTableColumnGroup:
    case EDisplay::kTableColumn:
    case EDisplay::kTableCell:
    case EDisplay::kTableCaption:
    case EDisplay::kRubyText:
      return display;

    case EDisplay::kNone:
      NOTREACHED();
  }
  NOTREACHED();
}

static bool IsOutermostSVGElement(const Element* element) {
  auto* svg_element = DynamicTo<SVGElement>(element);
  return svg_element && svg_element->IsOutermostSVGSVGElement();
}

static bool IsAtMediaUAShadowBoundary(const Element* element) {
  if (!element || !element->IsInShadowTree()) {
    return false;
  }
  if (ContainerNode* parent = element->parentNode()) {
    if (auto* shadow_root = DynamicTo<ShadowRoot>(parent)) {
      return shadow_root->host().IsMediaElement();
    }
  }
  return false;
}

// CSS requires text-decoration to be reset at each DOM element for inline
// blocks, inline tables, floating elements, and absolute or relatively
// positioned elements. Outermost <svg> roots are considered to be atomic
// inline-level. Media elements have a special rendering where the media
// controls do not use a proper containing block model which means we need
// to manually stop text-decorations to apply to text inside media controls.
static bool StopPropagateTextDecorations(const ComputedStyleBuilder& builder,
                                         const Element* element) {
  return builder.IsAtomicInlineDisplayType() || builder.IsFloating() ||
         builder.HasOutOfFlowPosition() ||
         builder.Display() == EDisplay::kRubyText ||
         IsA<HTMLCanvasElement>(element) ||
         IsAtMediaUAShadowBoundary(element) || IsOutermostSVGElement(element);
}

void StyleAdjuster::AdjustStyleForEditing(ComputedStyleBuilder& builder,
                                          Element* element,
                                          StyleResolverState* state) {
  CHECK(!element || !element->IsPseudoElement());
  if (element && element->editContext()) {
    // If an element is associated with an EditContext, it should
    // become editable and should have -webkit-user-modify set to
    // read-write. This overrides any other values that have been
    // specified for contenteditable or -webkit-user-modify on that element.
    builder.SetUserModify(EUserModify::kReadWrite);
  }

  // Elements inside a user-agent shadow root must not be editable unless they
  // are (or are inside) a TextControlElement's inner editor. Otherwise, author
  // CSS setting `-webkit-user-modify` on author-stylable UA shadow
  // pseudo-elements (such as `details::details-content` or
  // `select::picker(select)`) can turn internal UA shadow elements into
  // focusable editing hosts and leak the closed UA ShadowRoot.
  if (element && builder.UserModify() != EUserModify::kReadOnly &&
      element->IsInUserAgentShadowRoot() &&
      !IsInTextControlInnerEditor(*element)) {
    builder.SetUserModify(EUserModify::kReadOnly);
    if (state) {
      state->SetHadUAShadowUserModifyClamped();
    }
  }

  if (builder.UserModify() != EUserModify::kReadWritePlaintextOnly) {
    return;
  }
  // Collapsing whitespace is harmful in plain-text editing.
  if (builder.WhiteSpace() == EWhiteSpace::kNormal) {
    builder.SetWhiteSpace(EWhiteSpace::kPreWrap);
  } else if (builder.WhiteSpace() == EWhiteSpace::kNowrap) {
    builder.SetWhiteSpace(EWhiteSpace::kPre);
  } else if (builder.WhiteSpace() == EWhiteSpace::kPreLine) {
    builder.SetWhiteSpace(EWhiteSpace::kPreWrap);
  }
}

void StyleAdjuster::AdjustStyleForTextCombine(ComputedStyleBuilder& builder) {
  DCHECK_EQ(builder.Display(), EDisplay::kInlineBlock);
  // Set box sizes
  const Font* font = builder.GetFont();
  DCHECK(font->GetFontDescription().IsVerticalBaseline());
  const auto one_em = ComputedStyle::ComputedFontSizeAsFixed(*font);
  const auto line_height = builder.FontHeight();
  const auto size =
      LengthSize(Length::Fixed(line_height), Length::Fixed(one_em));
  builder.SetContainIntrinsicWidth(StyleIntrinsicLength(size.Width()));
  builder.SetContainIntrinsicHeight(StyleIntrinsicLength(size.Height()));
  builder.SetHeight(size.Height());
  builder.SetLineHeight(size.Height());
  builder.SetMaxHeight(size.Height());
  builder.SetMaxWidth(size.Width());
  builder.SetMinHeight(size.Height());
  builder.SetMinWidth(size.Width());
  builder.SetWidth(size.Width());
  AdjustStyleForCombinedText(builder);
}

void StyleAdjuster::AdjustStyleForCombinedText(ComputedStyleBuilder& builder) {
  builder.ResetTextCombine();
  builder.SetLetterSpacing(Length::Fixed(0.0f));
  builder.SetTextAlign(ETextAlign::kCenter);
  builder.SetTextDecorationLine(TextDecorationLine::kNone);
  builder.SetTextEmphasisMark(TextEmphasisMark::kNone);
  builder.SetVerticalAlign(EVerticalAlign::kMiddle);
  builder.SetWordBreak(EWordBreak::kKeepAll);
  builder.SetWordSpacing(/* 'normal' */ Length::Fixed(0.0f));
  builder.SetWritingMode(WritingMode::kHorizontalTb);

  builder.SetBaseTextDecorationData(nullptr);
  builder.ResetTextIndent();
  builder.UpdateFontOrientation();

#if DCHECK_IS_ON()
  DCHECK_EQ(builder.GetFont()->GetFontDescription().Orientation(),
            FontOrientation::kHorizontal);
  const ComputedStyle* cloned_style = builder.CloneStyle();
  LayoutTextCombine::AssertStyleIsValid(*cloned_style);
#endif
}

static void AdjustStyleForFirstLetter(ComputedStyleBuilder& builder,
                                      const ComputedStyle& parent_style) {
  if (builder.StyleType() != kPseudoIdFirstLetter) {
    return;
  }

  // Force inline display (except for floating first-letters).
  builder.SetDisplay(builder.IsFloating() ? EDisplay::kBlock
                                          : EDisplay::kInline);
  builder.SetContainerFont(parent_style.GetFont());
}

static void AdjustStyleForMarker(ComputedStyleBuilder& builder,
                                 const ComputedStyle& parent_style,
                                 const Element* parent_element) {
  if (builder.StyleType() != kPseudoIdMarker) {
    return;
  }

  if (parent_element->IsPseudoElement()) {
    parent_element = parent_element->parentElement();
  }

  if (parent_style.MarkerShouldBeInside(*parent_element,
                                        builder.GetDisplayStyle())) {
    Document& document = parent_element->GetDocument();
    auto margins =
        ListMarker::InlineMarginsForInside(document, builder, parent_style);
    LogicalToPhysicalSetter setter(builder.GetWritingDirection(), builder,
                                   &ComputedStyleBuilder::SetMarginTop,
                                   &ComputedStyleBuilder::SetMarginRight,
                                   &ComputedStyleBuilder::SetMarginBottom,
                                   &ComputedStyleBuilder::SetMarginLeft);
    setter.SetInlineStart(Length::Fixed(margins.first));
    setter.SetInlineEnd(Length::Fixed(margins.second));
  } else {
    // Outside list markers should generate a block container.
    builder.SetDisplay(EDisplay::kInlineBlock);

    // Do not break inside the marker, and honor the trailing spaces.
    builder.SetWhiteSpace(EWhiteSpace::kPre);

    // Compute margins for 'outside' during layout, because it requires the
    // layout size of the marker.
    // TODO(kojii): absolute position looks more reasonable, and maybe required
    // in some cases, but this is currently blocked by crbug.com/734554
    // builder.SetPosition(EPosition::kAbsolute);
  }
}

void StyleAdjuster::AdjustSliderContainerStyle(const Element& element,
                                               ComputedStyleBuilder& builder) {
  if (!IsHorizontalWritingMode(builder.GetWritingMode())) {
    builder.SetTouchAction(TouchAction::kPanX);
  } else if (RuntimeEnabledFeatures::
                 NonStandardAppearanceValueSliderVerticalEnabled() &&
             builder.Appearance() == AppearanceValue::kSliderVertical) {
    builder.SetTouchAction(TouchAction::kPanX);
    builder.SetWritingMode(WritingMode::kVerticalRl);
    // It's always in RTL because the slider value increases up even in LTR.
    builder.SetDirection(TextDirection::kRtl);
  } else {
    builder.SetTouchAction(TouchAction::kPanY);
    builder.SetWritingMode(WritingMode::kHorizontalTb);
    if (To<HTMLInputElement>(element.OwnerShadowHost())->DataList()) {
      builder.SetAlignSelf(StyleSelfAlignmentData(ItemPosition::kCenter,
                                                  OverflowAlignment::kUnsafe));
    }
  }
}

// static
void StyleAdjuster::AdjustStyleForHTMLElement(ComputedStyleBuilder& builder,
                                              HTMLElement& element) {
  switch (element.GetElementType()) {
    case ElementType::kHTMLImageElement: {
      auto& image = To<HTMLImageElement>(element);
      if (image.IsCollapsed() || builder.Display() == EDisplay::kContents) {
        builder.SetDisplay(EDisplay::kNone);
      }
      break;
    }

    case ElementType::kHTMLTableElement:
      // Tables never support the -webkit-* values for text-align and will reset
      // back to the default.
      if (builder.GetTextAlign() == ETextAlign::kWebkitLeft ||
          builder.GetTextAlign() == ETextAlign::kWebkitCenter ||
          builder.GetTextAlign() == ETextAlign::kWebkitRight) {
        builder.SetTextAlign(ETextAlign::kStart);
      }
      break;

    case ElementType::kHTMLFrameElement:
    case ElementType::kHTMLFrameSetElement:
      // Frames and framesets never honor position:relative or
      // position:absolute. This is necessary to fix a crash where a site tries
      // to position these objects. They also never honor display nor floating.
      builder.SetPosition(EPosition::kStatic);
      builder.SetDisplay(EDisplay::kBlock);
      builder.SetFloating(EFloat::kNone);
      break;

    case ElementType::kHTMLFencedFrameElement:
      // Force the CSS style `zoom` property to 1 so that the embedder cannot
      // communicate into the fenced frame by adjusting it, but still include
      // the page zoom factor in the effective zoom, which is safe because it
      // comes from user intervention. crbug.com/1285327
      builder.SetEffectiveZoom(
          element.GetDocument().GetStyleResolver().InitialZoom());
      break;

    case ElementType::kHTMLLegendElement:
      if (builder.Display() != EDisplay::kContents) {
        // Allow any blockified display value for legends. Note that according
        // to the spec, this shouldn't affect computed style (like we do here).
        // Instead, the display override should be determined during box
        // creation, and even then only be applied to the rendered legend inside
        // a fieldset. However, Blink determines the rendered legend during
        // layout instead of during layout object creation, and also generally
        // makes assumptions that the computed display value is the one to use.
        builder.SetDisplay(EquivalentBlockDisplay(builder.Display()));
      }
      break;

    case ElementType::kHTMLMarqueeElement:
      // For now, <marquee> requires an overflow clip to work properly.
      builder.SetOverflowX(EOverflow::kHidden);
      builder.SetOverflowY(EOverflow::kHidden);
      break;

    case ElementType::kHTMLTextAreaElement:
      // Textarea considers overflow visible as auto.
      builder.SetOverflowX(builder.OverflowX() == EOverflow::kVisible
                               ? EOverflow::kAuto
                               : builder.OverflowX());
      builder.SetOverflowY(builder.OverflowY() == EOverflow::kVisible
                               ? EOverflow::kAuto
                               : builder.OverflowY());

      // See https://drafts.csswg.org/css-display/#unbox-html
      if (builder.Display() == EDisplay::kContents) {
        builder.SetDisplay(EDisplay::kNone);
      }

      break;

    case ElementType::kHTMLEmbedElement:
    case ElementType::kHTMLObjectElement: {
      auto& html_plugin_element = To<HTMLPlugInElement>(element);
      builder.SetRequiresAcceleratedCompositingForExternalReasons(
          html_plugin_element.ShouldAccelerate());
      if (builder.Display() == EDisplay::kContents) {
        builder.SetDisplay(EDisplay::kNone);
      }
      break;
    }

    case ElementType::kHTMLBodyElement:
      if (element.GetDocument().FirstBodyElement() != element) {
        builder.SetIsSecondaryBodyElement(true);
      }
      break;

    case ElementType::kHTMLBRElement:
    case ElementType::kHTMLWBRElement:
    case ElementType::kHTMLMeterElement:
    case ElementType::kHTMLProgressElement:
    case ElementType::kHTMLCanvasElement:
    case ElementType::kHTMLAudioElement:
    case ElementType::kHTMLVideoElement:
    case ElementType::kHTMLInputElement:
    case ElementType::kHTMLSelectElement:
    case ElementType::kHTMLIFrameElement:
      // See https://drafts.csswg.org/css-display/#unbox-html
      if (builder.Display() == EDisplay::kContents) {
        builder.SetDisplay(EDisplay::kNone);
      }
      break;

    default:
      break;
  }
}

void StyleAdjuster::AdjustOverflow(ComputedStyleBuilder& builder,
                                   Element* element,
                                   Document& document) {
  DCHECK(builder.OverflowX() != EOverflow::kVisible ||
         builder.OverflowY() != EOverflow::kVisible);

  bool single_axis_scroller = false;
  bool single_axis_scroller_overscroll_behavior = false;

  bool overflow_is_clip_or_visible =
      IsOverflowClipOrVisible(builder.OverflowY()) &&
      IsOverflowClipOrVisible(builder.OverflowX());
  if (!overflow_is_clip_or_visible && builder.IsDisplayTable()) {
    // Tables only support overflow:hidden and overflow:visible and ignore
    // anything else, see https://drafts.csswg.org/css2/visufx.html#overflow. As
    // a table is not a block container box the rules for resolving conflicting
    // x and y values in CSS Overflow Module Level 3 do not apply. Arguably
    // overflow-x and overflow-y aren't allowed on tables but all UAs allow it.
    if (builder.OverflowX() != EOverflow::kHidden) {
      builder.SetOverflowX(EOverflow::kVisible);
    }
    if (builder.OverflowY() != EOverflow::kHidden) {
      builder.SetOverflowY(EOverflow::kVisible);
    }
    // If we are left with conflicting overflow values for the x and y axes on a
    // table then resolve both to OverflowVisible. This is interoperable
    // behaviour but is not specced anywhere.
    if (builder.OverflowX() == EOverflow::kVisible) {
      builder.SetOverflowY(EOverflow::kVisible);
    } else if (builder.OverflowY() == EOverflow::kVisible) {
      builder.SetOverflowX(EOverflow::kVisible);
    }
  } else if (!IsOverflowClipOrVisible(builder.OverflowY())) {
    // Values of 'clip' and 'visible' can only be used with 'clip' and
    // 'visible.' If they aren't, 'clip' and 'visible' is reset.
    if (builder.OverflowX() == EOverflow::kVisible) {
      builder.SetOverflowX(EOverflow::kAuto);
    } else if (builder.OverflowX() == EOverflow::kClip) {
      single_axis_scroller = true;
      single_axis_scroller_overscroll_behavior =
          builder.OverscrollBehaviorX() != EOverscrollBehavior::kAuto;
      if (!RuntimeEnabledFeatures::SingleAxisScrollContainersEnabled()) {
        builder.SetOverflowX(EOverflow::kHidden);
      }
    }
  } else if (!IsOverflowClipOrVisible(builder.OverflowX())) {
    // Values of 'clip' and 'visible' can only be used with 'clip' and
    // 'visible.' If they aren't, 'clip' and 'visible' is reset.
    if (builder.OverflowY() == EOverflow::kVisible) {
      builder.SetOverflowY(EOverflow::kAuto);
    } else if (builder.OverflowY() == EOverflow::kClip) {
      single_axis_scroller = true;
      single_axis_scroller_overscroll_behavior =
          builder.OverscrollBehaviorY() != EOverscrollBehavior::kAuto;
      if (!RuntimeEnabledFeatures::SingleAxisScrollContainersEnabled()) {
        builder.SetOverflowY(EOverflow::kHidden);
      }
    }
  }

  if (single_axis_scroller) {
    UseCounter::Count(document, WebFeature::kSingleAxisScroller);

    // Count when an overscroll-behavior that is not `auto` overlaps the axis
    // set to `clip` of a single-axis scroll container.
    if (single_axis_scroller_overscroll_behavior) {
      UseCounter::Count(document,
                        WebFeature::kSingleAxisScrollerOverscrollBehavior);
    }
  }

  if (element && !element->IsPseudoElement() &&
      (builder.OverflowX() == EOverflow::kClip ||
       builder.OverflowY() == EOverflow::kClip)) {
    UseCounter::Count(document, WebFeature::kOverflowClipAlongEitherAxis);
  }

  // overlay is a legacy alias of auto.
  // https://drafts.csswg.org/css-overflow-3/#valdef-overflow-auto
  if (builder.OverflowY() == EOverflow::kOverlay) {
    builder.SetOverflowY(EOverflow::kAuto);
  }
  if (builder.OverflowX() == EOverflow::kOverlay) {
    builder.SetOverflowX(EOverflow::kAuto);
  }
}

static bool IsCanvasWithContentDrawable(const Element* element) {
  if (const auto* canvas = DynamicTo<HTMLCanvasElement>(element)) {
    return canvas->IsContentDrawable();
  }

  return false;
}

// Direct children of a <canvas content=drawable> element have their style
// adjusted to be blockified and have static position, unless they are
// reparented out of the canvas (e.g. rendered in the top layer or as a
// ::scroll-marker pseudo-element).
// See: https://github.com/WICG/html-in-canvas
static bool IsContentDrawableCanvasChild(const ComputedStyleBuilder& builder,
                                         const Element* element,
                                         bool is_in_top_layer) {
  if (!builder.IsInCanvasSubtree() || !element || element->IsPseudoElement() ||
      is_in_top_layer) {
    return false;
  }
  const auto* parent_canvas = DynamicTo<HTMLCanvasElement>(
      LayoutTreeBuilderTraversal::LayoutParentElement(*element));
  return parent_canvas && parent_canvas->IsContentDrawable();
}

void StyleAdjuster::AdjustStyleForDisplay(
    ComputedStyleBuilder& builder,
    const ComputedStyle& layout_parent_style,
    const Element* element,
    Document* document,
    bool is_in_top_layer) {
  bool is_immediate_canvas_child =
      IsContentDrawableCanvasChild(builder, element, is_in_top_layer);

  if ((layout_parent_style.BlockifiesChildren() && !HostIsInputFile(element)) ||
      is_immediate_canvas_child) {
    builder.SetIsInBlockifyingDisplay(true);
    if (builder.Display() != EDisplay::kContents) {
      builder.SetDisplay(EquivalentBlockDisplay(builder.Display()));
      builder.SetIsFlexOrGridOrCustomItem(!builder.HasOutOfFlowPosition());
    } else {
      builder.SetIsFlexOrGridOrCustomItem(false);
    }
    if (layout_parent_style.IsDisplayFlex() ||
        layout_parent_style.IsDisplayWebkitBox() ||
        layout_parent_style.IsDisplayGrid() ||
        layout_parent_style.IsDisplayGridLanes() ||
        layout_parent_style.IsDisplayMath() || is_immediate_canvas_child) {
      builder.SetIsInsideDisplayIgnoringFloatingChildren(true);
    }

    if (is_immediate_canvas_child) {
      builder.SetIsContentDrawableCanvasChild(true);
      builder.SetPosition(EPosition::kStatic);
    } else {
      builder.SetIsContentDrawableCanvasChild(false);
    }
  } else {
    builder.SetIsFlexOrGridOrCustomItem(false);
    builder.SetIsContentDrawableCanvasChild(false);
  }

  if (layout_parent_style.InlinifiesChildren() &&
      !builder.HasOutOfFlowPosition() && ShouldBeInlinified(element) &&
      !is_immediate_canvas_child) {
    if (builder.IsFloating()) {
      builder.SetFloating(EFloat::kNone);
      if (document) {
        document->AddConsoleMessage(
            MakeGarbageCollected<ConsoleMessage>(
                ConsoleMessage::Source::kRendering,
                ConsoleMessage::Level::kInfo,
                "`float` property is not supported correctly inside an element "
                "with `display: ruby` or `display: ruby-text`."),
            true);
      }
    }
    DCHECK(!builder.IsFloating());
    builder.SetIsInInlinifyingDisplay(true);
    builder.SetDisplay(EquivalentInlineDisplay(builder.Display()));
  } else {
    builder.SetIsInInlinifyingDisplay(false);
  }

  if (builder.StyleType() == kPseudoIdScrollMarkerGroup) {
    builder.SetDisplay(EquivalentBlockDisplay(builder.Display()));
  }

  if (builder.Display() == EDisplay::kBlock) {
    return;
  }

  // FIXME: Don't support this mutation for pseudo styles like first-letter or
  // first-line, since it's not completely clear how that should work.
  if (builder.Display() == EDisplay::kInline &&
      builder.StyleType() == kPseudoIdNone &&
      builder.GetWritingMode() != layout_parent_style.GetWritingMode()) {
    builder.SetDisplay(EDisplay::kInlineBlock);
  }

  // writing-mode does not apply to table row groups, table column groups, table
  // rows, and table columns.
  // TODO(crbug.com/736072): Borders specified with logical css properties will
  // not change to reflect new writing mode. ex: border-block-start.
  if (builder.Display() == EDisplay::kTableColumn ||
      builder.Display() == EDisplay::kTableColumnGroup ||
      builder.Display() == EDisplay::kTableFooterGroup ||
      builder.Display() == EDisplay::kTableHeaderGroup ||
      builder.Display() == EDisplay::kTableRow ||
      builder.Display() == EDisplay::kTableRowGroup) {
    // TODO(crbug.com/40527196): This effectively changes the *computed
    // value* of 'writing-mode', which is too late at this point.
    //
    // Note: if/when this is fixed, we can reinstate the NOTREACHED()
    // at the end of StyleCascade::ResolvePendingSubstitution().
    builder.SetWritingMode(layout_parent_style.GetWritingMode());
    builder.SetTextOrientation(layout_parent_style.GetTextOrientation());
    builder.UpdateFontOrientation();
  }

  // Blockify the child boxes of media elements. crbug.com/1379779.
  if (IsAtMediaUAShadowBoundary(element)) {
    builder.SetDisplay(EquivalentBlockDisplay(builder.Display()));
  }

  // display: -webkit-box when used with (-webkit)-line-clamp
  if (builder.BoxOrient() == EBoxOrient::kVertical &&
      (builder.WebkitLineClamp() != 0 ||
       builder.Continue() == EContinue::kCollapse ||
       builder.Continue() == EContinue::kWebkitLegacy)) {
    if (builder.Display() == EDisplay::kWebkitBox) {
      builder.SetDisplay(EDisplay::kFlowRoot);
      builder.SetIsSpecifiedDisplayWebkitBox(true);
    } else if (builder.Display() == EDisplay::kWebkitInlineBox) {
      builder.SetDisplay(EDisplay::kInlineBlock);
      builder.SetIsSpecifiedDisplayWebkitBox(true);
    }
  }
}

bool StyleAdjuster::IsEditableElement(Element* element,
                                      const ComputedStyleBuilder& builder) {
  if (builder.UserModify() != EUserModify::kReadOnly) {
    return true;
  }

  if (!element) {
    return false;
  }

  if (auto* textarea = DynamicTo<HTMLTextAreaElement>(*element)) {
    return !textarea->IsDisabledOrReadOnly();
  }

  if (auto* input = DynamicTo<HTMLInputElement>(*element)) {
    return !input->IsDisabledOrReadOnly() && input->IsTextField();
  }

  return false;
}

bool StyleAdjuster::IsPasswordFieldWithUnrevealedPassword(Element* element) {
  if (!element) {
    return false;
  }
  if (auto* input = DynamicTo<HTMLInputElement>(element)) {
    return input->FormControlType() == FormControlType::kInputPassword &&
           !input->ShouldRevealPassword();
  }
  return false;
}

void StyleAdjuster::AdjustEffectiveTouchAction(
    ComputedStyleBuilder& builder,
    const ComputedStyle& parent_style,
    Element* element,
    bool is_svg_root) {
  TouchAction inherited_action = parent_style.EffectiveTouchAction();

  if (!element) {
    builder.SetEffectiveTouchAction(TouchAction::kAuto & inherited_action);
    return;
  }

  // Touch actions are only supported by elements that support both the CSS
  // width and height properties.
  // See https://www.w3.org/TR/pointerevents/#the-touch-action-css-property.
  TouchAction element_touch_action = builder.GetTouchAction();
  bool ignore_touch_action_property;
  if (element_touch_action == TouchAction::kAuto) {
    // Fast path; the desired touch-action is already auto,
    // so don't go through all the checks below.
    ignore_touch_action_property = true;
  } else if (builder.IsDisplayTableRowOrColumnType()) {
    ignore_touch_action_property = true;
  } else if (IsA<HTMLImageElement>(element) || is_svg_root) {
    // Images and SVG roots support touch-action,
    // so leave the value alone.
    ignore_touch_action_property = false;
  } else if (IsA<HTMLCanvasElement>(element) &&
             element->GetExecutionContext() &&
             element->GetExecutionContext()->CanExecuteScripts(
                 kNotAboutToExecuteScript)) {
    // Replaced <canvas>, too.
    ignore_touch_action_property = false;
  } else {
    ignore_touch_action_property = builder.IsNonAtomicInlineDisplayType();
  }

  if (ignore_touch_action_property ||
      !element->LayoutObjectIsNeeded(builder.GetDisplayStyle())) {
    element_touch_action = TouchAction::kAuto;

    if (inherited_action == TouchAction::kAuto &&
        element != element->GetDocument().documentElement() &&
        !IsA<HTMLFrameOwnerElement>(element) &&
        !::features::IsSwipeToMoveCursorEnabled() &&
        !RuntimeEnabledFeatures::StylusHandwritingEnabled()) {
      // Fast path; both inherited and current value allow everything
      // (so no bits can be added), and none of the features that would
      // remove bits from inherited_action are active. Also, we don't
      // need to propagate any bits across frames. (We need to set it
      // explicitly even though kAuto is the default, in case StyleAdjuster
      // is called twice with different parameters.)
      //
      // If needed, we could loosen up this fast path (e.g., by moving
      // it to below the else and testing for element_touch_action == kAuto,
      // moving it further to below the is_child_document check, etc.),
      // but it seems that Clang is happier optimizing it this way
      // and it is hit in the vast majority of cases anyway.
      builder.SetEffectiveTouchAction(TouchAction::kAuto);
      return;
    }
  } else {
    // kInternalPanXScrolls is only for internal usage, GetTouchAction()
    // doesn't contain this bit. We set this bit when kPanX is set so it can be
    // cleared for eligible editable areas later on.
    if ((element_touch_action & TouchAction::kPanX) != TouchAction::kNone) {
      element_touch_action |= TouchAction::kInternalPanXScrolls;
    }

    // kInternalNotWritable is only for internal usage, GetTouchAction()
    // doesn't contain this bit. We set this bit when kPan is set so it can be
    // cleared for eligible non-password editable areas later on.
    if ((element_touch_action & TouchAction::kPan) != TouchAction::kNone) {
      element_touch_action |= TouchAction::kInternalNotWritable;
    }
  }

  bool is_child_document = element == element->GetDocument().documentElement();

  // Apply touch action inherited from parent frame.
  if (is_child_document && element->GetDocument().GetFrame()) {
    inherited_action &=
        TouchAction::kPan | TouchAction::kInternalPanXScrolls |
        TouchAction::kInternalNotWritable |
        element->GetDocument().GetFrame()->InheritedEffectiveTouchAction();
  }

  // The effective touch action is the intersection of the touch-action values
  // of the current element and all of its ancestors up to the one that
  // implements the gesture. Since panning is implemented by the scroller it is
  // re-enabled for scrolling elements.
  // The panning-restricted cancellation should also apply to iframes, so we
  // allow (panning & local touch action) on the first descendant element of a
  // iframe element.
  inherited_action = AdjustTouchActionForElement(inherited_action, builder,
                                                 parent_style, element);

  TouchAction enforced_by_policy = TouchAction::kNone;
  if (element->GetDocument().IsVerticalScrollEnforced()) {
    enforced_by_policy = TouchAction::kPanY;
  }
  if (::features::IsSwipeToMoveCursorEnabled() &&
      IsEditableElement(element, builder)) {
    element_touch_action &= ~TouchAction::kInternalPanXScrolls;
  }

  // TODO(crbug.com/40232387): Full style invalidation is needed when this
  // feature status changes at runtime as it affects the computed style.
  if (RuntimeEnabledFeatures::StylusHandwritingEnabled() &&
      (element_touch_action & TouchAction::kPan) == TouchAction::kPan &&
      IsEditableElement(element, builder) &&
      !IsPasswordFieldWithUnrevealedPassword(element)) {
    element_touch_action &= ~TouchAction::kInternalNotWritable;
  }

  // Apply the adjusted parent effective touch actions.
  builder.SetEffectiveTouchAction((element_touch_action & inherited_action) |
                                  enforced_by_policy);

  // Propagate touch action to child frames.
  if (auto* frame_owner = DynamicTo<HTMLFrameOwnerElement>(element)) {
    Frame* content_frame = frame_owner->ContentFrame();
    if (content_frame) {
      content_frame->SetInheritedEffectiveTouchAction(
          builder.EffectiveTouchAction());
    }
  }
}

void StyleAdjuster::AdjustForForcedColorsMode(ComputedStyleBuilder& builder,
                                              Document& document) {
  if (!builder.InForcedColorsMode() ||
      builder.ForcedColorAdjust() != EForcedColorAdjust::kAuto) {
    return;
  }

  builder.SetTextShadow(ComputedStyleInitialValues::InitialTextShadow());
  builder.SetBoxShadow(ComputedStyleInitialValues::InitialBoxShadow());
  builder.SetColorScheme({AtomicString("light"), AtomicString("dark")});
  builder.SetScrollbarColor(
      ComputedStyleInitialValues::InitialScrollbarColor());
  if (builder.ShouldForceColor(builder.AccentColor())) {
    builder.SetAccentColor(ComputedStyleInitialValues::InitialAccentColor());
  }
  if (!builder.HasUrlBackgroundImage()) {
    builder.ClearBackgroundImage();
  }

  mojom::blink::ColorScheme color_scheme = mojom::blink::ColorScheme::kLight;
  if (document.GetStyleEngine().GetPreferredColorScheme() ==
      mojom::blink::PreferredColorScheme::kDark) {
    color_scheme = mojom::blink::ColorScheme::kDark;
  }
  const ColorThemeInfo theme_info{
      .color_provider = document.GetColorProviderForPainting(color_scheme),
      .color_scheme = color_scheme,
      .in_forced_colors = document.InForcedColorsMode(),
      .accent_color = builder.ResolveMirroredAccentColor(color_scheme),
      .can_expose_system_accent_color =
          document.IsInWebAppScope() && document.IsInitialProfile()};

  // If the foreground color is a system color, use the corresponding
  // system color pair for the background. Note that using
  // InternalForcedBackgroundColor only modifies the starting value that will be
  // used if the background color is overridden. Any alpha specified in the
  // style will still be respected, as well as the case where the style has
  // specified a system color background color.
  // https://drafts.csswg.org/css-color-adjust-1/#forced-colors-properties
  if (builder.Color().IsSystemColor()) {
    const CSSValueID background =
        GetPairedSystemColor(builder.Color().GetColorKeyword());
    if (background != CSSValueID::kInvalid) {
      builder.SetInternalForcedBackgroundColor(StyleColor(background));
    }
  }
  if (builder.InternalVisitedColor().IsSystemColor()) {
    const CSSValueID background =
        GetPairedSystemColor(builder.InternalVisitedColor().GetColorKeyword());
    if (background != CSSValueID::kInvalid) {
      builder.SetInternalForcedVisitedBackgroundColor(StyleColor(background));
    }
  }

  // Re-resolve some internal forced color properties whose initial
  // values are system colors. This is necessary to ensure we get
  // the correct computed value from the color provider for the
  // system color when the theme changes.
  if (builder.InternalForcedBackgroundColor().IsSystemColor()) {
    builder.SetInternalForcedBackgroundColor(
        builder.InternalForcedBackgroundColor().ResolveSystemColor(theme_info));
  }
  if (builder.InternalForcedVisitedBackgroundColor().IsSystemColor()) {
    builder.SetInternalForcedVisitedBackgroundColor(
        builder.InternalForcedVisitedBackgroundColor().ResolveSystemColor(
            theme_info));
  }
  // Per the CSS Color Adjustment specification [1]:
  // In forced-colors mode, if 'font-variant-emoji' computes to 'normal' or
  // 'unicode', emoji should be forced to render in their monochrome
  // (text-style) variant, if available.
  //
  // [1] https://www.w3.org/TR/css-color-adjust-1/#forced-colors-properties
  FontVariantEmoji variant = builder.GetFontDescription().VariantEmoji();
  if (variant == FontVariantEmoji::kNormal ||
      variant == FontVariantEmoji::kUnicode) {
    builder.SetFontVariantEmoji(FontVariantEmoji::kText);
  }
  if (builder.InternalForcedColor().IsSystemColor()) {
    builder.SetInternalForcedColor(
        builder.InternalForcedColor().ResolveSystemColor(theme_info));
  }
  if (builder.InternalForcedVisitedColor().IsSystemColor()) {
    builder.SetInternalForcedVisitedColor(
        builder.InternalForcedVisitedColor().ResolveSystemColor(theme_info));
  }
}

void StyleAdjuster::AdjustForSVGTextElement(ComputedStyleBuilder& builder) {
  // TODO(mstensho): We only need to reset the properties that may actually
  // enable multicol here. As of multicol level 1, that's just `column-count`
  // and `column-width`. Once speccing of level 2 `column-wrap` and
  // `column-height` is done, these may also become such properties, though.
  builder.SetColumnGap(ComputedStyleInitialValues::InitialColumnGap());
  builder.SetColumnWidthInternal(
      ComputedStyleInitialValues::InitialColumnWidth());
  builder.SetColumnHeightInternal(
      ComputedStyleInitialValues::InitialColumnHeight());
  builder.SetColumnRuleStyle(
      ComputedStyleInitialValues::InitialColumnRuleStyle());
  builder.SetColumnRuleWidthInternal(
      ComputedStyleInitialValues::InitialColumnRuleWidth());
  builder.SetColumnRuleColor(
      ComputedStyleInitialValues::InitialColumnRuleColor());
  builder.SetInternalVisitedColumnRuleColor(
      ComputedStyleInitialValues::InitialInternalVisitedColumnRuleColor());
  builder.SetColumnCountInternal(
      ComputedStyleInitialValues::InitialColumnCount());
  builder.SetHasAutoColumnCountInternal(
      ComputedStyleInitialValues::InitialHasAutoColumnCount());
  builder.SetHasAutoColumnWidthInternal(
      ComputedStyleInitialValues::InitialHasAutoColumnWidth());
  builder.SetHasAutoColumnHeightInternal(
      ComputedStyleInitialValues::InitialHasAutoColumnHeight());
  builder.ResetColumnFill();
  builder.ResetColumnWrap();
  builder.ResetColumnSpan();
}

void StyleAdjuster::AdjustComputedStyle(StyleResolverState& state,
                                        Element* element) {
  DCHECK(state.LayoutParentStyle());
  DCHECK(state.ParentStyle());
  ComputedStyleBuilder& builder = state.StyleBuilder();
  const ComputedStyle& parent_style = *state.ParentStyle();
  const ComputedStyle& layout_parent_style = *state.LayoutParentStyle();
  const auto* svg_element = DynamicTo<SVGElement>(element);
  const auto* styled_svg_element =
      svg_element ? To<SVGElement>(state.GetStyledElement()) : nullptr;

  if (state.IsInCanvasSubtree()) {
    builder.SetIsInCanvasSubtree(true);
  }

  auto* html_element = DynamicTo<HTMLElement>(element);
  if (html_element &&
      (builder.Display() != EDisplay::kNone ||
       element->LayoutObjectIsNeeded(builder.GetDisplayStyle()))) {
    AdjustStyleForHTMLElement(builder, *html_element);
  }

  bool is_document_element =
      element && element->GetDocument().documentElement() == element;
  bool is_in_top_layer = false;
  if (!is_document_element && element) {
    if (RuntimeEnabledFeatures::OverlayPropertyEnabled()) {
      if (builder.Overlay() == EOverlay::kAuto) {
        if (RuntimeEnabledFeatures::OverlayGlobalRuleRemovalEnabled()) {
          is_in_top_layer = element->IsInTopLayer();
        } else {
          is_in_top_layer = true;
        }
      }
    } else {
      is_in_top_layer = element->IsRenderedInTopLayer();
    }
  }

  if (builder.Display() != EDisplay::kNone) {
    // https://drafts.csswg.org/css-position-4/#top-styling
    // Elements in the top layer must be out-of-flow positioned.
    // Root elements that are in the top layer should just be left alone
    // because the fullscreen.css doesn't apply any style to them.
    //
    // Similarly, overscroll areas must be out of flow positioned with a box.
    // Note that overriding `position` like this isn't guaranteed to create an
    // out-of-flow positioned box. If it's a BR element, for instance, that is
    // not going to happen.
    if (is_in_top_layer || builder.StyleType() == kPseudoIdBackdrop ||
        (element && element->IsValidOverscrollArea())) {
      if (!builder.HasOutOfFlowPosition()) {
        builder.SetPosition(EPosition::kAbsolute);
      }
      if (builder.Display() == EDisplay::kContents) {
        // See crbug.com/1240701 for more details.
        // https://fullscreen.spec.whatwg.org/#new-stacking-layer
        // If its specified display property is contents, it computes to block.
        builder.SetDisplay(EDisplay::kBlock);
      }
    }
  }

  // Top-layer positioning must precede the SVG override, which in turn must
  // precede blockification and the other position-dependent adjustments.
  if (styled_svg_element && !styled_svg_element->IsOutermostSVGSVGElement()) {
    // Only an outermost <svg> honors CSS positioning.
    builder.SetPosition(ComputedStyleInitialValues::InitialPosition());
  }

  if (builder.Display() != EDisplay::kNone) {
    // Absolute/fixed positioned elements, floating elements and the document
    // element need block-like outside display.
    if (is_document_element ||
        (builder.Display() != EDisplay::kContents &&
         (builder.HasOutOfFlowPosition() || builder.IsFloating()))) {
      builder.SetDisplay(EquivalentBlockDisplay(builder.Display()));
    }

    // A <mtd> element creates an anonymous mrow. All children within MathML
    // objects must be blockified.
    builder.SetForcesBlockifiesChildren(IsA<MathMLTableCellElement>(element) &&
                                        builder.Display() ==
                                            EDisplay::kTableCell);
    // "math" display values on non-MathML elements compute to flow display
    // values.
    if (!IsA<MathMLElement>(element) && builder.IsDisplayMath()) {
      builder.SetDisplay(builder.Display() == EDisplay::kBlockMath
                             ? EDisplay::kBlock
                             : EDisplay::kInline);
    }

    AdjustStyleForMarker(builder, parent_style, &state.GetElement());

    if (builder.StyleType() != kPseudoIdScrollMarker) {
      AdjustStyleForDisplay(builder, layout_parent_style, element,
                            element ? &element->GetDocument() : nullptr,
                            is_in_top_layer);
    }

    if (builder.StyleType() == kPseudoIdScrollMarkerGroup) {
      // A scroll marker group always needs layout containment, since it
      // modifies its layout box structure during layout. Only in-flow
      // positioned scroll marker groups need size containment, though, since
      // the size of out-of-flow positioned scroll marker groups don't affect
      // anything on the outside (which is precisely why we DO need it for
      // in-flow groups).
      unsigned containment = builder.Contain() | kContainsLayout;
      if (!builder.HasOutOfFlowPosition()) {
        containment |= kContainsSize;
      }
      builder.SetContain(containment);
    } else if (builder.StyleType() == kPseudoIdScrollMarker) {
      // For ::scroll-marker, fall back to block / inline for list-item display
      // types.
      //
      // TODO(crbug.com/596011746): This is not from any spec, but
      // ::scroll-marker pseudo-elements don't allow an associated ::marker
      // pseudo-element, so no marker would be displayed anyway. If there's an
      // enclosing ordered <ol> list element, attaching scroll markers would
      // otherwise cause all preceding or succeeding items (depending on <ol>
      // order) to be marked for layout, which would be a bad thing to do in the
      // middle of layout (which is when ::scroll-marker pseudo-elements are
      // attached). That's also fixable (by forcing style containment), but not
      // meaningful as long as ::scroll-marker::marker isn't supported (if
      // that's even something we want).
      if (builder.Display() == EDisplay::kListItem) {
        builder.SetDisplay(EDisplay::kBlock);
      } else if (builder.Display() == EDisplay::kFlowRootListItem) {
        builder.SetDisplay(EDisplay::kFlowRoot);
      } else if (builder.Display() == EDisplay::kInlineListItem) {
        builder.SetDisplay(EDisplay::kInline);
      }
    }

    // If this is a child of a LayoutCustom, we need the name of the parent
    // layout function for invalidation purposes.
    if (layout_parent_style.IsDisplayLayoutCustom()) {
      builder.SetDisplayLayoutCustomParentName(
          layout_parent_style.DisplayLayoutCustomName());
    }

    // The root element of the main frame has no backdrop, so don't allow
    // it to have a backdrop filter either.
    if (is_document_element && builder.HasBackdropFilter() &&
        element->GetDocument().IsInMainFrame()) {
      builder.SetBackdropFilter(FilterOperations());
      builder.ClearAnimatedSource(CSSPropertyID::kBackdropFilter);
    }
  } else {
    builder.SetForcesBlockifiesChildren(false);
    builder.SetIsFlexOrGridOrCustomItem(false);
    builder.SetIsInInlinifyingDisplay(false);
    builder.SetIsContentDrawableCanvasChild(false);
  }

  // We don't adjust the first letter style earlier because we may change the
  // display setting above (including in AdjustStyleForHTMLElement()),
  // and this needs to override those changes.
  AdjustStyleForFirstLetter(builder, parent_style);

  // Apply SVG display constraints after generic display conversions, before
  // stacking-context decisions and decoration propagation consume display.
  if (svg_element) {
    AdjustStyleForSvgElement(*svg_element, styled_svg_element, builder,
                             layout_parent_style);
  }

  builder.SetForcesStackingContext(false);

  // https://github.com/WICG/html-in-canvas
  // The `content=drawable` attribute ... causes descendants of the <canvas>
  // with the `drawable` attribute to imply `isolation: isolate`.
  if (builder.IsInCanvasSubtree() && element && element->CanvasForDrawing()) {
    builder.SetIsolation(EIsolation::kIsolate);
  }

  if (layout_parent_style.AllowsZIndexOnChildren()) {
    builder.SetIsInZIndexAllowingDisplay(true);
  }
  // z-index is only applicable if positioned, or if a flex/grid/etc item.
  if (builder.GetPosition() != EPosition::kStatic ||
      layout_parent_style.AllowsZIndexOnChildren()) {
    builder.SetAllowsZIndex(true);
    if (!builder.HasAutoZIndex()) {
      builder.SetForcesStackingContext(true);
    }
  } else {
    builder.SetAllowsZIndex(false);
  }

  bool is_replaced_normal_flow_video =
      RuntimeEnabledFeatures::StackingContextIsNotStackedEnabled() &&
      IsA<HTMLVideoElement>(element) &&
      builder.GetPosition() == EPosition::kStatic &&
      element->FastHasAttribute(html_names::kControlsAttr);

  if (is_document_element || is_replaced_normal_flow_video ||
      (element && IsA<SVGForeignObjectElement>(*element)) || is_in_top_layer ||
      builder.StyleType() == kPseudoIdBackdrop ||
      builder.StyleType() == kPseudoIdViewTransition ||
      IsCanvasWithContentDrawable(element) ||
      builder.IsUnboundedElementActive()) {
    builder.SetForcesStackingContext(true);
  }

  if (builder.OverflowX() != EOverflow::kVisible ||
      builder.OverflowY() != EOverflow::kVisible) {
    AdjustOverflow(builder, element ? element : state.GetPseudoElement(),
                   state.GetDocument());
  }

  // Highlight pseudos propagate decorations with inheritance only.
  if (StopPropagateTextDecorations(builder, element) ||
      state.IsForHighlight()) {
    builder.SetBaseTextDecorationData(nullptr);
  } else {
    builder.SetBaseTextDecorationData(
        layout_parent_style.AppliedTextDecorationData());
  }

  // The computed value of currentColor for highlight pseudos is the
  // color that would have been used if no highlights were applied,
  // i.e. the originating element's color.
  if (state.IsForHighlight() && state.OriginatingElementStyle()) {
    const ComputedStyle* originating_style = state.OriginatingElementStyle();
    if (builder.ColorIsCurrentColor()) {
      builder.SetColor(originating_style->Color());
    }
    if (builder.InternalVisitedColorIsCurrentColor()) {
      builder.SetInternalVisitedColor(
          originating_style->InternalVisitedColor());
    }
  }

  // Cull out any useless layers and also repeat patterns into additional
  // layers.
  builder.AdjustBackgroundLayers();
  builder.AdjustMaskLayers();

  // A subset of CSS properties should be forced at computed value time:
  // https://drafts.csswg.org/css-color-adjust-1/#forced-colors-properties.
  AdjustForForcedColorsMode(builder, state.GetDocument());

  if (element && IsSliderContainer(*element)) {
    // NOTE: This needs to come before AdjustEffectiveTouchAction().
    AdjustSliderContainerStyle(*element, builder);
  }

  AdjustStyleForEditing(builder, element, &state);

  if (IsA<MathMLElement>(element)) {
    if (builder.Display() == EDisplay::kContents) {
      // https://drafts.csswg.org/css-display/#unbox-mathml
      builder.SetDisplay(EDisplay::kNone);
    }
  }

  if (builder.InternalOverscrollContainer() !=
          EInternalOverscrollContainer::kNone &&
      !RuntimeEnabledFeatures::OverscrollAreasEnabled(
          state.GetDocument().GetExecutionContext())) {
    builder.SetInternalOverscrollContainer(EInternalOverscrollContainer::kNone);
  }
  // If this node is an overscroll container, it marks the creation of an
  // overscroll container subtree for overscroll gestures and inertness.
  // Descendants will inherit this bit so they can quickly identify whether
  // they have an ancestor overscroll container.
  if (builder.EffectiveOverscrollContainerType() !=
      EOverscrollContainerType::kNone) {
    builder.SetIsInOverscrollContainer(true);
    // Force layout containment so the container contains its out-of-flow
    // ::-internal-overscroll-area-parent children, except when the container is
    // the document's primary <body> and is scrolled/moved by the root scroller
    // (whose ::-internal-overscroll-area-parents are fixed to the viewport; see
    // overscroll.css and LayoutObject::OverscrollAreasReparentView()). Note
    // that a fixed-positioned <body> does not establish a fixed-position
    // containing block on its own and is not moved by the root scroller, so it
    // still needs layout containment here.
    const bool is_root_scrolled_body =
        builder.GetPosition() != EPosition::kFixed &&
        BodyPropagatesOverflowToViewport(builder, parent_style, element);
    builder.SetHasLayoutContainmentForOverscrollContainer(
        !is_root_scrolled_body);
  } else {
    builder.SetIsInOverscrollContainer(parent_style.IsInOverscrollContainer());
    builder.SetHasLayoutContainmentForOverscrollContainer(false);
  }

  // If the inherited value of justify-items includes the 'legacy'
  // keyword (plus 'left', 'right' or 'center'), 'legacy' computes to
  // the the inherited value.  Otherwise, 'auto' computes to 'normal'.
  if (parent_style.JustifyItems().PositionType() == ItemPositionType::kLegacy &&
      builder.JustifyItems().GetComputedPosition() == ItemPosition::kLegacy) {
    builder.SetJustifyItems(parent_style.JustifyItems());
  }

  AdjustEffectiveTouchAction(builder, parent_style, element,
                             IsOutermostSVGElement(element));

  if (element && element->IsInShadowTree()) {
    const AtomicString& pseudo_id = element->ShadowPseudoId();
    if (!pseudo_id.IsNull()) {
      if (!builder.TextOverflow().IsClip() &&
          (pseudo_id == shadow_element_names::kPseudoInputPlaceholder ||
           pseudo_id == shadow_element_names::kPseudoInternalInputSuggested)) {
        TextControlElement* text_control =
            ToTextControl(element->OwnerShadowHost());
        DCHECK(text_control);
        // TODO(futhark@chromium.org): We force clipping text overflow for
        // focused input elements since we don't want to render ellipsis
        // during editing. We should do this as a general solution which also
        // includes contenteditable elements being edited. The computed style
        // should not change, but
        // LayoutBlockFlow::ShouldTruncateOverflowingText() should instead
        // return false when text is being edited inside that block.
        // https://crbug.com/814954
        builder.SetTextOverflow(text_control->ValueForTextOverflow());
      }
    }
  }

  if (builder.ContentVisibility() == EContentVisibility::kAuto) {
    builder.SetContainIntrinsicSizeAuto();
  }

  DCHECK(!builder.IsInInlinifyingDisplay() ||
         (!builder.HasOutOfFlowPosition() && !builder.IsFloating()));
}

bool StyleAdjuster::MayAdjustStyleForTheme(const ComputedStyle& style) {
  return style.HasAppearance();
}

bool StyleAdjuster::BodyPropagatesOverflowToViewport(
    const ComputedStyle& body_style,
    const ComputedStyle& document_element_style,
    const Element* element) {
  return BodyPropagatesOverflowToViewportInternal(
      body_style, document_element_style, element);
}

bool StyleAdjuster::BodyPropagatesOverflowToViewport(
    const ComputedStyleBuilder& body_style,
    const ComputedStyle& document_element_style,
    const Element* element) {
  return BodyPropagatesOverflowToViewportInternal(
      body_style, document_element_style, element);
}

void StyleAdjuster::RunUncacheableStyleAdjustment(
    ComputedStyleBuilder& builder,
    Element& element,
    const Element* element_or_pseudo_element,
    const Element* styled_element,
    const ComputedStyle* parent_style) {
  // Elements are almost never view transition scopes (i.e., we get an
  // early-out), so it's just as cheap to do the logic here as in
  // AdjustComputedStyle().
  if (element.GetDocument().GetViewTransitionsIfExists()) {
    if (const ViewTransition* view_transition =
            ViewTransitionUtils::GetTransition(element);
        view_transition && view_transition->Scope() == &element) {
      bool is_document_element =
          element.GetDocument().documentElement() == element;
      if (!is_document_element) {
        builder.SetHasLayoutContainmentForViewTransitionScope(true);
        if (view_transition->NeedsContainmentForDurationOfCapture() &&
            RuntimeEnabledFeatures::
                ScopedViewTransitionSizeContainmentEnabled()) {
          builder.SetHasSizeContainmentForViewTransitionScope(true);
        }
        if (!RuntimeEnabledFeatures::
                ViewTransitionEnforceScopingDuringCaptureEnabled()) {
          builder.SetViewTransitionScope(EViewTransitionScope::kAll);
        }
      }
      builder.SetForcesStackingContext(true);
    }

    // We need to use styled element here to ensure coverage for
    // pseudo-elements.
    if (styled_element &&
        ViewTransitionUtils::IsViewTransitionElementExcludingRootFromSupplement(
            *styled_element)) {
      builder.SetElementIsViewTransitionParticipant(true);
    }
  }

  // File selector buttons and ::interest-button pseudo-elements inherit
  // appearance: base from their parents/originating elements when their own
  // appearance is auto. This cannot be done via a UA style rule because both
  // auto and none appearance parents must still have auto appearance buttons.
  if (RuntimeEnabledFeatures::AppearanceBaseEnabled() &&
      builder.Appearance() == AppearanceValue::kAuto && parent_style) {
    const AtomicString& pseudo_id = element.ShadowPseudoId();
    if (pseudo_id == shadow_element_names::kPseudoFileUploadButton) {
      AppearanceValue parent_appearance = parent_style->EffectiveAppearance();
      if (parent_appearance == AppearanceValue::kNone ||
          parent_appearance == AppearanceValue::kAuto) {
        builder.SetAppearance(AppearanceValue::kAuto);
      } else if (parent_appearance == AppearanceValue::kBase) {
        builder.SetAppearance(AppearanceValue::kBase);
      }
    } else if (builder.StyleType() == kPseudoIdInterestButton &&
               parent_style->InBaseAppearance()) {
      builder.SetAppearance(AppearanceValue::kBase);
    }
  }

  // The layout theme has its own style adjustment, mostly related to
  // the appearance property (although it can also modify display,
  // seemingly for historical reasons).
  // A late display override can make repeated adjustment non-idempotent:
  // decoration propagation above sees a different display on the next pass.
  // SVG styles with appearance therefore cannot be reused incrementally.
  // TODO: Make appearance adjustment safe for incremental style reuse by
  // normalizing display before dependent adjustments.
  if (builder.Appearance() == AppearanceValue::kNone ||
      !element_or_pseudo_element) {
    builder.SetEffectiveAppearance(AppearanceValue::kNone);
  } else {
    LayoutTheme::GetTheme().AdjustStyle(*element_or_pseudo_element, builder);
  }

  bool is_media_control =
      element.ShadowPseudoId().starts_with("-webkit-media-controls");
  if (is_media_control && !builder.HasEffectiveAppearance()) {
    // For compatibility reasons if the element is a media control and the
    // -webkit-appearance is none then we should clear the background image.
    builder.MutableBackgroundInternal().ClearImage();
  }

  const Element& appearance_element =
      element_or_pseudo_element ? *element_or_pseudo_element : element;
  const bool is_interest_button =
      builder.StyleType() == kPseudoIdInterestButton;
  if (builder.HasBaseAppearance() &&
      ((is_interest_button && RuntimeEnabledFeatures::AppearanceBaseEnabled() &&
        builder.Appearance() == AppearanceValue::kBase) ||
       appearance_element.SupportsBaseAppearance(builder.Appearance()))) {
    builder.SetInBaseAppearance(true);
  }
  if (builder.InBaseAppearance() && !builder.HasBaseAppearance()) {
    // Don't allow base appearance to be inherited to elements which actually
    // support the appearance property, other than for file selector buttons
    // which must inherit base appearance from the input element.
    if ((is_interest_button ||
         appearance_element.SupportsBaseAppearance(AppearanceValue::kBase) ||
         appearance_element.SupportsBaseAppearance(
             AppearanceValue::kBaseSelect)) &&
        appearance_element.ShadowPseudoId() !=
            shadow_element_names::kPseudoFileUploadButton) {
      builder.SetInBaseAppearance(false);
    }
  }

  if (element.HasCustomStyleCallbacks()) {
    element.AdjustStyle(base::PassKey<StyleAdjuster>(), builder);
  }
}

bool StyleAdjuster::IsCacheCompatible(
    const ComputedStyle& parent_style_a,
    const ComputedStyle& layout_parent_style_a,
    const ComputedStyle& parent_style_b,
    const ComputedStyle& layout_parent_style_b) {
  if (parent_style_a.JustifyItems() != parent_style_b.JustifyItems()) {
    // There are special inheritance rules for justify-items
    // that can affect the computed values in the child.
    return false;
  }
  if (&layout_parent_style_a == &layout_parent_style_b) {
    // Short-circuit the rest below.
    return true;
  }
  if (layout_parent_style_a.Display() != layout_parent_style_b.Display() ||
      layout_parent_style_a.BlockifiesChildren() !=
          layout_parent_style_b.BlockifiesChildren() ||
      layout_parent_style_a.InlinifiesChildren() !=
          layout_parent_style_b.InlinifiesChildren() ||
      layout_parent_style_a.IsInZIndexAllowingDisplay() !=
          layout_parent_style_b.IsInZIndexAllowingDisplay()) {
    // The layout parent style's display style affects blockification,
    // stacking context, and many other things.
    return false;
  }
  if (layout_parent_style_a.GetWritingMode() !=
      layout_parent_style_b.GetWritingMode()) {
    // Changing writing-mode from the layout parent can move
    // inline to inline-block. Also, it can be simply copied down
    // to the element.
    return false;
  }
  if (layout_parent_style_a.GetTextOrientation() !=
      layout_parent_style_b.GetTextOrientation()) {
    // text-orientation can also be copied from the layout parent
    // to the element.
    return false;
  }
  if (layout_parent_style_a.CssDominantBaseline() !=
      layout_parent_style_b.CssDominantBaseline()) {
    // And similarly, CssDominantBaseline().
    return false;
  }
  if (!base::ValuesEquivalent(
          layout_parent_style_a.AppliedTextDecorationData(),
          layout_parent_style_b.AppliedTextDecorationData())) {
    // Applied text decorations are normally (but not always)
    // copied down from the layout parent.
    return false;
  }
  return true;
}

StyleAdjuster::ElementTypeForCache StyleAdjuster::GetElementTypeCacheKey(
    const StyleResolverState& state) {
  // NOTE: As described in the .h file, kIsNotElement is a special value
  // for “cannot cache style adjustment for this element”.

  const Element& element = state.GetElement();

  // Has special handling for top-layer, blockification, stacking context
  // and many other things.
  bool is_document_element = element.GetDocument().documentElement() == element;
  if (is_document_element) {
    return {ElementType::kIsNotElement};
  }

  // Has special handling in AdjustStyleForEditing().
  if (element.editContext()) {
    return {ElementType::kIsNotElement};
  }

  // Has special handling in a number of places (including depending on
  // parents' IsContentDrawable() status).
  if (state.IsInCanvasSubtree()) {
    return {ElementType::kIsNotElement};
  }

  if (element.IsInShadowTree()) {
    // Some UA shadow elements have special handling of background and
    // text-overflow, as well as special slider container style.
    // (It is possible that we could loosen this check a bit.)
    if (!element.ShadowPseudoId().IsNull()) {
      return {ElementType::kIsNotElement};
    }

    // UA media shadow boundaries have special rules around blockification
    // and text decorations.
    if (IsAtMediaUAShadowBoundary(&element)) {
      return {ElementType::kIsNotElement};
    }
  }

  // If the layout parent style inlinifies children, we need to do a tree walk
  // to find out if our (non-replaced) parent is a field set of media element
  // (see ShouldBeInlinified()).
  if (state.LayoutParentStyle()->InlinifiesChildren()) {
    return {ElementType::kIsNotElement};
  }

  // Depending on feature flags, these could make IsRenderedInTopLayer()
  // return true, which influences display and others.
  if (element.FastHasAttribute(html_names::kPopoverAttr) ||
      IsA<HTMLDialogElement>(element)) {
    return {ElementType::kIsNotElement};
  }

  // Depending on feature flags, can affect a bunch of things like
  // display and position.
  if (element.IsInTopLayer()) {
    return {ElementType::kIsNotElement};
  }

  // Overscroll areas are forced to be out of flow positioned, and overscroll
  // containers depend on the OverscrollAreas runtime feature flag.
  if (element.IsValidOverscrollArea() ||
      element.FastHasAttribute(html_names::kOverscrollcontainerAttr)) {
    return {ElementType::kIsNotElement};
  }

  switch (element.GetElementType()) {
    case ElementType::kHTMLCanvasElement:
      // <canvas> has special handling for touch-action and stacking contexts
      // depending on whether it has IsContentDrawable() or not, and also
      // CanExecuteScripts(). It seems rare enough that we don't bother checking
      // the properties on the elements, and just exclude all canvas elements.
      return {ElementType::kIsNotElement};

    case ElementType::kHTMLTextAreaElement:
      // Have special handling based on HTML attributes setting them to disabled
      // or read-only. Also, special handling of overflow and display, but this
      // is moot, as we exclude them anyway.
      return {ElementType::kIsNotElement};

    case ElementType::kHTMLVideoElement:
      // <video> can have special stacking behavior depending on the
      // controls="" attribute.
      return {ElementType::kIsNotElement};

    case ElementType::kHTMLBodyElement:
      // The primary <body> element's style adjustments (touch-action and
      // overscroll container containment) depend on the documentElement's
      // overflow and containment, which are non-inherited properties not
      // checked by IsCacheCompatible(). If style adjustment were cached for the
      // primary <body>, dynamic overflow/containment changes on <html> would
      // hit <body>'s own cached entry in MatchedPropertiesCache and skip
      // AdjustComputedStyle(). Since secondary <body> elements also cannot
      // share style adjustment with the primary <body>, don't cache style
      // adjustment for any <body> element.
      return {ElementType::kIsNotElement};

    case ElementType::kHTMLImageElement:
      if (To<HTMLImageElement>(element).IsCollapsed()) {
        // Has special display handling.
        return {ElementType::kIsNotElement};
      }
      return {element.GetElementType()};

    case ElementType::kHTMLFrameElement:
    case ElementType::kHTMLIFrameElement:
    case ElementType::kHTMLFencedFrameElement:
    case ElementType::kHTMLPersistentWidgetElement:
      // HTMLFrameOwnerElement descendants have special touch-action behavior.
      // There is also special handling of position and zoom, but this is moot,
      // as we exclude them anyway.
      return {ElementType::kIsNotElement};

    case ElementType::kHTMLFrameSetElement:
      // Special handling of position.
      return {element.GetElementType()};

    case ElementType::kHTMLInputElement: {
      // Text fields have special handling based on HTML attributes setting them
      // to disabled or read-only (and also unrevealed passwords).
      // <input type="file"> also has special handling. But we cannot take out
      // all inputs; they are so common (e.g. <input type="hidden">).
      const HTMLInputElement& input = To<HTMLInputElement>(element);
      if (input.FormControlType() == FormControlType::kInputFile ||
          input.FormControlType() == FormControlType::kInputPassword) {
        return {ElementType::kIsNotElement};
      }
      if (input.IsDisabledOrReadOnly()) {
        return {ElementType::kIsNotElement};
      }

      // There's various other handling of <input> that is different from
      // other types, but none that distinguish different inputs from each
      // other, so we can cache these.
      return {ElementType::kHTMLInputElement};
    }

    case ElementType::kHTMLTableElement:
      // Special handling of text-align.
      return {element.GetElementType()};

    case ElementType::kHTMLLegendElement:
      // Special handling of display.
      return {element.GetElementType()};

    case ElementType::kHTMLMarqueeElement:
      // Special handling of overflow.
      return {element.GetElementType()};

    case ElementType::kHTMLEmbedElement:
    case ElementType::kHTMLObjectElement:
      // Special handling of display, and sets an acceleration flag.
      return {ElementType::kHTMLEmbedElement};

    case ElementType::kHTMLBRElement:
    case ElementType::kHTMLWBRElement:
    case ElementType::kHTMLMeterElement:
    case ElementType::kHTMLProgressElement:
    case ElementType::kHTMLAudioElement:
    case ElementType::kHTMLSelectElement:
      // Special handling of display: contents. (Shared with a couple
      // of others, like kHTMLCanvasElement, that are already handled
      // specially.)
      return {ElementType::kHTMLBRElement};

    // SVG and MathML have special handling.
    case ElementType::kMathMLAnchorElement:
    case ElementType::kMathMLElement:
    case ElementType::kMathMLFractionElement:
    case ElementType::kMathMLOperatorElement:
    case ElementType::kMathMLPaddedElement:
    case ElementType::kMathMLRadicalElement:
    case ElementType::kMathMLRowElement:
    case ElementType::kMathMLScriptsElement:
    case ElementType::kMathMLSpaceElement:
    case ElementType::kMathMLTableCellElement:
    case ElementType::kMathMLTokenElement:
    case ElementType::kMathMLUnderOverElement:
      return {ElementType::kMathMLElement};

    case ElementType::kSVGSVGElement:
      if (!To<SVGSVGElement>(element).IsOutermostSVGSVGElement()) {
        // <svg> within <svg> has special handling, and as this seems
        // to be rare, we simply exclude them as a special case.
        return {ElementType::kIsNotElement};
      } else {
        // Even outermost SVG elements have special display handling.
        return {element.GetElementType()};
      }

    // SVG <use> elements can refer to other SVG elements (so they can e.g.
    // behave as a non-outermost <svg> element), and generally have
    // unpredictable behavior. (It is possible that this is too conservative.)
    case ElementType::kSVGUseElement:
      return {ElementType::kIsNotElement};

    // <g> and <tspan> have special display handling (but the same one).
    case ElementType::kSVGGElement:
    case ElementType::kSVGTSpanElement:
      return {ElementType::kSVGGElement};

    // <foreignObject> has special (different) display handling,
    // and forces a stacking context.
    case ElementType::kSVGForeignObjectElement:
      return {element.GetElementType()};

    // <text>, too, and its own special rules about columns.
    case ElementType::kSVGTextElement:
      return {element.GetElementType()};

    // The rest of the SVG elements are generally handled the same;
    // they're SVG elements, but not different from each other.
    case ElementType::kSVGAElement:
    case ElementType::kSVGAnimateElement:
    case ElementType::kSVGAnimateMotionElement:
    case ElementType::kSVGAnimateTransformElement:
    case ElementType::kSVGCircleElement:
    case ElementType::kSVGClipPathElement:
    case ElementType::kSVGDefsElement:
    case ElementType::kSVGDescElement:
    case ElementType::kSVGEllipseElement:
    case ElementType::kSVGFEBlendElement:
    case ElementType::kSVGFEColorMatrixElement:
    case ElementType::kSVGFEComponentTransferElement:
    case ElementType::kSVGFECompositeElement:
    case ElementType::kSVGFEConvolveMatrixElement:
    case ElementType::kSVGFEDiffuseLightingElement:
    case ElementType::kSVGFEDisplacementMapElement:
    case ElementType::kSVGFEDistantLightElement:
    case ElementType::kSVGFEDropShadowElement:
    case ElementType::kSVGFEFloodElement:
    case ElementType::kSVGFEFuncAElement:
    case ElementType::kSVGFEFuncBElement:
    case ElementType::kSVGFEFuncGElement:
    case ElementType::kSVGFEFuncRElement:
    case ElementType::kSVGFEGaussianBlurElement:
    case ElementType::kSVGFEImageElement:
    case ElementType::kSVGFEMergeElement:
    case ElementType::kSVGFEMergeNodeElement:
    case ElementType::kSVGFEMorphologyElement:
    case ElementType::kSVGFEOffsetElement:
    case ElementType::kSVGFEPointLightElement:
    case ElementType::kSVGFESpecularLightingElement:
    case ElementType::kSVGFESpotLightElement:
    case ElementType::kSVGFETileElement:
    case ElementType::kSVGFETurbulenceElement:
    case ElementType::kSVGFilterElement:
    case ElementType::kSVGImageElement:
    case ElementType::kSVGLinearGradientElement:
    case ElementType::kSVGLineElement:
    case ElementType::kSVGMarkerElement:
    case ElementType::kSVGMaskElement:
    case ElementType::kSVGMetadataElement:
    case ElementType::kSVGMPathElement:
    case ElementType::kSVGPathElement:
    case ElementType::kSVGPatternElement:
    case ElementType::kSVGPolygonElement:
    case ElementType::kSVGPolylineElement:
    case ElementType::kSVGRadialGradientElement:
    case ElementType::kSVGRectElement:
    case ElementType::kSVGScriptElement:
    case ElementType::kSVGSetElement:
    case ElementType::kSVGStopElement:
    case ElementType::kSVGStyleElement:
    case ElementType::kSVGSwitchElement:
    case ElementType::kSVGSymbolElement:
    case ElementType::kSVGTextPathElement:
    case ElementType::kSVGTitleElement:
    case ElementType::kSVGUnknownElement:
    case ElementType::kSVGViewElement:
      return {ElementType::kSVGAElement};

    // None of the others are treated differently from each other,
    // so we can collapse them into one for better caching.
    case ElementType::kIsNotElement:
    case ElementType::kHTMLAnchorElement:
    case ElementType::kHTMLAreaElement:
    case ElementType::kHTMLBaseElement:
    case ElementType::kHTMLBDIElement:
    case ElementType::kHTMLButtonElement:
    case ElementType::kHTMLCredentialElement:
    case ElementType::kHTMLDataElement:
    case ElementType::kHTMLDataListElement:
    case ElementType::kHTMLDetailsElement:
    case ElementType::kHTMLDialogElement:
    case ElementType::kHTMLDirectoryElement:
    case ElementType::kHTMLDivElement:
    case ElementType::kHTMLDListElement:
    case ElementType::kHTMLElement:
    case ElementType::kHTMLFieldSetElement:
    case ElementType::kHTMLFontElement:
    case ElementType::kHTMLFormElement:
    case ElementType::kHTMLGeolocationElement:
    case ElementType::kHTMLHeadElement:
    case ElementType::kHTMLHeadingElement:
    case ElementType::kHTMLHRElement:
    case ElementType::kHTMLHtmlElement:
    case ElementType::kHTMLInstallElement:
    case ElementType::kHTMLLabelElement:
    case ElementType::kHTMLLIElement:
    case ElementType::kHTMLLinkElement:
    case ElementType::kHTMLLoginElement:
    case ElementType::kHTMLMapElement:
    case ElementType::kHTMLMenuBarElement:
    case ElementType::kHTMLMenuElement:
    case ElementType::kHTMLMenuItemCheckboxElement:
    case ElementType::kHTMLMenuItemElement:
    case ElementType::kHTMLMenuItemRadioElement:
    case ElementType::kHTMLMenuListElement:
    case ElementType::kHTMLMetaElement:
    case ElementType::kHTMLModElement:
    case ElementType::kHTMLNoEmbedElement:
    case ElementType::kHTMLNoScriptElement:
    case ElementType::kHTMLOListElement:
    case ElementType::kHTMLOptGroupElement:
    case ElementType::kHTMLOptionElement:
    case ElementType::kHTMLOutputElement:
    case ElementType::kHTMLParagraphElement:
    case ElementType::kHTMLParamElement:
    case ElementType::kHTMLPictureElement:
    case ElementType::kHTMLPreElement:
    case ElementType::kHTMLQuoteElement:
    case ElementType::kHTMLRangeGroupElement:
    case ElementType::kHTMLScriptElement:
    case ElementType::kHTMLSearchElement:
    case ElementType::kHTMLSelectedContentElement:
    case ElementType::kHTMLSlotElement:
    case ElementType::kHTMLSourceElement:
    case ElementType::kHTMLSpanElement:
    case ElementType::kHTMLStyleElement:
    case ElementType::kHTMLSubMenuElement:
    case ElementType::kHTMLSummaryElement:
    case ElementType::kHTMLTableCaptionElement:
    case ElementType::kHTMLTableCellElement:
    case ElementType::kHTMLTableColElement:
    case ElementType::kHTMLTableRowElement:
    case ElementType::kHTMLTableSectionElement:
    case ElementType::kHTMLTemplateElement:
    case ElementType::kHTMLTimeElement:
    case ElementType::kHTMLTitleElement:
    case ElementType::kHTMLTrackElement:
    case ElementType::kHTMLUListElement:
    case ElementType::kHTMLUnknownElement:
    case ElementType::kHTMLUserMediaElement:
    case ElementType::kHTMLCameraElement:
    case ElementType::kHTMLMicrophoneElement:
      return {ElementType::kHTMLDivElement};

      // Don't add a default here; new SVG/MathML elements need to be different
      // from new HTML elements, even if the StyleAdjuster does not otherwise
      // care about them.
  }
}

void StyleAdjuster::AdjustOverscrollInertness(
    const StyleResolverState& state,
    std::optional<bool>& html_inert,
    bool& can_escape_overscroll_inertness) {
  DCHECK(state.HasOverscrollContainerAncestor());
  if (!RuntimeEnabledFeatures::OverscrollAreasEnabled(
          state.GetDocument().GetExecutionContext()) ||
      state.IsForPseudoElement() || html_inert.has_value()) {
    return;
  }

  OverscrollAreaTracker::AdjustInertness(state.GetElement(),
                                         *state.ParentStyle(), html_inert,
                                         can_escape_overscroll_inertness);
}

}  // namespace blink
