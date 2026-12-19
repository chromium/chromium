/*
 * Copyright (c) 2013, Opera Software ASA. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of Opera Software ASA nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
 * INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
 * STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
 * OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue.h"

#include <cmath>

#include "third_party/blink/renderer/bindings/core/v8/v8_direction_setting.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_line_align_setting.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_position_align_setting.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_autokeyword_double.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_fragment.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/node_cloning_data.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/track/text_track.h"
#include "third_party/blink/renderer/core/html/track/text_track_cue_list.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_cue_box.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_element.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_parser.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_region.h"
#include "third_party/blink/renderer/core/html/track/vtt/vtt_scanner.h"
#include "third_party/blink/renderer/platform/bindings/exception_messages.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/bidi_paragraph.h"
#include "third_party/blink/renderer/platform/wtf/math_extras.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

namespace {

bool ScanRun(VTTScanner& scanner, StringView str) {
  return scanner.Scan(str) && scanner.IsAtEnd();
}

bool ScanRun(VTTScanner& scanner, AlignSetting align) {
  return ScanRun(scanner, V8AlignSetting(align).AsStringView());
}

constexpr auto kDisplayWritingModeMap = std::to_array<CSSValueID>(
    {CSSValueID::kHorizontalTb, CSSValueID::kVerticalRl,
     CSSValueID::kVerticalLr});
static_assert(std::size(kDisplayWritingModeMap) ==
                  static_cast<size_t>(VTTCue::WritingDirection::kMaxValue) + 1,
              "displayWritingModeMap should have the same number of elements "
              "as VTTCue::NumberOfWritingDirections");

constexpr auto kDisplayAlignmentMap = std::to_array<CSSValueID>(
    {CSSValueID::kStart, CSSValueID::kCenter, CSSValueID::kEnd,
     CSSValueID::kLeft, CSSValueID::kRight});
static_assert(std::size(kDisplayAlignmentMap) == V8AlignSetting::kEnumSize,
              "displayAlignmentMap should have the same number of elements as "
              "VTTCue::NumberOfAlignments");

String VerticalGrowingLeftKeyword() {
  return String::FromLiteral<"rl">();
}

String VerticalGrowingRightKeyword() {
  return String::FromLiteral<"lr">();
}

bool IsInvalidPercentage(double value) {
  DCHECK(std::isfinite(value));
  return value < 0 || value > 100;
}

bool IsInvalidPercentage(double value, ExceptionState& exception_state) {
  if (IsInvalidPercentage(value)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kIndexSizeError,
        ExceptionMessages::IndexOutsideRange<double>(
            "value", value, 0, ExceptionMessages::kInclusiveBound, 100,
            ExceptionMessages::kInclusiveBound));
    return true;
  }
  return false;
}

}  // namespace

VTTCueBackgroundBox::VTTCueBackgroundBox(Document& document)
    : HTMLDivElement(document) {
  SetShadowPseudoId(TextTrackCue::CueShadowPseudoId());
  SetHasCustomStyleCallbacks();
}

void VTTCueBackgroundBox::Trace(Visitor* visitor) const {
  visitor->Trace(track_);
  HTMLDivElement::Trace(visitor);
}

void VTTCueBackgroundBox::DidRecalcStyle(const StyleRecalcChange change) {
  HTMLDivElement::DidRecalcStyle(change);
  if (auto* vtt_cue_box = DynamicTo<VTTCueBox>(parentNode()))
    vtt_cue_box->RevertAdjustment();
}

void VTTCueBackgroundBox::SetTrack(TextTrack* track) {
  track_ = track;
}

// static
VTTCue* VTTCue::Create(Document& document,
                       double start_time,
                       double end_time,
                       const String& text,
                       ExceptionState& exception_state) {
  // https://w3c.github.io/webvtt/#dom-vttcue-vttcue
  // endTime: NaN and -Infinity are invalid; +Infinity is valid (unbounded cue).
  // startTime needs no check here: unlike endTime it is not declared
  // `unrestricted double` in the IDL, so the bindings layer already rejects
  // non-finite values with a TypeError.
  if (std::isnan(end_time) ||
      end_time == -std::numeric_limits<double>::infinity()) {
    exception_state.ThrowTypeError(
        ExceptionMessages::NotAFiniteNumber(end_time, "endTime"));
    return nullptr;
  }
  return VTTCue::Create(document, start_time, end_time, text);
}

VTTCue::VTTCue(Document& document,
               double start_time,
               double end_time,
               const String& text)
    : TextTrackCue(start_time, end_time),
      text_(text),
      line_position_(std::numeric_limits<double>::quiet_NaN()),
      text_position_(std::numeric_limits<double>::quiet_NaN()),
      cue_size_(100),
      writing_direction_(WritingDirection::kHorizontal),
      vtt_node_tree_(nullptr),
      cue_background_box_(MakeGarbageCollected<VTTCueBackgroundBox>(document)),
      snap_to_lines_(true),
      display_tree_should_change_(true) {
  UseCounter::Count(document, WebFeature::kVTTCue);
}

VTTCue::~VTTCue() = default;

#ifndef NDEBUG
String VTTCue::ToString() const {
  return Format("{:p} id={} interval={:f}-->{:f} cue={})", this, id(),
                startTime(), endTime(), text());
}
#endif

void VTTCue::SetTrack(TextTrack* track) {
  if (this->track() == track) {
    return;
  }
  TextTrackCue::SetTrack(track);
  cue_background_box_->SetTrack(track);
  if (vtt_node_tree_) {
    for (VTTElement& vtt_element :
         Traversal<VTTElement>::DescendantsOf(*vtt_node_tree_)) {
      vtt_element.SetTrack(track);
    }
  }
  for (VTTElement& vtt_element :
       Traversal<VTTElement>::DescendantsOf(*cue_background_box_)) {
    vtt_element.SetTrack(track);
  }
  display_tree_should_change_ = true;
}

void VTTCue::CueDidChange(CueMutationAffectsOrder affects_order) {
  display_tree_should_change_ = true;
  TextTrackCue::CueDidChange(affects_order);
}

V8DirectionSetting VTTCue::vertical() const {
  switch (writing_direction_) {
    case WritingDirection::kHorizontal:
      return V8DirectionSetting(V8DirectionSetting::Enum::k);
    case WritingDirection::kVerticalGrowingLeft:
      return V8DirectionSetting(V8DirectionSetting::Enum::kRl);
    case WritingDirection::kVerticalGrowingRight:
      return V8DirectionSetting(V8DirectionSetting::Enum::kLr);
  }
  NOTREACHED();
}

void VTTCue::setVertical(const V8DirectionSetting& value) {
  WritingDirection direction = writing_direction_;
  switch (value.AsEnum()) {
    case V8DirectionSetting::Enum::k:
      direction = WritingDirection::kHorizontal;
      break;
    case V8DirectionSetting::Enum::kRl:
      direction = WritingDirection::kVerticalGrowingLeft;
      break;
    case V8DirectionSetting::Enum::kLr:
      direction = WritingDirection::kVerticalGrowingRight;
      break;
    default:
      NOTREACHED();
  }

  if (direction == writing_direction_)
    return;

  CueWillChange();
  writing_direction_ = direction;
  CueDidChange();
}

void VTTCue::setSnapToLines(bool value) {
  if (snap_to_lines_ == value)
    return;

  CueWillChange();
  snap_to_lines_ = value;
  CueDidChange();
}

bool VTTCue::LineIsAuto() const {
  return std::isnan(line_position_);
}

V8UnionAutoKeywordOrDouble::Ret VTTCue::line(ScriptState* script_state) const {
  if (LineIsAuto()) {
    return V8UnionAutoKeywordOrDouble::Ret(
        script_state, V8AutoKeyword(V8AutoKeyword::Enum::kAuto));
  }
  return V8UnionAutoKeywordOrDouble::Ret(script_state, line_position_);
}

void VTTCue::setLine(const V8UnionAutoKeywordOrDouble* position) {
  // http://dev.w3.org/html5/webvtt/#dfn-vttcue-line
  // On setting, the WebVTT cue line must be set to the new value; if the new
  // value is the string "auto", then it must be interpreted as the special
  // value auto.  ("auto" is translated to NaN.)
  double line_position = 0;
  switch (position->GetContentType()) {
    case V8UnionAutoKeywordOrDouble::ContentType::kAutoKeyword: {
      if (LineIsAuto())
        return;
      line_position = std::numeric_limits<double>::quiet_NaN();
      break;
    }
    case V8UnionAutoKeywordOrDouble::ContentType::kDouble: {
      line_position = position->GetAsDouble();
      if (line_position_ == line_position)
        return;
      break;
    }
  }

  CueWillChange();
  line_position_ = line_position;
  CueDidChange();
}

V8LineAlignSetting VTTCue::lineAlign() const {
  return V8LineAlignSetting(line_align_);
}

void VTTCue::setLineAlign(const V8LineAlignSetting& value) {
  LineAlignSetting alignment = value.AsEnum();
  if (alignment == line_align_) {
    return;
  }

  CueWillChange();
  line_align_ = alignment;
  CueDidChange();
}

bool VTTCue::TextPositionIsAuto() const {
  return std::isnan(text_position_);
}

V8UnionAutoKeywordOrDouble::Ret VTTCue::position(
    ScriptState* script_state) const {
  if (TextPositionIsAuto()) {
    return V8UnionAutoKeywordOrDouble::Ret(
        script_state, V8AutoKeyword(V8AutoKeyword::Enum::kAuto));
  }
  return V8UnionAutoKeywordOrDouble::Ret(script_state, text_position_);
}

void VTTCue::setPosition(const V8UnionAutoKeywordOrDouble* position,
                         ExceptionState& exception_state) {
  // http://dev.w3.org/html5/webvtt/#dfn-vttcue-position
  // On setting, if the new value is negative or greater than 100, then an
  // IndexSizeError exception must be thrown. Otherwise, the WebVTT cue
  // position must be set to the new value; if the new value is the string
  // "auto", then it must be interpreted as the special value auto.
  double text_position = 0;
  switch (position->GetContentType()) {
    case V8UnionAutoKeywordOrDouble::ContentType::kAutoKeyword: {
      if (TextPositionIsAuto())
        return;
      text_position = std::numeric_limits<double>::quiet_NaN();
      break;
    }
    case V8UnionAutoKeywordOrDouble::ContentType::kDouble: {
      text_position = position->GetAsDouble();
      if (IsInvalidPercentage(text_position, exception_state))
        return;
      if (text_position_ == text_position)
        return;
      break;
    }
  }

  CueWillChange();
  text_position_ = text_position;
  CueDidChange();
}

V8PositionAlignSetting VTTCue::positionAlign() const {
  return V8PositionAlignSetting(position_align_);
}

void VTTCue::setPositionAlign(const V8PositionAlignSetting& value) {
  PositionAlignSetting alignment = value.AsEnum();
  if (alignment == position_align_) {
    return;
  }

  CueWillChange();
  position_align_ = alignment;
  CueDidChange();
}

void VTTCue::setSize(double size, ExceptionState& exception_state) {
  // http://dev.w3.org/html5/webvtt/#dfn-vttcue-size
  // On setting, if the new value is negative or greater than 100, then throw
  // an IndexSizeError exception.
  if (IsInvalidPercentage(size, exception_state))
    return;

  // Otherwise, set the WebVTT cue size to the new value.
  if (cue_size_ == size)
    return;

  CueWillChange();
  cue_size_ = size;
  CueDidChange();
}

V8AlignSetting VTTCue::align() const {
  return V8AlignSetting(cue_alignment_);
}

void VTTCue::setAlign(const V8AlignSetting& value) {
  AlignSetting alignment = value.AsEnum();
  if (alignment == cue_alignment_)
    return;

  CueWillChange();
  cue_alignment_ = alignment;
  CueDidChange();
}

void VTTCue::setText(const String& text) {
  if (text_ == text)
    return;

  CueWillChange();
  // Clear the document fragment but don't bother to create it again just yet as
  // we can do that when it is requested.
  vtt_node_tree_ = nullptr;
  text_ = text;
  CueDidChange();
}

void VTTCue::CreateVTTNodeTree() {
  if (!vtt_node_tree_) {
    vtt_node_tree_ = VTTParser::CreateDocumentFragmentFromCueText(
        GetDocument(), text_, this->track());
    cue_background_box_->SetTrack(this->track());
  }
}

void VTTCue::CopyVTTNodeToDOMTree(ContainerNode* vtt_node,
                                  ContainerNode* parent) {
  for (Node* node = vtt_node->firstChild(); node; node = node->nextSibling()) {
    Node* cloned_node;
    if (auto* vtt_element = DynamicTo<VTTElement>(node))
      cloned_node = vtt_element->CreateEquivalentHTMLElement(GetDocument());
    else
      cloned_node = node->cloneNode(false);
    parent->AppendChild(cloned_node);
    auto* container_node = DynamicTo<ContainerNode>(node);
    if (container_node)
      CopyVTTNodeToDOMTree(container_node, To<ContainerNode>(cloned_node));
  }
}

DocumentFragment* VTTCue::getCueAsHTML() {
  CreateVTTNodeTree();
  DocumentFragment* cloned_fragment = DocumentFragment::Create(GetDocument());
  CopyVTTNodeToDOMTree(vtt_node_tree_.Get(), cloned_fragment);
  return cloned_fragment;
}

void VTTCue::setRegion(VTTRegion* region) {
  if (region_ == region)
    return;
  CueWillChange();
  region_ = region;
  CueDidChange();
}

double VTTCue::CalculateComputedLinePosition() const {
  // http://dev.w3.org/html5/webvtt/#dfn-cue-computed-line
  // A WebVTT cue has a computed line whose value is that returned by the
  // following algorithm, which is defined in terms of the other aspects of
  // the cue:

  // 1. If the line is numeric, the WebVTT cue snap-to-lines flag of the
  //    WebVTT cue is not set, and the line is negative or greater than 100,
  //    then return 100 and abort these steps.
  if (!LineIsAuto() && !snap_to_lines_ && IsInvalidPercentage(line_position_))
    return 100;

  // 2. If the line is numeric, return the value of the WebVTT cue line and
  //    abort these steps. (Either the WebVTT cue snap-to-lines flag is set,
  //    so any value, not just those in the range 0..100, is valid, or the
  //    value is in the range 0..100 and is thus valid regardless of the
  //    value of that flag.)
  if (!LineIsAuto())
    return line_position_;

  // 3. If the WebVTT cue snap-to-lines flag of the WebVTT cue is not set,
  //    return the value 100 and abort these steps. (The WebVTT cue line is
  //    the special value auto.)
  if (!snap_to_lines_)
    return 100;

  // 4. Let cue be the WebVTT cue.
  // 5. If cue is not in a list of cues of a text track, or if that text
  //    track is not in the list of text tracks of a media element, return -1
  //    and abort these steps.
  if (!track())
    return -1;

  // 6. Let track be the text track whose list of cues the cue is in.
  // 7. Let n be the number of text tracks whose text track mode is showing
  //    and that are in the media element's list of text tracks before track.
  int n = track()->TrackIndexRelativeToRenderedTracks();

  // 8. Increment n by one. / 9. Negate n. / 10. Return n.
  n++;
  n = -n;
  return n;
}

static CSSValueID DetermineTextDirection(DocumentFragment* vtt_root) {
  DCHECK(vtt_root);

  // Apply the Unicode Bidirectional Algorithm's Paragraph Level steps to the
  // concatenation of the values of each WebVTT Text Object in nodes, in a
  // pre-order, depth-first traversal, excluding WebVTT Ruby Text Objects and
  // their descendants.
  TextDirection text_direction = TextDirection::kLtr;
  Node* node = NodeTraversal::Next(*vtt_root);
  while (node) {
    DCHECK(node->IsDescendantOf(vtt_root));

    if (node->IsTextNode()) {
      if (const std::optional<TextDirection> node_direction =
              BidiParagraph::BaseDirectionForString(node->nodeValue())) {
        text_direction = *node_direction;
        break;
      }
    } else if (auto* vtt_element = DynamicTo<VTTElement>(node)) {
      if (vtt_element->GetVttNodeType() == VttNodeType::kRubyText) {
        node = NodeTraversal::NextSkippingChildren(*node);
        continue;
      }
    }

    node = NodeTraversal::Next(*node);
  }
  return IsLtr(text_direction) ? CSSValueID::kLtr : CSSValueID::kRtl;
}

double VTTCue::CalculateComputedTextPosition() const {
  // https://w3c.github.io/webvtt/#cue-computed-position

  // 1. If the position is numeric, then return the value of the position and
  // abort these steps. (Otherwise, the position is the special value auto.)
  if (!TextPositionIsAuto())
    return text_position_;

  switch (cue_alignment_) {
    // 2. If the cue text alignment is start or left, return 0 and abort these
    // steps.
    case AlignSetting::kStart:
    case AlignSetting::kLeft:
      return 0;
    // 3. If the cue text alignment is end or right, return 100 and abort these
    // steps.
    case AlignSetting::kEnd:
    case AlignSetting::kRight:
      return 100;
    // 4. If the cue text alignment is center, return 50 and abort these steps.
    case AlignSetting::kCenter:
      return 50;
    default:
      NOTREACHED();
  }
}

// https://w3c.github.io/webvtt/#cue-computed-position-alignment
// The computed position alignment of a WebVTT cue is:
// 1. If the WebVTT cue position alignment is not "auto", return it.
// 2. If the cue text alignment is "left", return "line-left".
// 3. If the cue text alignment is "right", return "line-right".
// 4. If the cue text alignment is "start":
//    - if base direction is LTR, return "line-left".
//    - if base direction is RTL, return "line-right".
// 5. If the cue text alignment is "end":
//    - if base direction is LTR, return "line-right".
//    - if base direction is RTL, return "line-left".
// 6. Otherwise (center), return "center".
PositionAlignSetting VTTCue::CalculateComputedPositionAlignment(
    CSSValueID base_direction) const {
  if (position_align_ != PositionAlignSetting::kAuto) {
    return position_align_;
  }
  const bool is_ltr = (base_direction != CSSValueID::kRtl);
  switch (cue_alignment_) {
    case AlignSetting::kLeft:
      return PositionAlignSetting::kLineLeft;
    case AlignSetting::kRight:
      return PositionAlignSetting::kLineRight;
    case AlignSetting::kStart:
      return is_ltr ? PositionAlignSetting::kLineLeft
                    : PositionAlignSetting::kLineRight;
    case AlignSetting::kEnd:
      return is_ltr ? PositionAlignSetting::kLineRight
                    : PositionAlignSetting::kLineLeft;
    case AlignSetting::kCenter:
      return PositionAlignSetting::kCenter;
  }
}

// Resolves the cue text alignment to one of the values {start, end, center}.
// Only used when WebVTTCueLayoutByPositionAlignment is disabled, to preserve
// the pre-spec cue sizing and placement for the kill switch.
AlignSetting VTTCue::CalculateComputedCueAlignment() const {
  switch (cue_alignment_) {
    case AlignSetting::kLeft:
      return AlignSetting::kStart;
    case AlignSetting::kRight:
      return AlignSetting::kEnd;
    default:
      return cue_alignment_;
  }
}

VTTDisplayParameters::VTTDisplayParameters()
    : size(std::numeric_limits<float>::quiet_NaN()),
      direction(CSSValueID::kNone),
      text_align(CSSValueID::kNone),
      writing_mode(CSSValueID::kNone),
      snap_to_lines_position(std::numeric_limits<float>::quiet_NaN()) {}

VTTDisplayParameters VTTCue::CalculateDisplayParameters() const {
  // https://w3c.github.io/webvtt/#apply-webvtt-cue-settings

  VTTDisplayParameters display_parameters;

  // Step 1: Determine the WebVTT cue writing direction.
  // Step 2: Determine the text direction of the cue text (for bidi).
  display_parameters.direction = DetermineTextDirection(vtt_node_tree_.Get());

  if (display_parameters.direction == CSSValueID::kRtl)
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderRtl);

  // Note: The 'text-align' property is determined from the cue text alignment
  // (not the computed position alignment) so that VTTCueBox::ApplyCSSProperties
  // need not have access to a VTTCue.
  display_parameters.text_align =
      kDisplayAlignmentMap[static_cast<size_t>(cue_alignment_)];

  // Step 3: Determine writing-mode from the cue writing direction.
  // If horizontal -> 'horizontal-tb'; vertical growing left -> 'vertical-rl';
  // vertical growing right -> 'vertical-lr'.
  display_parameters.writing_mode =
      kDisplayWritingModeMap[static_cast<size_t>(writing_direction_)];

  // Step 7 (of apply-webvtt-cue-settings): Let cue position be the computed
  // position of the cue.
  const double computed_text_position = CalculateComputedTextPosition();

  if (RuntimeEnabledFeatures::WebVTTCueLayoutByPositionAlignmentEnabled()) {
    // https://w3c.github.io/webvtt/#cue-computed-position-alignment
    // Compute the position alignment using the positionAlign attribute and the
    // cue text alignment (with base direction for start/end resolution).
    const PositionAlignSetting computed_position_alignment =
        CalculateComputedPositionAlignment(display_parameters.direction);

    // Step 7.2: Determine the value of maximum size using the computed
    // position alignment:
    // - If computed position alignment is "line-left":
    //     maximum size = (100 - cue position)%.
    // - If computed position alignment is "line-right":
    //     maximum size = cue position%.
    // - If computed position alignment is "center":
    //     maximum size = twice the distance from cue position to the nearest
    //     edge = 2 * min(cue position, 100 - cue position)%.
    double maximum_size;
    switch (computed_position_alignment) {
      case PositionAlignSetting::kLineLeft:
        maximum_size = 100 - computed_text_position;
        break;
      case PositionAlignSetting::kLineRight:
        maximum_size = computed_text_position;
        break;
      case PositionAlignSetting::kCenter:
        maximum_size =
            std::min(computed_text_position, 100 - computed_text_position) * 2;
        break;
      case PositionAlignSetting::kAuto:
        NOTREACHED();
    }

    // Step 7.3: If the cue size is less than maximum size, then let size be
    // the cue size. Otherwise, let size be maximum size.
    display_parameters.size = std::min(cue_size_, maximum_size);

    // Step 7.4: If the cue writing direction is horizontal, then let width be
    // 'size vw' and height be 'auto'. Otherwise, let width be 'auto' and
    // height be 'size vh'. (Emulated in VTTCueBox::ApplyCSSProperties.)

    // Step 10: Determine the position offset using the computed position
    // alignment:
    // - "line-left":  offset = 0     -> inline-start edge anchored at
    //   position.
    // - "line-right": offset = width -> inline-end edge anchored at position.
    // - "center":     offset = width/2 -> midpoint anchored at position.
    // Then the inline-start position = cue position - offset.
    double offset;
    switch (computed_position_alignment) {
      case PositionAlignSetting::kLineLeft:
        offset = 0;
        break;
      case PositionAlignSetting::kLineRight:
        offset = display_parameters.size;
        break;
      case PositionAlignSetting::kCenter:
        offset = display_parameters.size / 2;
        break;
      case PositionAlignSetting::kAuto:
        NOTREACHED();
    }
    if (writing_direction_ == WritingDirection::kHorizontal) {
      display_parameters.position.set_x(computed_text_position - offset);
    } else {
      // Vertical writing modes: the position axis is the block axis (y for
      // horizontal-tb, x otherwise), and the same offset rule applies.
      display_parameters.position.set_y(computed_text_position - offset);
    }
  } else {
    // Kill switch (WebVTTCueLayoutByPositionAlignment disabled): preserve the
    // pre-spec behavior that derived maximum size and the box offset from the
    // cue text alignment.
    AlignSetting computed_cue_alignment = CalculateComputedCueAlignment();

    // 4. Determine the value of maximum size for cue as per the appropriate
    // rules from the following list:
    double maximum_size = computed_text_position;
    if (computed_cue_alignment == AlignSetting::kStart) {
      maximum_size = 100 - computed_text_position;
    } else if (computed_cue_alignment == AlignSetting::kEnd) {
      maximum_size = computed_text_position;
    } else if (computed_cue_alignment == AlignSetting::kCenter) {
      maximum_size = computed_text_position <= 50
                         ? computed_text_position
                         : (100 - computed_text_position);
      maximum_size = maximum_size * 2;
    } else {
      NOTREACHED();
    }

    // 5. If the cue size is less than maximum size, then let size
    // be cue size. Otherwise, let size be maximum size.
    display_parameters.size = std::min(cue_size_, maximum_size);

    // 6. If the cue writing direction is horizontal, then let width
    // be 'size vw' and height be 'auto'. Otherwise, let width be 'auto' and
    // height be 'size vh'. (These are CSS values used by the next section to
    // set CSS properties for the rendering; 'vw' and 'vh' are CSS units.)
    // (Emulated in VTTCueBox::applyCSSProperties.)

    // 7. Determine the value of x-position or y-position for cue as per the
    // appropriate rules from the following list:
    if (writing_direction_ == WritingDirection::kHorizontal) {
      switch (computed_cue_alignment) {
        case AlignSetting::kStart:
          display_parameters.position.set_x(computed_text_position);
          break;
        case AlignSetting::kEnd:
          display_parameters.position.set_x(computed_text_position -
                                            display_parameters.size);
          break;
        case AlignSetting::kCenter:
          display_parameters.position.set_x(computed_text_position -
                                            display_parameters.size / 2);
          break;
        default:
          NOTREACHED();
      }
    } else {
      // Cases for writing_direction_ being kVerticalGrowing{Left|Right}
      switch (computed_cue_alignment) {
        case AlignSetting::kStart:
          display_parameters.position.set_y(computed_text_position);
          break;
        case AlignSetting::kEnd:
          display_parameters.position.set_y(computed_text_position -
                                            display_parameters.size);
          break;
        case AlignSetting::kCenter:
          display_parameters.position.set_y(computed_text_position -
                                            display_parameters.size / 2);
          break;
        default:
          NOTREACHED();
      }
    }
  }

  // A cue has a computed line whose value is defined in terms of
  // the other aspects of the cue.
  double computed_line_position = CalculateComputedLinePosition();

  // 8. Determine the value of whichever of x-position or y-position is not
  // yet calculated for cue as per the appropriate rules from the following
  // list:
  if (!snap_to_lines_) {
    if (writing_direction_ == WritingDirection::kHorizontal)
      display_parameters.position.set_y(computed_line_position);
    else
      display_parameters.position.set_x(computed_line_position);
  } else {
    if (writing_direction_ == WritingDirection::kHorizontal)
      display_parameters.position.set_y(0);
    else
      display_parameters.position.set_x(0);
  }

  // Step 9 not implemented (margin == 0).

  // The snap-to-lines position is propagated to VttCueLayoutAlgorithm.
  display_parameters.snap_to_lines_position =
      snap_to_lines_ ? computed_line_position
                     : std::numeric_limits<float>::quiet_NaN();

  display_parameters.line_align = line_align_;

  DCHECK(std::isfinite(display_parameters.size));
  DCHECK_NE(display_parameters.direction, CSSValueID::kNone);
  DCHECK_NE(display_parameters.writing_mode, CSSValueID::kNone);
  return display_parameters;
}

void VTTCue::UpdatePastAndFutureNodes(double movie_time) {
  DCHECK(IsActive());

  // An active cue may still not have a display tree, e.g. if its track is
  // hidden or if the track belongs to an audio element.
  if (!display_tree_)
    return;

  // FIXME: Per spec it's possible for neither :past nor :future to match, but
  // as implemented here and in SelectorChecker they are simply each others
  // negations. For a cue with no internal timestamps, :past will match but
  // should not per spec. :future is correct, however. See the spec bug to
  // determine what the correct behavior should be:
  // https://www.w3.org/Bugs/Public/show_bug.cgi?id=28237

  bool is_past_node = true;
  double current_timestamp = startTime();
  if (current_timestamp > movie_time)
    is_past_node = false;

  for (Node& child : NodeTraversal::DescendantsOf(*display_tree_)) {
    if (child.nodeName() == "timestamp") {
      bool check =
          VTTParser::CollectTimeStamp(child.nodeValue(), current_timestamp);
      DCHECK(check);

      if (current_timestamp > movie_time)
        is_past_node = false;
    }

    if (auto* child_vtt_element = DynamicTo<VTTElement>(child)) {
      child_vtt_element->SetIsPastNode(is_past_node);
    }
  }
}

std::optional<double> VTTCue::GetNextIntraCueTime(double movie_time) const {
  if (!display_tree_) {
    return std::nullopt;
  }

  // Iterate through children once, since in a well-formed VTTCue
  // timestamps will always increase.
  for (Node const& child : NodeTraversal::DescendantsOf(*display_tree_)) {
    if (child.nodeName() == "timestamp") {
      double timestamp = -1;
      bool const check =
          VTTParser::CollectTimeStamp(child.nodeValue(), timestamp);
      DCHECK(check);

      if (timestamp > movie_time) {
        if (timestamp < endTime()) {
          return timestamp;
        } else {
          // Timestamps should never be greater than the end time of the VTTCue.
          return std::nullopt;
        }
      }
    }
  }

  return std::nullopt;
}

bool VTTCue::IsRenderableFor(const HTMLMediaElement* media_element) const {
  const TextTrack* current_track = track();
  return IsActive() && current_track && current_track->IsRendered() &&
         current_track->MediaElement() == media_element;
}

VTTCueBox* VTTCue::GetDisplayTree() {
  DCHECK(track() && track()->IsRendered() && IsActive());

  if (!display_tree_) {
    display_tree_ = MakeGarbageCollected<VTTCueBox>(GetDocument());
    display_tree_->AppendChild(cue_background_box_);
  }

  DCHECK_EQ(display_tree_->firstChild(), cue_background_box_);

  if (!display_tree_should_change_)
    return display_tree_.Get();

  const HTMLMediaElement* media_element = track()->MediaElement();

  // RemoveChildren() may synchronously dispatch blur/focusout events or notify
  // IdTargetObserver, which can deactivate, move, or rebuild this cue.
  cue_background_box_->RemoveChildren();
  if (!IsRenderableFor(media_element)) {
    return nullptr;
  }
  if (!display_tree_should_change_) {
    return display_tree_;
  }
  CreateVTTNodeTree();
  if (!region()) {
    VTTDisplayParameters display_parameters = CalculateDisplayParameters();
    display_tree_->ApplyCSSProperties(display_parameters);
  } else {
    display_tree_->SetInlineStyleProperty(CSSPropertyID::kPosition,
                                          CSSValueID::kRelative);
  }

  NodeCloningData data{CloneOption::kIncludeDescendants};
  display_tree_should_change_ = false;
  if (id().empty()) {
    cue_background_box_->CloneChildNodesFrom(*vtt_node_tree_, data,
                                             /*fallback_registry*/ nullptr);
  } else {
    // Populate element ids on a disconnected fragment so IdTargetObserver
    // cannot run synchronously during traversal or in
    // UpdatePastAndFutureNodes().
    auto* fragment = DocumentFragment::Create(GetDocument());
    fragment->CloneChildNodesFrom(*vtt_node_tree_, data,
                                  /*fallback_registry*/ nullptr);
    // Make an element id match a cue id for style matching purposes.
    for (VTTElement& vtt_element :
         Traversal<VTTElement>::DescendantsOf(*fragment)) {
      vtt_element.SetIdAttribute(id());
    }
    cue_background_box_->AppendChild(fragment);
    // Appending elements with ids into a connected tree can synchronously
    // notify IdTargetObserver and re-entrantly mutate, deactivate, or move
    // this cue.
    if (!IsRenderableFor(media_element) || display_tree_should_change_) {
      return nullptr;
    }
  }

  return display_tree_.Get();
}

void VTTCue::RemoveDisplayTree(RemovalNotification removal_notification) {
  if (!display_tree_)
    return;
  if (removal_notification == kNotifyRegion) {
    // The region needs to be informed about the cue removal.
    if (region())
      region()->WillRemoveVTTCueBox(display_tree_);
  }
  display_tree_->remove(ASSERT_NO_EXCEPTION);
}

void VTTCue::UpdateDisplay(HTMLDivElement& container) {
  DCHECK(track() && track()->IsRendered() && IsActive());

  UseCounter::Count(GetDocument(), WebFeature::kVTTCueRender);

  if (writing_direction_ != WritingDirection::kHorizontal)
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderVertical);

  if (!snap_to_lines_)
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderSnapToLinesFalse);

  if (!LineIsAuto())
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderLineNotAuto);

  if (TextPositionIsAuto())
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderPositionNot50);

  if (cue_size_ != 100)
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderSizeNot100);

  if (cue_alignment_ != AlignSetting::kCenter)
    UseCounter::Count(GetDocument(), WebFeature::kVTTCueRenderAlignNotCenter);

  VTTCueBox* display_box = GetDisplayTree();
  if (!display_box || !IsActive() || !track() || !track()->IsRendered()) {
    return;
  }
  if (!region()) {
    if (display_box->HasChildren() && !container.contains(display_box)) {
      // Note: the display tree of a cue is removed when the active flag of the
      // cue is unset.
      container.AppendChild(display_box);
    }
  } else {
    HTMLDivElement* region_node = region()->GetDisplayTree(GetDocument());

    // Append the region to the viewport, if it was not already.
    if (!container.contains(region_node))
      container.AppendChild(region_node);

    region()->AppendVTTCueBox(display_box);
  }
}

VTTCue::CueSetting VTTCue::SettingName(VTTScanner& input) const {
  CueSetting parsed_setting = CueSetting::kNone;
  if (input.Scan("vertical")) {
    parsed_setting = CueSetting::kVertical;
  } else if (input.Scan("line")) {
    parsed_setting = CueSetting::kLine;
  } else if (input.Scan("position")) {
    parsed_setting = CueSetting::kPosition;
  } else if (input.Scan("size")) {
    parsed_setting = CueSetting::kSize;
  } else if (input.Scan("align")) {
    parsed_setting = CueSetting::kAlign;
  } else if (RuntimeEnabledFeatures::WebVTTRegionsEnabled() &&
             input.Scan("region")) {
    parsed_setting = CueSetting::kRegionId;
  }
  // Verify that a ':' follows.
  if (parsed_setting != CueSetting::kNone && input.Scan(':'))
    return parsed_setting;
  return CueSetting::kNone;
}

static bool ScanPercentage(VTTScanner& input, double& number) {
  // http://dev.w3.org/html5/webvtt/#dfn-parse-a-percentage-string

  // 1. Let input be the string being parsed.
  // 2. If input contains any characters other than U+0025 PERCENT SIGN
  //    characters (%), U+002E DOT characters (.) and ASCII digits, then
  //    fail.
  // 3. If input does not contain at least one ASCII digit, then fail.
  // 4. If input contains more than one U+002E DOT character (.), then fail.
  // 5. If any character in input other than the last character is a U+0025
  //    PERCENT SIGN character (%), then fail.
  // 6. If the last character in input is not a U+0025 PERCENT SIGN character
  //    (%), then fail.
  // 7. Ignoring the trailing percent sign, interpret input as a real
  //    number. Let that number be the percentage.
  // 8. If percentage is outside the range 0..100, then fail.
  // 9. Return percentage.
  return input.ScanPercentage(number) && !IsInvalidPercentage(number);
}

void VTTCue::ParseSettings(const VTTRegionMap* region_map,
                           const String& input_string) {
  VTTScanner input(input_string);

  while (!input.IsAtEnd()) {
    // The WebVTT cue settings part of a WebVTT cue consists of zero or more of
    // the following components, in any order, separated from each other by one
    // or more U+0020 SPACE characters or U+0009 CHARACTER TABULATION (tab)
    // characters.
    input.SkipWhile<VTTParser::IsValidSettingDelimiter>();

    if (input.IsAtEnd())
      break;

    // When the user agent is to parse the WebVTT settings given by a string
    // input for a text track cue cue,
    // the user agent must run the following steps:
    // 1. Let settings be the result of splitting input on spaces.
    // 2. For each token setting in the list settings, run the following
    //    substeps:
    //    1. If setting does not contain a U+003A COLON character (:), or if the
    //       first U+003A COLON character (:) in setting is either the first or
    //       last character of setting, then jump to the step labeled next
    //       setting.
    //    2. Let name be the leading substring of setting up to and excluding
    //       the first U+003A COLON character (:) in that string.
    CueSetting name = SettingName(input);

    // 3. Let value be the trailing substring of setting starting from the
    //    character immediately after the first U+003A COLON character (:) in
    //    that string.
    VTTScanner value_input =
        input.SubrangeUntil<VTTParser::IsValidSettingDelimiter>();

    // 4. Run the appropriate substeps that apply for the value of name, as
    //    follows:
    switch (name) {
      case CueSetting::kVertical: {
        // If name is a case-sensitive match for "vertical"
        // 1. If value is a case-sensitive match for the string "rl", then
        //    let cue's WebVTT cue writing direction be vertical
        //    growing left.
        if (ScanRun(value_input, VerticalGrowingLeftKeyword())) {
          writing_direction_ = WritingDirection::kVerticalGrowingLeft;
        }

        // 2. Otherwise, if value is a case-sensitive match for the string
        //    "lr", then let cue's WebVTT cue writing direction be
        //    vertical growing right.
        else if (ScanRun(value_input, VerticalGrowingRightKeyword())) {
          writing_direction_ = WritingDirection::kVerticalGrowingRight;
        }
        break;
      }
      case CueSetting::kLine: {
        // If name is a case-sensitive match for "line"
        // Steps 1 - 2 skipped.
        double number;
        // 3. If linepos does not contain at least one ASCII digit, then
        //    jump to the step labeled next setting.
        // 4. If the last character in linepos is a U+0025 PERCENT SIGN
        //    character (%)
        //
        //    If parse a percentage string from linepos doesn't fail, let
        //    number be the returned percentage, otherwise jump to the step
        //    labeled next setting.
        bool is_percentage = value_input.ScanPercentage(number);
        if (is_percentage) {
          if (IsInvalidPercentage(number))
            break;
        } else {
          // Otherwise
          //
          // 1. If linepos contains any characters other than U+002D
          //    HYPHEN-MINUS characters (-), ASCII digits, and U+002E DOT
          //    character (.), then jump to the step labeled next setting.
          //
          // 2. If any character in linepos other than the first character is a
          //    U+002D HYPHEN-MINUS character (-), then jump to the step
          //    labeled next setting.
          //
          // 3. If there are more than one U+002E DOT characters (.), then jump
          //    to the step labeled next setting.
          //
          // 4. If there is a U+002E DOT character (.) and the character before
          //    or the character after is not an ASCII digit, or if the U+002E
          //    DOT character (.) is the first or the last character, then jump
          //    to the step labeled next setting.
          //
          // 5. Interpret linepos as a (potentially signed) real number, and
          //    let number be that number.
          bool is_negative = value_input.Scan('-');
          if (!value_input.ScanDouble(number)) {
            break;
          }
          // Negate number if it was preceded by a hyphen-minus - unless it's
          // zero.
          if (is_negative && number)
            number = -number;
        }
        // Check for an optional comma-separated lineAlign keyword.
        // https://w3c.github.io/webvtt/#collect-webvtt-cue-timings-and-settings
        // ("If name is a case-sensitive match for "line""): value splits at
        // the first comma into linepos and linealign, and linealign must be a
        // case-sensitive match for "start", "center" or "end" -- "Otherwise
        // if linealign is not null, then jump to the step labeled next
        // setting", i.e. any other non-null suffix voids the whole setting.
        if (value_input.IsAtEnd()) {
          // No comma suffix: set line, keep default lineAlign.
          // 5. Let cue's WebVTT cue line be number.
          line_position_ = number;
          // 6. If the last character in linepos is a U+0025 PERCENT SIGN
          //    character (%), then let cue's WebVTT cue snap-to-lines
          //    flag be false. Otherwise, let it be true.
          snap_to_lines_ = !is_percentage;
          // Steps 7 - 9 skipped.
        } else if (value_input.Scan(',')) {
          // Comma present: parse lineAlign keyword.
          // On any invalid keyword, the entire setting is ignored.
          // Use exact full-string comparison (not prefix-advancing Scan) to
          // prevent "startend" from matching "start" then "end".
          LineAlignSetting new_line_align;
          String keyword = value_input.RestOfInputAsString();
          if (keyword == "start") {
            new_line_align = LineAlignSetting::kStart;
          } else if (keyword == "center") {
            new_line_align = LineAlignSetting::kCenter;
          } else if (keyword == "end") {
            new_line_align = LineAlignSetting::kEnd;
          } else {
            break;  // Invalid keyword: ignore entire setting.
          }
          line_position_ = number;
          snap_to_lines_ = !is_percentage;
          line_align_ = new_line_align;
        }
        // else: extra content without a comma -> ignore (falls through).
        break;
      }
      case CueSetting::kPosition: {
        // If name is a case-sensitive match for "position".
        double number;
        // Steps 1 - 2 skipped.
        // 3. If parse a percentage string from colpos doesn't fail, let
        //    number be the returned percentage, otherwise jump to the step
        //    labeled next setting (text track cue text position's value
        //    remains the special value auto).
        if (!ScanPercentage(value_input, number)) {
          break;
        }
        // Check for an optional comma-separated positionAlign keyword.
        // https://w3c.github.io/webvtt/#collect-webvtt-cue-timings-and-settings
        // ("If name is a case-sensitive match for "position""): value splits
        // at the first comma into colpos and colalign, and colalign must be a
        // case-sensitive match for "line-left", "center" or "line-right" --
        // otherwise a non-null suffix jumps to the next setting, voiding the
        // whole setting.
        if (value_input.IsAtEnd()) {
          // No comma suffix: set position, keep default positionAlign.
          // 4. Let cue's cue position be number.
          text_position_ = number;
          // Steps 5 - 7 skipped.
        } else if (value_input.Scan(',')) {
          // Comma present: parse positionAlign keyword.
          // On any invalid keyword, the entire setting is ignored.
          // Use exact full-string comparison (not prefix-advancing Scan) to
          // prevent "line-leftauto" from matching "line-left" then "auto".
          PositionAlignSetting new_position_align;
          String keyword = value_input.RestOfInputAsString();
          if (keyword == "line-left") {
            new_position_align = PositionAlignSetting::kLineLeft;
          } else if (keyword == "center") {
            new_position_align = PositionAlignSetting::kCenter;
          } else if (keyword == "line-right") {
            new_position_align = PositionAlignSetting::kLineRight;
          } else {
            // Note: "auto" is deliberately absent. The colalign keyword list
            // is only the three strings above; "auto" is expressible through
            // the positionAlign IDL attribute, not the file format.
            break;  // Invalid keyword: ignore entire setting.
          }
          text_position_ = number;
          position_align_ = new_position_align;
        }
        // else: extra content without a comma -> ignore (falls through).
        break;
      }
      case CueSetting::kSize: {
        // If name is a case-sensitive match for "size"
        double number;
        // 1. If parse a percentage string from value doesn't fail, let
        //    number be the returned percentage, otherwise jump to the step
        //    labeled next setting.
        if (!ScanPercentage(value_input, number)) {
          break;
        }
        if (!value_input.IsAtEnd()) {
          break;
        }
        // 2. Let cue's WebVTT cue size be number.
        cue_size_ = number;
        break;
      }
      case CueSetting::kAlign: {
        // If name is a case-sensitive match for "align"
        // 1. If value is a case-sensitive match for the string "start",
        //    then let cue's WebVTT cue text alignment be start alignment.
        if (ScanRun(value_input, AlignSetting::kStart)) {
          cue_alignment_ = AlignSetting::kStart;
        }

        // 2. If value is a case-sensitive match for the string "center",
        //    then let cue's WebVTT cue text alignment be center alignment.
        else if (ScanRun(value_input, AlignSetting::kCenter)) {
          cue_alignment_ = AlignSetting::kCenter;
        }

        // 3. If value is a case-sensitive match for the string "end", then
        //    let cue's WebVTT cue text alignment be end alignment.
        else if (ScanRun(value_input, AlignSetting::kEnd)) {
          cue_alignment_ = AlignSetting::kEnd;
        }

        // 4. If value is a case-sensitive match for the string "left",
        //    then let cue's WebVTT cue text alignment be left alignment.
        else if (ScanRun(value_input, AlignSetting::kLeft)) {
          cue_alignment_ = AlignSetting::kLeft;
        }

        // 5. If value is a case-sensitive match for the string "right",
        //    then let cue's WebVTT cue text alignment be right alignment.
        else if (ScanRun(value_input, AlignSetting::kRight)) {
          cue_alignment_ = AlignSetting::kRight;
        }
        break;
      }
      case CueSetting::kRegionId:
        if (region_map) {
          auto it = region_map->find(value_input.RestOfInputAsString());
          region_ = it != region_map->end() ? it->value : nullptr;
        }
        break;
      case CueSetting::kNone:
        break;
    }
  }
}

ExecutionContext* VTTCue::GetExecutionContext() const {
  DCHECK(cue_background_box_);
  return cue_background_box_->GetExecutionContext();
}

Document& VTTCue::GetDocument() const {
  DCHECK(cue_background_box_);
  return cue_background_box_->GetDocument();
}

void VTTCue::Trace(Visitor* visitor) const {
  visitor->Trace(region_);
  visitor->Trace(vtt_node_tree_);
  visitor->Trace(cue_background_box_);
  visitor->Trace(display_tree_);
  TextTrackCue::Trace(visitor);
}

}  // namespace blink
