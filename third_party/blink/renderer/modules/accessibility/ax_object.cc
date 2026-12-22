/*
 * Copyright (C) 2008, 2009, 2011 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Computer, Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/modules/accessibility/ax_object.h"

#include <math.h>

#include <ostream>
#include <ranges>

#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/debug/crash_logging.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/mojom/input/focus_type.mojom-blink.h"
#include "third_party/blink/public/mojom/scroll/scroll_into_view_params.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/frozen_array.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_highlight_type.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/accessibility/ax_utilities_generated.h"
#include "third_party/blink/renderer/core/accessibility/axid.h"
#include "third_party/blink/renderer/core/css/css_value_id_mappings.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/css_value_keywords.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/simulated_click_options.h"
#include "third_party/blink/renderer/core/dom/focus_params.h"
#include "third_party/blink/renderer/core/dom/focusgroup_flags.h"
#include "third_party/blink/renderer/core/dom/indexed_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/editing/character_range_mapper.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/position_units.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/fenced_frame/html_fenced_frame_element.h"
#include "third_party/blink/renderer/core/html/forms/html_button_element.h"
#include "third_party/blink/renderer/core/html/forms/html_data_list_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_label_element.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_range_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/html_text_area_element.h"
#include "third_party/blink/renderer/core/html/forms/listed_element.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_body_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_element.h"
#include "third_party/blink/renderer/core/html/html_embed_element.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_hr_element.h"
#include "third_party/blink/renderer/core/html/html_html_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_map_element.h"
#include "third_party/blink/renderer/core/html/html_menu_item_element.h"
#include "third_party/blink/renderer/core/html/html_no_script_element.h"
#include "third_party/blink/renderer/core/html/html_progress_element.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/html/html_span_element.h"
#include "third_party/blink/renderer/core/html/html_style_element.h"
#include "third_party/blink/renderer/core/html/html_table_cell_element.h"
#include "third_party/blink/renderer/core/html/html_table_element.h"
#include "third_party/blink/renderer/core/html/html_table_row_element.h"
#include "third_party/blink/renderer/core/html/html_table_section_element.h"
#include "third_party/blink/renderer/core/html/html_title_element.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/context_menu_allowed_scope.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/focusgroup_controller_utils.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_popup_client.h"
#include "third_party/blink/renderer/core/page/scrolling/top_document_root_scroller_controller.h"
#include "third_party/blink/renderer/core/scroll/scroll_into_view_util.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/svg/svg_desc_element.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg/svg_foreign_object_element.h"
#include "third_party/blink/renderer/core/svg/svg_g_element.h"
#include "third_party/blink/renderer/core/svg/svg_style_element.h"
#include "third_party/blink/renderer/core/svg/svg_title_element.h"
#include "third_party/blink/renderer/modules/accessibility/aria_notification.h"
#include "third_party/blink/renderer/modules/accessibility/ax_enums.h"
#include "third_party/blink/renderer/modules/accessibility/ax_inline_text_box.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object-inl.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/modules/accessibility/ax_post_layout_callback_queue.h"
#include "third_party/blink/renderer/modules/accessibility/ax_range.h"
#include "third_party/blink/renderer/modules/accessibility/ax_relation_cache.h"
#include "third_party/blink/renderer/modules/accessibility/ax_selection.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/keyboard_codes.h"
#include "third_party/blink/renderer/platform/language.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/platform_locale.h"
#include "third_party/blink/renderer/platform/text/text_break_iterator.h"
#include "third_party/blink/renderer/platform/wtf/hash_set.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder_stream.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"
#include "third_party/blink/renderer/platform/wtf/text/unicode.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_common.h"
#include "ui/accessibility/ax_enums.mojom-blink-forward.h"
#include "ui/accessibility/ax_event.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_source.h"
#include "ui/base/mojom/menu_source_type.mojom-blink.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/gfx/geometry/transform.h"

#if AX_FAIL_FAST_BUILD()
#include "third_party/blink/renderer/modules/accessibility/ax_debug_utils.h"
#endif

namespace blink {

struct SameSizeAsAXObject : public GarbageCollected<SameSizeAsAXObject> {
  virtual ~SameSizeAsAXObject() = default;
  AXID id;
  Member<void*> parent;
  AXObject::AXObjectVector children;
  ax::mojom::blink::Role role;
  Member<void*> cached_live_region_root;
  gfx::RectF cached_local_bounding_box;
  Member<void*> ax_object_cache;
#if BUILDFLAG(IS_ANDROID)
  int paint_order;
#endif
  // 23 bitfields (3 bytes) + 1-byte TreeUpdateReason.
  uint32_t bitfields_and_dirty_reason;
#if !defined(NDEBUG)
  String detached_object_debug_info;
#endif
#if DCHECK_IS_ON()
  bool dcheck_flags[3];
#endif
#if AX_FAIL_FAST_BUILD()
  bool fail_fast_flags[2];
#endif
};

ASSERT_SIZE(AXObject, SameSizeAsAXObject);

using mojom::blink::FormControlType;

namespace {

#if AX_FAIL_FAST_BUILD()
String GetIgnoredReasonsDebugString(AXObject::IgnoredReasons& reasons) {
  if (reasons.size() == 0)
    return "";
  StringBuilder string_builder;
  string_builder.Append("(");
  for (wtf_size_t count = 0; count < reasons.size(); count++) {
    if (count > 0)
      string_builder.Append(',');
    string_builder.Append(IgnoredReasonName(reasons[count].reason));
  }
  string_builder.Append(")");
  return string_builder.ReleaseString();
}
#endif

#if DCHECK_IS_ON()
bool IsValidRole(ax::mojom::blink::Role role) {
  // Check for illegal roles that should not be assigned in Blink.
  switch (role) {
    case ax::mojom::blink::Role::kCaret:
    case ax::mojom::blink::Role::kClient:
    case ax::mojom::blink::Role::kColumn:
    case ax::mojom::blink::Role::kDesktop:
    case ax::mojom::blink::Role::kKeyboard:
    case ax::mojom::blink::Role::kImeCandidate:
    case ax::mojom::blink::Role::kListGrid:
    case ax::mojom::blink::Role::kMenuItemSeparator:
    case ax::mojom::blink::Role::kPane:
    case ax::mojom::blink::Role::kPdfActionableHighlight:
    case ax::mojom::blink::Role::kPdfRoot:
    case ax::mojom::blink::Role::kPreDeprecated:
    case ax::mojom::blink::Role::kTableHeaderContainer:
    case ax::mojom::blink::Role::kTitleBar:
    case ax::mojom::blink::Role::kUnknown:
    case ax::mojom::blink::Role::kWebView:
    case ax::mojom::blink::Role::kWindow:
      return false;
    default:
      return true;
  }
}
#endif

void AddIntListAttributeFromObjects(ax::mojom::blink::IntListAttribute attr,
                                    const AXObject::AXObjectVector& objects,
                                    ui::AXNodeData* node_data,
                                    bool include_ignored = false) {
  DCHECK(node_data);
  if (objects.empty()) {
    return;
  }
  std::vector<int32_t> ids;
  ids.reserve(objects.size());
  for (const Member<AXObject>& obj : objects) {
    if (include_ignored || !obj->IsIgnored()) {
      ids.push_back(obj->AXObjectID());
    }
  }
  if (!ids.empty()) {
    node_data->AddIntListAttribute(attr, ids);
  }
}

// Returns true if |target| satisfies the Author MUST requirements for
// aria-actions targets per the spec PR
// (https://github.com/w3c/aria/pull/1805) #aria-actions. The UA drops targets
// that fail these checks. Validates accessible name, click-handler
// availability, and keyboard accessibility.
bool IsValidAriaActionsTarget(const AXObject& target) {
  String name = target.ComputedName();
  if (name.StripWhiteSpace().empty()) {
    return false;
  }
  // IsClickable() is virtually dispatched to AXNodeObject::IsClickable(),
  // which considers mouse-button event listeners, contenteditable, native
  // clickable roles, and correctly returns false for disabled elements.
  if (!target.IsClickable()) {
    return false;
  }
  // CanSetFocusAttribute() accepts elements that are either mouse-focusable
  // (native focusable roles, tabindex>=0, or tabindex=-1 inside a
  // managed-focus widget) or keyboard-focusable. It rejects disabled,
  // hidden, and inert elements. The const overload returns the cached
  // value, which has been updated by the surrounding serialization path.
  return target.CanSetFocusAttribute();
}

// Max length for attributes such as aria-label.
static constexpr uint32_t kMaxStringAttributeLength = 10000;
// Max length for a static text name.
// Length of War and Peace (http://www.gutenberg.org/files/2600/2600-0.txt).
static constexpr uint32_t kMaxStaticTextLength = 3227574;

std::string TruncateString(const String& str,
                           uint32_t max_len = kMaxStringAttributeLength) {
  auto str_utf8 = str.Utf8(Utf8ConversionMode::kStrict);
  if (str_utf8.size() > max_len) {
    std::string truncated;
    base::TruncateUTF8ToByteSize(str_utf8, max_len, &truncated);
    return truncated;
  }
  return str_utf8;
}

bool TruncateAndAddStringAttribute(
    ui::AXNodeData* dst,
    ax::mojom::blink::StringAttribute attribute,
    const String& value,
    uint32_t max_len = kMaxStringAttributeLength) {
  if (!value.empty()) {
    std::string value_utf8 = TruncateString(value, max_len);
    if (!value_utf8.empty()) {
      dst->AddStringAttribute(attribute, value_utf8);
      return true;
    }
  }
  return false;
}

void AddIntAttribute(const AXObject* obj,
                     ax::mojom::blink::IntAttribute node_data_attr,
                     const QualifiedName& attr_name,
                     ui::AXNodeData* node_data,
                     int min_value = INT_MIN) {
  const AtomicString& value = obj->AriaAttribute(attr_name);
  if (!value.empty()) {
    int value_as_int = StringToIntLoose(value).value_or(0);
    if (value_as_int >= min_value) {
      node_data->AddIntAttribute(node_data_attr, value_as_int);
    }
  }
}

void AddIntListAttributeFromOffsetVector(
    ax::mojom::blink::IntListAttribute attr,
    const Vector<int>& offsets,
    ui::AXNodeData* node_data) {
  DCHECK(node_data);
  if (offsets.empty()) {
    return;
  }
  node_data->intlist_attributes.Set(
      attr, std::vector<int32_t>(offsets.begin(), offsets.end()));
}

const QualifiedName& DeprecatedAriaColtextAttrName() {
  static const base::NoDestructor<QualifiedName> aria_coltext_attr(
      AtomicString::FromLiteral<"aria-coltext">());
  return *aria_coltext_attr;
}

const QualifiedName& DeprecatedAriaRowtextAttrName() {
  static const base::NoDestructor<QualifiedName> aria_rowtext_attr(
      AtomicString::FromLiteral<"aria-rowtext">());
  return *aria_rowtext_attr;
}

const AtomicString& AriaTokenAttributeFromValue(const QualifiedName& attribute,
                                                const AtomicString& value) {
  DCHECK(IsAriaTokenAttribute(attribute) || IsAriaTokenListAttribute(attribute))
      << "Not a token attribute. Use AriaFloatAttribute(), "
         "AriaIntAttribute(), AriaStringAttribute(), etc. instead.";
  if (value.empty()) {
    return g_null_atom;
  }
  static const base::NoDestructor<AtomicString> undefined_value(
      AtomicString::FromLiteral<"undefined">());
  // These properties support a list of tokens, and "undefined"/"" is
  // equivalent to not setting the attribute.
  return value == *undefined_value ? g_null_atom : value;
}

void SerializeDisplayStyle(const ComputedStyle& computed_style,
                           ui::AXNodeData* node_data) {
  if (computed_style.IsDisplayLayoutCustom()) [[unlikely]] {
    String display_style =
        CSSProperty::Get(CSSPropertyID::kDisplay)
            .CSSValueFromComputedStyle(
                computed_style, /*layout_object=*/nullptr,
                /*allow_visited_style=*/false, CSSValuePhase::kComputedValue)
            ->CssText();
    if (!display_style.empty()) {
      TruncateAndAddStringAttribute(node_data,
                                    ax::mojom::blink::StringAttribute::kDisplay,
                                    display_style);
    }
    return;
  }
  std::string_view display_name;
  switch (computed_style.Display()) {
    case EDisplay::kBlockMath:
      display_name = "block math";
      break;
    case EDisplay::kBlockRuby:
      display_name = "block ruby";
      break;
    case EDisplay::kInlineListItem:
      display_name = "inline list-item";
      break;
    case EDisplay::kFlowRootListItem:
      display_name = "flow-root list-item";
      break;
    case EDisplay::kInlineFlowRootListItem:
      display_name = "inline flow-root list-item";
      break;
    default:
      display_name =
          GetCSSValueName(PlatformEnumToCSSValueID(computed_style.Display()));
      break;
  }
  if (!display_name.empty()) {
    node_data->AddStringAttribute(ax::mojom::blink::StringAttribute::kDisplay,
                                  std::string(display_name));
  }
}

bool IsGenericWrapper(const Element& element, const AtomicString& role_str) {
  if (!role_str.empty()) {
    return false;
  }

  return element.HasTagName(html_names::kDivTag) ||
         element.HasTagName(html_names::kSpanTag) ||
         element.HasTagName(html_names::kSlotTag) ||
         element.IsCustomElement();
}

mojom::blink::ScrollAlignment ToBlinkScrollAlignment(
    ax::mojom::blink::ScrollAlignment alignment,
    ax::mojom::blink::ScrollBehavior scroll_behavior) {
  mojom::blink::ScrollAlignment::Behavior behavior =
      mojom::blink::ScrollAlignment::Behavior::kNoScroll;
  switch (alignment) {
    case ax::mojom::blink::ScrollAlignment::kNone:
      behavior = mojom::blink::ScrollAlignment::Behavior::kNoScroll;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentCenter:
      behavior = mojom::blink::ScrollAlignment::Behavior::kCenter;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentTop:
      behavior = mojom::blink::ScrollAlignment::Behavior::kTop;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentBottom:
      behavior = mojom::blink::ScrollAlignment::Behavior::kBottom;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentLeft:
      behavior = mojom::blink::ScrollAlignment::Behavior::kLeft;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentRight:
      behavior = mojom::blink::ScrollAlignment::Behavior::kRight;
      break;
    case ax::mojom::blink::ScrollAlignment::kScrollAlignmentClosestEdge:
      behavior = mojom::blink::ScrollAlignment::Behavior::kClosestEdge;
      break;
  }
  mojom::blink::ScrollAlignment::Behavior visible_behavior =
      scroll_behavior == ax::mojom::blink::ScrollBehavior::kScrollIfVisible
          ? behavior
          : mojom::blink::ScrollAlignment::Behavior::kNoScroll;
  return {visible_behavior, behavior, behavior};
}

}  // namespace

int32_t ToAXMarkerType(DocumentMarker::MarkerType marker_type) {
  ax::mojom::blink::MarkerType result;
  switch (marker_type) {
    case DocumentMarker::kSpelling:
      result = ax::mojom::blink::MarkerType::kSpelling;
      break;
    case DocumentMarker::kGrammar:
      result = ax::mojom::blink::MarkerType::kGrammar;
      break;
    case DocumentMarker::kTextFragment:
    case DocumentMarker::kTextMatch:
      result = ax::mojom::blink::MarkerType::kTextMatch;
      break;
    case DocumentMarker::kActiveSuggestion:
      result = ax::mojom::blink::MarkerType::kActiveSuggestion;
      break;
    case DocumentMarker::kSuggestion:
      result = ax::mojom::blink::MarkerType::kSuggestion;
      break;
    case DocumentMarker::kCustomHighlight:
      result = ax::mojom::blink::MarkerType::kHighlight;
      break;
    default:
      result = ax::mojom::blink::MarkerType::kNone;
      break;
  }

  return static_cast<int32_t>(result);
}

int32_t ToAXHighlightType(const V8HighlightType& highlight_type) {
  switch (highlight_type.AsEnum()) {
    case V8HighlightType::Enum::kHighlight:
      return static_cast<int32_t>(ax::mojom::blink::HighlightType::kHighlight);
    case V8HighlightType::Enum::kSpellingError:
      return static_cast<int32_t>(
          ax::mojom::blink::HighlightType::kSpellingError);
    case V8HighlightType::Enum::kGrammarError:
      return static_cast<int32_t>(
          ax::mojom::blink::HighlightType::kGrammarError);
  }
  NOTREACHED();
}

const AXObject* FindAncestorWithAriaHidden(const AXObject* start) {
  for (const AXObject* object = start;
       object && !IsA<Document>(object->GetNode());
       object = object->ParentObject()) {
    if (object->IsAriaHiddenRoot()) {
      return object;
    }
  }

  return nullptr;
}

// static
unsigned AXObject::number_of_live_ax_objects_ = 0;

AXObject::AXObject(AXObjectCacheImpl& ax_object_cache, bool is_node_object)
    : parent_(nullptr),
      role_(ax::mojom::blink::Role::kUnknown),
      id_(ui::AXNodeData::kInvalidAXID),
      cached_live_region_root_(nullptr),
      ax_object_cache_(&ax_object_cache),
      is_node_object_(is_node_object) {
  ++number_of_live_ax_objects_;
}

AXObject::AXObject(AXObjectCacheImpl& ax_object_cache, ValidationMessageTag)
    : AXObject(ax_object_cache, /*is_node_object=*/false) {
  is_validation_message_ = true;
}

AXObject::~AXObject() {
  DCHECK(IsDetached());
  --number_of_live_ax_objects_;
}

void AXObject::SetHasDirtyDescendants(bool dirty) {
  CHECK(!dirty || CachedIsIncludedInTree())
      << "Only included nodes can be marked as having dirty descendants: "
      << this;
  has_dirty_descendants_ = dirty;
}

void AXObject::SetAncestorsHaveDirtyDescendants() {
  CHECK(!IsDetached());
  CHECK(AXObjectCache()
            .lifecycle()
            .StateAllowsAXObjectsToGainFinalizationNeededBit())
      << AXObjectCache();

  // Set the dirty bit for the root AX object when created. For all other
  // objects, this is set by a descendant needing to be updated, and
  // AXObjectCacheImpl::FinalizeTree() will therefore process an object
  // if its parent has has_dirty_descendants_ set. The root, however, has no
  // parent, so there is no parent to mark in order to cause the root to update
  // itself. Therefore this bit serves a second purpose of determining
  // whether AXObjectCacheImpl::FinalizeTree() needs to update the root
  // object.
  if (IsRoot()) {
    // Need at least the root object to be flagged in order for
    // FinalizeTree() to do anything.
    SetHasDirtyDescendants(true);
    return;
  }

  if (AXObjectCache().EntireDocumentIsDirty()) {
    // No need to walk parent chain when marking the entire document dirty,
    // as every node will have the bit set. In addition, attempting to repair
    // the parent chain while marking everything dirty is actually against
    // the point, because all child-parent relationships will be rebuilt
    // from the top down.
    if (CachedIsIncludedInTree()) {
      SetHasDirtyDescendants(true);
    }
    return;
  }

  AXObject* ancestor = this;

  while (true) {
    ancestor = ancestor->ParentObjectIfPresent();
    if (!ancestor) {
      break;
    }
    DCHECK(!ancestor->IsDetached());

    // We need to to continue setting bits through AX objects for which
    // IsIncludedInTree is false, since those objects are omitted
    // from the generated tree. However, don't set the bit on unincluded
    // objects, during the clearing phase in
    // AXObjectCacheImpl::FinalizeTree(), only included nodes are
    // visited.
    if (!ancestor->CachedIsIncludedInTree()) {
      continue;
    }
    if (ancestor->has_dirty_descendants_) {
      break;
    }
    ancestor->SetHasDirtyDescendants(true);
  }
#if DCHECK_IS_ON()
  // Walk up the tree looking for dirty bits that failed to be set. If any
  // are found, this is a bug.
  for (auto* obj = ParentObjectIfPresent(); obj;
       obj = obj->ParentObjectIfPresent()) {
    if (obj->CachedIsIncludedInTree() && !obj->has_dirty_descendants_) {
      NOTREACHED() << "Failed to set dirty bits on some ancestors:\n"
                   << ParentChainToStringHelper(this);
    }
  }
#endif  // DCHECK_IS_ON()
}

void AXObject::Init(AXObject* parent) {
  CHECK(!parent_) << "Should not already have a cached parent:"
                  << "\n* Child = " << GetNode() << " / " << GetLayoutObject()
                  << "\n* Parent = " << parent_
                  << "\n* Equal to passed-in parent? " << (parent == parent_);
  // Every AXObject must have a parent unless it's the root.
  CHECK(parent || IsRoot())
      << "The following node should have a parent: " << GetNode();
  CHECK(!AXObjectCache().IsFrozen());
#if DCHECK_IS_ON()
  CHECK(!is_initializing_);
  base::AutoReset<bool> reentrancy_protector(&is_initializing_, true);
#endif  // DCHECK_IS_ON()

  // Set the parent as soon as possible, so that we can use it in computations
  // for the role and cached value. We will set it again at the end of the
  // method using SetParent(), to ensure all of the normal code paths for
  // setting the parent are followed.
  SetParentInternal(parent);

  // The role must be determined immediately.
  // Note: in order to avoid reentrancy, the role computation cannot use the
  // ParentObject(), although it can use the DOM parent.
  role_ = DetermineRoleValue();
#if DCHECK_IS_ON()
  DCHECK(IsValidRole(role_)) << "Illegal " << role_ << " for\n"
                             << GetNode() << '\n'
                             << GetLayoutObject();
  // The parent cannot have children. This object must be destroyed.
  DCHECK(!parent_ || parent_->CanHaveChildren())
      << "Tried to set a parent that cannot have children:" << "\n* Parent = "
      << parent_ << "\n* Child = " << this;
#endif

  children_dirty_ = true;

  UpdateCachedAttributeValuesIfNeeded(false);

  DCHECK(GetDocument()) << "All AXObjects must have a document: " << this;

  // Set the parent again, this time via SetParent(), so that all related checks
  // and calls occur now that we have the role and updated cached values.
  SetParent(parent_);
}

void AXObject::Detach() {
#if DCHECK_IS_ON()
  DCHECK(!is_updating_cached_values_)
      << "Don't detach in the middle of updating cached values: " << this;
  DCHECK(!IsDetached());
#endif
  // Prevents LastKnown*() methods from returning the wrong values.
  cached_is_ignored_ = true;
  cached_is_ignored_but_included_in_tree_ = false;

#if AX_FAIL_FAST_BUILD()
  SANITIZER_CHECK(ax_object_cache_);
  SANITIZER_CHECK(!ax_object_cache_->IsFrozen())
      << "Do not detach children while the tree is frozen, in order to avoid "
         "an object detaching itself in the middle of computing its own "
         "accessibility properties.";
  SANITIZER_CHECK(!is_adding_children_) << this;
#endif

#if !defined(NDEBUG)
  // Facilitates debugging of detached objects by providing info on what it was.
  if (!ax_object_cache_->HasBeenDisposed()) {
    detached_object_debug_info_ = ToString();
  }
#endif

  if (AXObjectCache().HasBeenDisposed()) {
    // Shutting down a11y, just clear the children.
    children_.clear();
  } else {
    // Clear children and call DetachFromParentNoNotify() on them so that
    // no children are left with dangling pointers to their parent.
    ClearChildren();
  }

  parent_ = nullptr;
  SetCachedValuesNeedUpdate(false);
  ax_object_cache_ = nullptr;
  children_dirty_ = false;
  may_have_attached_children_ = false;
  child_cached_values_need_update_ = false;
  has_dirty_descendants_ = false;
  id_ = ui::AXNodeData::kInvalidAXID;
}

bool AXObject::IsRoot() const {
  return GetNode() && GetNode() == &AXObjectCache().GetDocument();
}

void AXObject::SetParent(AXObject* new_parent) {
  CHECK(!AXObjectCache().IsFrozen());
#if DCHECK_IS_ON()
  if (!new_parent && !IsRoot()) {
    std::ostringstream message;
    message << "Parent cannot be null, except at the root."
            << "\nThis: " << this
            << "\nDOM parent chain , starting at |this->GetNode()|:";
    int count = 0;
    for (Node* node = GetNode(); node;
         node = GetParentNodeForComputeParent(AXObjectCache(), node)) {
      message << "\n"
              << (++count) << ". " << node
              << "\n  LayoutObject=" << node->GetLayoutObject();
      if (AXObject* obj = AXObjectCache().Get(node))
        message << "\n  " << obj;
      if (!node->isConnected()) {
        break;
      }
    }
    NOTREACHED() << message.str();
  }

  if (new_parent) {
    DCHECK(!new_parent->IsDetached())
        << "Cannot set parent to a detached object:" << "\n* Child: " << this
        << "\n* New parent: " << new_parent;

    DCHECK(!IsAXInlineTextBox() ||
           ui::CanHaveInlineTextBoxChildren(new_parent->RoleValue()))
        << "Unexpected parent of inline text box: " << new_parent->RoleValue();
  }

  // Check to ensure that if the parent is changing from a previous parent,
  // that |this| is not still a child of that one.
  // This is similar to the IsParentUnignoredOf() check in
  // BlinkAXTreeSource, but closer to where the problem would occur.
  if (parent_ && new_parent != parent_ && !parent_->NeedsToUpdateChildren() &&
      !parent_->IsDetached()) {
    for (const auto& child : parent_->ChildrenIncludingIgnored()) {
      // TODO(crbug.com/500774799): Investigate and convert to CHECK.
      DCHECK(child != this)
          << "Previous parent still has |this| child:\n"
          << this << " should be a child of " << new_parent << " not of "
          << parent_;
    }
    // TODO(accessibility) This should not be reached unless this method is
    // called on an AXObject of role kRootWebArea or when the parent's
    // children are dirty, aka parent_->NeedsToUpdateChildren());
    // Ideally we will also ensure |this| is in the parent's children now, so
    // that ClearChildren() can later find the child to detach from the parent.
  }

#endif
  SetParentInternal(new_parent);
  if (AXObjectCache().IsUpdatingTree()) {
    // If updating tree, tell the newly included parent to iterate through
    // all of its children to look for the has dirty descendants flag.
    // However, we do not set the flag on higher ancestors since
    // they have already been walked by the tree update loop.
    if (AXObject* ax_included_parent = ParentObjectIncludedInTree()) {
      ax_included_parent->SetHasDirtyDescendants(true);
    }
  } else {
    SetAncestorsHaveDirtyDescendants();
  }
}

bool AXObject::IsMissingParent() const {
  // This method should not be called on a detached object.
  if (IsDetached()) {
    // TODO(a11y): Upgrade to NOTREACHED once all hits of
    // crbug.com/337178753 have been addressed.
    DUMP_WILL_BE_NOTREACHED()
        << "Checking for parent on detached object: " << this;
    return false;
  }

  if (!parent_) {
    // Do not attempt to repair the ParentObject() of a validation message
    // object, because hidden ones are purposely kept around without being in
    // the tree, and without a parent, for potential later reuse.
    bool is_missing = !IsRoot();
    // TODO(crbug.com/500793607): Investigate and convert to CHECK.
    DCHECK(!is_missing || !AXObjectCache().IsFrozen())
        << "Should not have missing parent in frozen tree: " << this;
    return is_missing;
  }

  if (parent_->IsDetached()) {
    // TODO(crbug.com/500793607): Investigate and convert to CHECK.
    DCHECK(!AXObjectCache().IsFrozen())
        << "Should not have detached parent in frozen tree: " << this;
    return true;
  }

  return false;
}

// In many cases, ComputeParent() is not called, because the parent adding
// the parent adding the child will pass itself into AXObjectCacheImpl.
// ComputeParent() is still necessary because some parts of the code,
// especially web tests, result in AXObjects being created in the middle of
// the tree before their parents are created.
// TODO(accessibility) Consider forcing all ax objects to be created from
// the top down, eliminating the need for ComputeParent().
AXObject* AXObject::ComputeParent() const {
  AXObject* ax_parent = ComputeParentOrNull();

  CHECK(!ax_parent || !ax_parent->IsDetached())
      << "Computed parent should never be detached:" << "\n* Child: " << this
      << "\n* Parent: " << ax_parent;

  return ax_parent;
}

// Same as ComputeParent, but without the extra check for valid parent in the
// end. This is for use in RestoreParentOrPrune.
AXObject* AXObject::ComputeParentOrNull() const {
  CHECK(!IsDetached());

  CHECK(GetNode() || GetLayoutObject())
      << "Can't compute parent on AXObjects without a backing Node or "
         "LayoutObject. Objects without those must set the "
         "parent in Init(), |this| = "
      << RoleValue();

  AXObject* ax_parent = nullptr;
  if (IsAXInlineTextBox()) {
    NOTREACHED()
        << "AXInlineTextBox box tried to compute a new parent, but they are "
           "not allowed to exist even temporarily without a parent, as their "
           "existence depends on the parent text object. Parent text = "
        << AXObjectCache().Get(GetNode());
  } else if (AXObjectCache().IsAriaOwned(this)) {
    ax_parent = AXObjectCache().ValidatedAriaOwner(this);
  }
  if (!ax_parent) {
    ax_parent = ComputeNonARIAParent(AXObjectCache(), GetNode());
  }

  return ax_parent;
}

// static
Node* AXObject::GetParentNodeForComputeParent(AXObjectCacheImpl& cache,
                                              Node* node) {
  if (!node || !node->isConnected()) {
    return nullptr;
  }

  // A document's parent should be the page popup owner, if any, otherwise null.
  if (auto* document = DynamicTo<Document>(node)) {
    LocalFrame* frame = document->GetFrame();
    DCHECK(frame);
    return frame->PagePopupOwner();
  }

  // Avoid a CHECK that disallows calling LayoutTreeBuilderTraversal::Parent() with a shadow root node.
  if (node->IsShadowRoot()) {
    return node->OwnerShadowHost();
  }

  Node* parent = nullptr;

  // ::scroll-button and ::scroll-marker-group elements have a node parent that
  // is the originating element. However, they are constructed as siblings of
  // the originating element. This matches the layout relationship. So, for
  // these specific elements, use the layout parent's node.
  if ((node->IsScrollButtonPseudoElement() ||
       node->IsScrollMarkerGroupPseudoElement()) &&
      node->GetLayoutObject()) {
    LayoutObject* parent_object = node->GetLayoutObject()->Parent();
    // Find the nearest non-anonymous layout object ancestor.
    while (parent_object && parent_object->IsAnonymous()) {
      parent_object = parent_object->Parent();
    }
    if (parent_object) {
      parent = parent_object->GetNode();
    }
  }

  // Targets of toggle-overscroll actions are reparented under their
  // corresponding ::-internal-overscroll-area on their overscroll container.
  if (Element* element = DynamicTo<Element>(node)) {
    if (PseudoElement* overscroll_area_parent =
            element->GetPseudoElement(kPseudoIdOverscrollAreaParent)) {
      return overscroll_area_parent;
    }
  }
  if (PseudoElement* pseudo_element = DynamicTo<PseudoElement>(node);
      pseudo_element &&
      pseudo_element->GetPseudoId() == kPseudoIdOverscrollAreaParent) {
    return pseudo_element->UltimateOriginatingElement()
        .GetOverscrollContainer();
  }

  // Use LayoutTreeBuilderTraversal::Parent(), which handles pseudo content.
  // This can return nullptr for a node that is never visited by
  // LayoutTreeBuilderTraversal's child traversal. For example, while an element
  // can be appended as a <textarea>'s child, it is never visited by
  // LayoutTreeBuilderTraversal's child traversal. Therefore, returning null in
  // this case is appropriate, because that child content is not attached to any
  // parent as far as rendering or accessibility are concerned.
  // Whenever null is returned from this function, then a parent cannot be
  // computed, and when a parent is not provided or computed, the accessible
  // object will not be created.
  if (!parent) {
    parent = LayoutTreeBuilderTraversal::Parent(*node);
  }

  // No parent: this can occur when elements are not assigned a slot.
  if (!parent) {
    return nullptr;
  }

  // Descendants of pseudo-elements must only be created by walking the tree via
  // AXNodeObject::AddChildren(), which already knows the parent. Therefore, the
  // parent must not be computed. This helps avoid situations with certain
  // elements where there is asymmetry between what considers this a child vs
  // what the this considers its parent. An example of this kind of situation is
  // a ::first-letter within a ::before.
  if (node->GetLayoutObject() && node->GetLayoutObject()->Parent() &&
      node->GetLayoutObject()->Parent()->IsPseudoElement()) {
    return nullptr;
  }

  HTMLMapElement* map_element = DynamicTo<HTMLMapElement>(parent);
  if (map_element) {
    // For a <map>, return the <img> associated with it. This is necessary
    // because the AX tree is flat, adding image map children as children of the
    // <img>, whereas in the DOM they are actually children of the <map>.
    // Therefore, if a node is a DOM child of a map, its AX parent is the image.
    // This code double checks that the image actually uses the map.
    HTMLImageElement* image_element = map_element->ImageElement();
    return AXObject::GetMapForImage(image_element) == map_element
               ? image_element
               : nullptr;
  }

  return CanComputeAsNaturalParent(parent) ? parent : nullptr;
}

// static
bool AXObject::CanComputeAsNaturalParent(Node* node) {
  if (IsA<Document>(node)) {
    return true;
  }

  DCHECK(IsA<Element>(node)) << "Expected element: " << node;

  // An image cannot be the natural DOM parent of another AXObject, it can only
  // have <area> children, which are from another part of the DOM tree.
  if (IsA<HTMLImageElement>(node)) {
    return false;
  }

  return CanHaveChildren(*To<Element>(node));
}

// static
bool AXObject::CanHaveChildren(Element& element) {
  // Image map parent-child relationships work as follows:
  // - The image is the parent
  // - The DOM children of the associated <map> are the children
  // This is accomplished by having GetParentNodeForComputeParent() return the
  // <img> instead of the <map> for the map's children.
  if (IsA<HTMLMapElement>(element)) {
    return false;
  }

  if (IsA<HTMLImageElement>(element)) {
    return GetMapForImage(&element);
  }

  // Placeholder gets exposed as an attribute on the input accessibility node,
  // so there's no need to add its text children. Placeholder text is a separate
  // node that gets removed when it disappears, so this will only be present if
  // the placeholder is visible.
  if (Element* host = element.OwnerShadowHost()) {
    if (auto* ancestor_input = DynamicTo<TextControlElement>(host)) {
      if (ancestor_input->PlaceholderElement() == &element) {
        // |element| is a placeholder.
        return false;
      }
    }
  }

  if (IsA<HTMLBRElement>(element)) {
    // Normally, a <br> is allowed to have a single inline text box child.
    // However, a <br> element that has DOM children can occur only if a script
    // adds the children, and Blink will not render those children. This is an
    // obscure edge case that should only occur during fuzzing, but to maintain
    // tree consistency and prevent DCHECKs, AXObjects for <br> elements are not
    // allowed to have children if there are any DOM children at all.
    return !element.hasChildren();
  }

  if (IsA<HTMLHRElement>(element)) {
    return false;
  }

  if (auto* input = DynamicTo<HTMLInputElement>(&element)) {
    // False for checkbox, radio and range.
    return !input->IsCheckable() &&
           input->FormControlType() != FormControlType::kInputRange;
  }

  // For consistency with the past, options with a single text child are leaves.
  // However, options can now sometimes have interesting children, for
  // a <select> menulist that uses appearance:base-select.
  if (auto* option = DynamicTo<HTMLOptionElement>(element)) {
    return option->OwnerSelectElement() &&
           option->OwnerSelectElement()->IsAppearanceBasePicker() &&
           !option->HasOneTextChild();
  }

  if (IsA<HTMLProgressElement>(element)) {
    return false;
  }

  // ::scroll-marker is a kTab role, which isn't allowed to have children.
  // TODO(crbug.com/390400174): We can likely allow kTabs to have children.
  if (element.IsScrollMarkerPseudoElement()) {
    return false;
  }

  return true;
}

// static
HTMLMapElement* AXObject::GetMapForImage(Node* node) {
  auto* image = DynamicTo<HTMLImageElement>(node);
  if (!image || !IsA<LayoutImage>(image->GetLayoutObject())) {
    return nullptr;
  }
  HTMLMapElement* map_element = image->GetImageMap();
  if (!map_element) {
    return nullptr;
  }
  // Don't allow images that are actually children of a map, as this could lead
  // to an infinite loop, where the descendant image points to the ancestor map,
  // yet the descendant image is being returned here as an ancestor.
  if (Traversal<HTMLMapElement>::FirstAncestor(*image)) {
    return nullptr;
  }
  // The image has an associated <map> and does not have a <map> ancestor.
  return map_element;
}

// static
AXObject* AXObject::ComputeNonARIAParent(AXObjectCacheImpl& cache,
                                         Node* current_node) {
  if (!current_node) {
    return nullptr;
  }
  Node* parent_node = GetParentNodeForComputeParent(cache, current_node);
  return cache.Get(parent_node);
}

#if AX_FAIL_FAST_BUILD()
std::string AXObject::GetAXTreeForThis() const {
  return TreeToStringWithMarkedObjectHelper(AXObjectCache().Root(), this);
}

void AXObject::ShowAXTreeForThis() const {
  DLOG(INFO) << "\n" << GetAXTreeForThis();
}

#endif

// static
bool AXObject::HasAriaAttribute(const Element& element,
                                const QualifiedName& attribute) {
  if (element.HasElementData() && element.FastHasAttribute(attribute)) {
    return true;
  }

  if (!element.IsCustomElement()) {
    return false;
  }
  const ElementInternals* internals = element.GetElementInternals();
  return internals && internals->HasAttribute(attribute);
}

bool AXObject::HasAriaAttribute(const QualifiedName& attribute) const {
  Element* element = GetElement();
  if (!element) {
    return false;
  }
  return HasAriaAttribute(*element, attribute);
}

// static
const AtomicString& AXObject::AriaAttribute(const Element& element,
                                            const QualifiedName& attribute) {
  if (element.HasElementData()) {
    const AtomicString& value = element.FastGetAttribute(attribute);
    if (!value.IsNull()) {
      return value;
    }
  }
  return GetInternalsAttribute(element, attribute);
}

const AtomicString& AXObject::AriaAttribute(
    const QualifiedName& attribute) const {
  Element* element = GetElement();
  return element ? AriaAttribute(*element, attribute) : g_null_atom;
}

// static
bool AXObject::IsAriaAttributeTrue(const Element& element,
                                   const QualifiedName& attribute) {
  const AtomicString& value = AriaAttribute(element, attribute);
  return !value.empty() && !EqualIgnoringAsciiCase(value, "undefined") &&
         !EqualIgnoringAsciiCase(value, "false");
}

// ARIA attributes are true if they are not empty, "false" or "undefined".
bool AXObject::IsAriaAttributeTrue(const QualifiedName& attribute) const {
  Element* element = GetElement();
  return element ? IsAriaAttributeTrue(*element, attribute) : false;
}

bool AXObject::AriaBooleanAttribute(const Element& element,
                                    const QualifiedName& attribute,
                                    bool* out_value) {
  const AtomicString& value = AriaAttribute(element, attribute);
  if (value == g_null_atom || value.empty() ||
      EqualIgnoringAsciiCase(value, "undefined")) {
    if (out_value) {
      *out_value = false;
    }
    return false;
  }
  if (out_value) {
    *out_value = !EqualIgnoringAsciiCase(value, "false");
  }
  return true;
}

bool AXObject::AriaBooleanAttribute(const QualifiedName& attribute,
                                    bool* out_value) const {
  if (auto* element = GetElement()) {
    return AriaBooleanAttribute(*element, attribute, out_value);
  }

  if (out_value) {
    *out_value = false;
  }

  return false;
}

bool AXObject::AriaIntAttribute(const QualifiedName& attribute,
                                int32_t* out_value) const {
  const AtomicString& value = AriaAttribute(attribute);
  if (value == g_null_atom || value.empty()) {
    if (out_value) {
      *out_value = 0;
    }
    return false;
  }

  int int_value = StringToIntLoose(value).value_or(0);
  int value_if_less_than_1 = 1;

  if (attribute == html_names::kAriaSetsizeAttr) {
    // -1 is a special "indeterminate" value for aria-setsize.
    // However, any value that's not a positive number should be given the
    // intederminate treatment.
    value_if_less_than_1 = -1;
  } else if (attribute == html_names::kAriaPosinsetAttr ||
             attribute == html_names::kAriaLevelAttr) {
    value_if_less_than_1 = 1;
  } else {
    // For now, try to get the illegal attribute, but catch the error.
    NOTREACHED() << "Not an int attribute.";
  }

  if (out_value) {
    *out_value = int_value < 1 ? value_if_less_than_1 : int_value;
  }

  return true;
}

bool AXObject::AriaFloatAttribute(const QualifiedName& attribute,
                                  float* out_value) const {
  const AtomicString& value = AriaAttribute(attribute);
  if (value == g_null_atom) {
    if (out_value) {
      *out_value = 0.0;
    }
    return false;
  }

  if (out_value) {
    *out_value = StringToFloat(value).value_or(0);
  }
  return true;
}

const AtomicString& AXObject::AriaTokenAttribute(
    const QualifiedName& attribute) const {
  return AriaTokenAttributeFromValue(attribute, AriaAttribute(attribute));
}

// static
const AtomicString& AXObject::GetInternalsAttribute(
    const Element& element,
    const QualifiedName& attribute) {
  if (!element.IsCustomElement()) {
    return g_null_atom;
  }
  const ElementInternals* internals = element.GetElementInternals();
  if (!internals) {
    return g_null_atom;
  }
  return internals->FastGetAttribute(attribute);
}

void AXObject::SetCachedValuesNeedUpdate(
    bool cached_values_need_update,
    std::optional<TreeUpdateReason> reason) {
  cached_values_need_update_ = cached_values_need_update;
  if (cached_values_need_update) {
    is_cached_local_bounding_box_valid_ = false;
  }
  has_cached_values_dirty_reason_ =
      cached_values_need_update && reason.has_value();
  if (has_cached_values_dirty_reason_) {
    cached_values_dirty_reason_ = *reason;
  }
#if AX_FAIL_FAST_BUILD()
  CHECK(ax_object_cache_);
  if (cached_values_need_update) {
    CHECK(reason);
    AXObjectCache().AddNodeRequiringCacheUpdate(AXObjectID(), reason.value());
  } else {
    AXObjectCache().RemoveNodeRequiringCacheUpdate(AXObjectID());
  }
#endif
}

namespace {

void SerializeAriaNotificationAttributes(const AriaNotifications& notifications,
                                         ui::AXNodeData* node_data) {
  DCHECK(node_data);

  const auto size = notifications.Size();
  if (!size) {
    // Avoid serializing empty attribute lists if there are no notifications.
    return;
  }

  std::vector<std::string> announcements;
  std::vector<int32_t> priority_properties;
  std::vector<int32_t> interrupt_properties;
  std::vector<std::string> notification_types;

  announcements.reserve(size);
  priority_properties.reserve(size);
  interrupt_properties.reserve(size);
  notification_types.reserve(size);

  for (const auto& notification : notifications) {
    announcements.emplace_back(TruncateString(notification.Announcement()));
    priority_properties.emplace_back(
        static_cast<int32_t>(notification.Priority()));
    if (RuntimeEnabledFeatures::AriaNotifyV2Enabled()) {
      notification_types.emplace_back(TruncateString(notification.Type()));
      interrupt_properties.emplace_back(
          static_cast<int32_t>(notification.Interrupt()));
    } else {
      notification_types.emplace_back();
      interrupt_properties.emplace_back(static_cast<int32_t>(
          ax::mojom::blink::AriaNotificationInterrupt::kNone));
    }
  }

  node_data->AddStringListAttribute(
      ax::mojom::blink::StringListAttribute::kAriaNotificationAnnouncements,
      announcements);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kAriaNotificationPriorityProperties,
      priority_properties);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kAriaNotificationInterruptProperties,
      interrupt_properties);
  node_data->AddStringListAttribute(
      ax::mojom::blink::StringListAttribute::kAriaNotificationTypes,
      notification_types);
}

}  // namespace

void AXObject::Serialize(ui::AXNodeData* node_data,
                         ui::AXMode accessibility_mode) const {
  bool is_snapshot = AXObjectCache().IsForSnapshot();

  // Reduce redundant ancestor chain walking for display lock computations.
  auto memoization_scope =
      DisplayLockUtilities::CreateLockCheckMemoizationScope();

  node_data->role = ComputeFinalRoleForSerialization();
  if (accessibility_mode.has_mode(ui::AXMode::kNativeAdaptedWebContents) &&
      IsRoot()) {
    node_data->role = ax::mojom::blink::Role::kGenericContainer;
  }
  node_data->id = AXObjectID();

  PreSerializationConsistencyCheck();

  if (node_data->role == ax::mojom::blink::Role::kInlineTextBox) {
    SerializeInlineTextBox(node_data);
    return;
  }

  // Serialize a few things that we need even for ignored nodes.
  if (CanSetFocusAttribute()) {
    node_data->AddState(ax::mojom::blink::State::kFocusable);
  }

  bool is_visible = IsVisible();
  if (!is_visible)
    node_data->AddState(ax::mojom::blink::State::kInvisible);

  if (is_visible || CanSetFocusAttribute()) {
    // If the author applied the ARIA "textbox" role on something that is not
    // (currently) editable, this may be a read-only rich-text object. Or it
    // might just be bad authoring. Either way, we want to expose its
    // descendants, especially the interactive ones which might gain focus.
    bool is_non_atomic_textfield_root = IsARIATextField();

    // Preserve continuity in subtrees of richly editable content by including
    // richlyEditable state even if ignored.
    if (IsEditable()) {
      node_data->AddState(ax::mojom::blink::State::kEditable);
      if (!is_non_atomic_textfield_root)
        is_non_atomic_textfield_root = IsEditableRoot();

      if (IsRichlyEditable())
        node_data->AddState(ax::mojom::blink::State::kRichlyEditable);
    }
    if (is_non_atomic_textfield_root) {
      node_data->AddBoolAttribute(
          ax::mojom::blink::BoolAttribute::kNonAtomicTextFieldRoot, true);
    }
  }

  if (!accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    SerializeBoundingBoxAttributes(*node_data);
  }

  if (accessibility_mode.has_mode(ui::AXMode::kExtendedProperties)) {
    // TODO(accessibility) We serialize these even on ignored nodes, in order
    // for the browser side to compute inherited colors for descendants, but we
    // do not ensure that elements that change foreground/background color are
    // included in the tree. Could this lead to errors?
    // See All/DumpAccess*.AccessibilityCSSBackgroundColorTransparent/blink.

    SerializeColorAttributes(node_data);  // Blends using all nodes' values.
  }

  if (accessibility_mode.has_mode(ui::AXMode::kExtendedProperties) ||
      accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    SerializeLangAttribute(node_data);  // Propagates using all nodes' values.
  }

  // Always try to serialize child tree ids.
  SerializeChildTreeID(node_data);

  SerializeAriaNotificationAttributes(
      AXObjectCache().RetrieveAriaNotifications(this), node_data);

  // Over write ignored status when printing to PDF. All text that appears
  // in the PDF should appear in the PDF's structured tree.
  bool ignore = IsIgnored();
  if (accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    if (node_data->role == ax::mojom::blink::Role::kStaticText ||
        node_data->role == ax::mojom::blink::Role::kRubyAnnotation) {
      ignore = false;
    }
  }

  // Return early. The following attributes are unnecessary for ignored nodes.
  // Exception: focusable ignored nodes are fully serialized, so that reasonable
  // verbalizations can be made if they actually receive focus.
  if (ignore) {
    node_data->AddState(ax::mojom::blink::State::kIgnored);
    if (!CanSetFocusAttribute()) {
      return;
    }
  }

  if (RoleValue() != ax::mojom::blink::Role::kStaticText) {
    // Needed on Android for testing frameworks.
    SerializeHTMLId(node_data);
  }

  SerializeUnignoredAttributes(node_data, accessibility_mode, is_snapshot);

  if (!accessibility_mode.has_mode(ui::AXMode::kExtendedProperties) &&
      !accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    // Return early. None of the following attributes are needed outside of
    // screen reader mode or PDF printing.
    return;
  }

  // TODO(crbug.com/469328924): Not all of the attributes in
  // SerializeScreenReaderAttributes are needed for PDF printing. Refactor this
  // function (and maybe all of Serialize) to better separate out attributes
  // needed printing and other modes.
  SerializeScreenReaderAttributes(node_data);

  if (accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    // Return early. None of the following attributes are needed for PDFs.
    return;
  }

  if (LiveRegionRoot())
    SerializeLiveRegionAttributes(node_data);

  if (GetElement() && accessibility_mode.has_mode(ui::AXMode::kHTML)) {
    if (is_snapshot) {
      SerializeHTMLAttributesForSnapshot(node_data);
    } else {
      SerializeHTMLNonStandardAttributesForJAWS(node_data);
    }
  }
  SerializeOtherScreenReaderAttributes(node_data);
  SerializeMathContent(node_data);
}

void AXObject::SerializeBoundingBoxAttributes(ui::AXNodeData& dst) const {
  bool clips_children = false;
  PopulateAXRelativeBounds(dst.relative_bounds, &clips_children);
  if (clips_children) {
    dst.AddBoolAttribute(ax::mojom::blink::BoolAttribute::kClipsChildren, true);
  }

  if (IsLineBreakingObject()) {
    dst.AddBoolAttribute(ax::mojom::blink::BoolAttribute::kIsLineBreakingObject,
                         true);
  }
  gfx::Point scroll_offset = GetScrollOffset();
  AXObjectCache().SetCachedBoundingBox(AXObjectID(), dst.relative_bounds,
                                       scroll_offset.x(), scroll_offset.y());

#if BUILDFLAG(IS_ANDROID)
  if (blink::features::IsXrDevice() && GetPaintOrder() > 0) {
    dst.AddIntAttribute(ax::mojom::blink::IntAttribute::kPaintOrder,
                        GetPaintOrder());
  }
#endif
}

static bool AXShouldIncludePageScaleFactorInRoot() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_MAC)
  return true;
#else
  return false;
#endif
}

void AXObject::PopulateAXRelativeBounds(ui::AXRelativeBounds& bounds,
                                        bool* clips_children) const {
  AXObject* offset_container;
  gfx::RectF bounds_in_container;
  gfx::Transform container_transform;
  GetRelativeBounds(&offset_container, bounds_in_container, container_transform,
                    clips_children);

  // CSS math functions can produce infinities or NaNs which must be sanitized
  // before reaching Mojo to avoid security validation errors.
  if (!std::isfinite(bounds_in_container.x())) {
    bounds_in_container.set_x(0);
  }
  if (!std::isfinite(bounds_in_container.y())) {
    bounds_in_container.set_y(0);
  }
  if (!std::isfinite(bounds_in_container.width())) {
    bounds_in_container.set_width(0);
  }
  if (!std::isfinite(bounds_in_container.height())) {
    bounds_in_container.set_height(0);
  }

  if (!container_transform.IsIdentity()) {
    for (int i = 0; i < 4; ++i) {
      for (int j = 0; j < 4; ++j) {
        if (!std::isfinite(container_transform.rc(i, j))) {
          container_transform.MakeIdentity();
          goto done;
        }
      }
    }
  }
done:

  bounds.bounds = bounds_in_container;
  if (offset_container && !offset_container->IsDetached())
    bounds.offset_container_id = offset_container->AXObjectID();

  if (AXShouldIncludePageScaleFactorInRoot() && IsRoot()) {
    const Page* page = GetDocument()->GetPage();
    container_transform.Scale(page->PageScaleFactor(), page->PageScaleFactor());
    container_transform.Translate(
        -page->GetVisualViewport().VisibleRect().origin().OffsetFromOrigin());
  }

  if (!container_transform.IsIdentity())
    bounds.transform = std::make_unique<gfx::Transform>(container_transform);
}

void AXObject::SerializeActionAttributes(ui::AXNodeData* node_data) const {
  if (CanSetValueAttribute())
    node_data->AddAction(ax::mojom::blink::Action::kSetValue);
  if (IsSlider()) {
    node_data->AddAction(ax::mojom::blink::Action::kDecrement);
    node_data->AddAction(ax::mojom::blink::Action::kIncrement);
  }
  if (IsUserScrollable()) {
    node_data->AddAction(ax::mojom::blink::Action::kScrollUp);
    node_data->AddAction(ax::mojom::blink::Action::kScrollDown);
    node_data->AddAction(ax::mojom::blink::Action::kScrollLeft);
    node_data->AddAction(ax::mojom::blink::Action::kScrollRight);
    node_data->AddAction(ax::mojom::blink::Action::kScrollForward);
    node_data->AddAction(ax::mojom::blink::Action::kScrollBackward);
  }
}

void AXObject::SerializeChildTreeID(ui::AXNodeData* node_data) const {
  // If a child tree has explicitly been stitched at this object via the
  // `ax::mojom::blink::Action::kStitchChildTree`, then override any child trees
  // coming from HTML.
  if (auto child_tree_id =
          AXObjectCache().GetAXObjectChildAXTreeID(AXObjectID())) {
    node_data->AddChildTreeId(*child_tree_id);
    return;
  }

  // If this is an HTMLFrameOwnerElement (such as an iframe), we may need to
  // embed the ID of the child frame.
  if (!IsEmbeddingElement()) {
    // TODO(crbug.com/1342603) Determine why these are firing in the wild and,
    // once fixed, turn into a DCHECK.
    SANITIZER_CHECK(!IsFrame(GetNode()))
        << "If this is an iframe, it should also be a child tree owner: "
        << this;
    return;
  }

  // Do not attach hidden child trees.
  if (!IsVisible()) {
    return;
  }

  auto* html_frame_owner_element = To<HTMLFrameOwnerElement>(GetElement());

  Frame* child_frame = html_frame_owner_element->ContentFrame();
  if (!child_frame) {
    // TODO(crbug.com/1342603) Determine why these are firing in the wild and,
    // once fixed, turn into a DCHECK.
    SANITIZER_CHECK(IsDisabled()) << this;
    return;
  }

  std::optional<base::UnguessableToken> child_token =
      child_frame->GetEmbeddingToken();
  if (!child_token)
    return;  // No child token means that the connection isn't ready yet.

  DCHECK_EQ(ChildCountIncludingIgnored(), 0)
      << "Children won't exist until the trees are stitched together in the "
         "browser process. A failure means that a child node was incorrectly "
         "considered relevant by AXObjectCacheImpl."
      << "\n* Parent: " << this
      << "\n* Frame owner: " << IsA<HTMLFrameOwnerElement>(GetNode())
      << "\n* Element src: "
      << GetElement()->FastGetAttribute(html_names::kSrcAttr)
      << "\n* First child: " << FirstChildIncludingIgnored();

  ui::AXTreeID child_tree_id = ui::AXTreeID::FromToken(child_token.value());
  node_data->AddChildTreeId(child_tree_id);
}

ax::mojom::blink::HasPopup AXObject::ComputeHasPopupForSerialization() const {
  ax::mojom::blink::HasPopup has_popup = HasPopup();
  if (has_popup != ax::mojom::blink::HasPopup::kFalse) {
    return has_popup;
  }
  const ax::mojom::blink::Role role = RoleValue();
  if (role == ax::mojom::blink::Role::kPopUpButton ||
      role == ax::mojom::blink::Role::kComboBoxSelect) {
    return ax::mojom::blink::HasPopup::kMenu;
  }
  if (ui::IsComboBox(role)) {
    return ax::mojom::blink::HasPopup::kListbox;
  }
  return ax::mojom::blink::HasPopup::kFalse;
}

void AXObject::CollectImplicitActions(AXObjectVector& actions_out) const {
  // Serialize implicit actions for the following roles only.
  const ax::mojom::blink::Role role = RoleValue();
  if (role != ax::mojom::blink::Role::kMenuItem &&
      role != ax::mojom::blink::Role::kListBoxOption &&
      role != ax::mojom::blink::Role::kMenuListOption) {
    return;
  }

  // Sometimes the children of these elements are nested in a generic container,
  // skip the container to reach the actions we wish to surface.
  const AXObjectVector& children = ChildrenIncludingIgnored();
  const AXObject* only_child =
      children.size() == 1 ? children[0].Get() : nullptr;
  const ax::mojom::blink::Role only_child_role =
      only_child ? only_child->RoleValue() : ax::mojom::blink::Role::kUnknown;
  const bool has_container =
      only_child_role == ax::mojom::blink::Role::kGenericContainer ||
      only_child_role == ax::mojom::blink::Role::kNone;
  const AXObjectVector& potential_actions =
      has_container ? only_child->ChildrenIncludingIgnored() : children;

  for (const Member<AXObject>& child : potential_actions) {
    const ax::mojom::blink::Role child_role = child->RoleValue();
    if ((child_role == ax::mojom::blink::Role::kButton ||
         child_role == ax::mojom::blink::Role::kLink) &&
        IsValidAriaActionsTarget(*child)) {
      actions_out.push_back(child);
    }
  }
}

AXObject::AXObjectVector AXObject::ActionsForSerialization() const {
  AXObjectVector actions;
  const Element* element = GetElement();
  const ax::mojom::blink::Role role = RoleValue();
  if (RuntimeEnabledFeatures::AriaActionsEnabled() && element &&
      RoleSupportsAriaAttribute(role, html_names::kAriaActionsAttr)) {
    AXObjectVector action_targets =
        RelationVectorFromAria(html_names::kAriaActionsAttr);
    if (!action_targets.empty()) {
      HeapHashSet<Member<AXObject>> seen_targets;
      for (const Member<AXObject>& target : action_targets) {
        if (seen_targets.insert(target).is_new_entry &&
            IsValidAriaActionsTarget(*target) && !target->IsIgnored()) {
          actions.push_back(target);
        }
      }
    }
  }

  // Author-defined actions should take precedence over implicit ones.
  if (RuntimeEnabledFeatures::AccessibilityImplicitActionsEnabled() &&
      (!element || !HasAriaAttribute(*element, html_names::kAriaActionsAttr))) {
    CollectImplicitActions(actions);
  }

  return actions;
}

AXObject::AXObjectVector AXObject::ControlsForSerialization() const {
  AXObjectVector controls;
  if (GetElement()) {
    controls = RelationVectorFromAria(html_names::kAriaControlsAttr);
    EraseIf(controls,
            [](const Member<AXObject>& obj) { return obj->IsIgnored(); });
  }

  // Try to get an aria-controls listbox for an <input role="combobox">.
  if (controls.empty()) {
    if (AXObject* combobox_listbox = GetControlsListboxForTextfieldCombobox()) {
      controls.push_back(combobox_listbox);
    } else if (AXObject* scroller = GetControlsForOverflowNavigation()) {
      controls.push_back(scroller);
    } else if (AXObject* filter_listbox =
                   GetControlsListboxForFilterableSelect()) {
      controls.push_back(filter_listbox);
    }
  }

  if (AXObject* chooser_popup = ChooserPopup()) {
    controls.push_back(chooser_popup);
  }

  return controls;
}

AXObject::AXObjectVector AXObject::DetailsForSerialization(
    std::optional<ax::mojom::blink::DetailsFrom>* details_from_out,
    bool* has_interest_for_out) const {
  if (details_from_out) {
    *details_from_out = std::nullopt;
  }
  if (has_interest_for_out) {
    *has_interest_for_out = false;
  }

  AXObjectVector details;
  const Element* element = GetElement();
  if (!element) {
    return details;
  }

  details = RelationVectorFromAria(html_names::kAriaDetailsAttr);
  EraseIf(details,
          [](const Member<AXObject>& obj) { return obj->IsIgnored(); });

  // An interest invoker exposes that it has a rich hint, even while the hint is
  // hidden, and regardless of whether a details relation is set below. See
  // https://open-ui.org/components/interest-invokers.explainer/#rich-hints-aka-hovercards-or-other
  AXObject* rich_hint = GetRichHintTargetPopover();
  if (rich_hint && has_interest_for_out) {
    *has_interest_for_out = true;
  }

  // aria-details was used -- it may have set a relation, unless the attribute
  // value did not point to valid elements (e.g aria-details=""). Whether it
  // actually set the relation or not, the author's intent in using the
  // aria-details attribute is understood to mean that no automatic relation
  // should be set.
  if (HasAriaAttribute(*element, html_names::kAriaDetailsAttr)) {
    if (!details.empty() && details_from_out) {
      *details_from_out = ax::mojom::blink::DetailsFrom::kAriaDetails;
    }
    return details;
  }

  AXObject* computed_target = nullptr;
  std::optional<ax::mojom::blink::DetailsFrom> computed_details_from;

  // Add aria-details for an interest invoker while its rich hint is open. As
  // with the expanded state (see AXNodeObject::IsExpanded()), a rich hint
  // interest invoker takes precedence over commandfor and popovertarget
  // (combining them is an authoring error), even when the rich hint is closed.
  if (rich_hint) {
    auto* popover = To<HTMLElement>(rich_hint->GetElement());
    if (popover->popoverOpen()) {
      computed_target = GetPopoverForDetailsRelation(
          *popover, /*exclude_plain_content=*/false);
      computed_details_from = ax::mojom::blink::DetailsFrom::kInterestFor;
    }
  } else if (AXObject* command_for = GetCommandForElementForDetailsRelation()) {
    // Add aria-details for a command invoker.
    computed_target = command_for;
    computed_details_from = ax::mojom::blink::DetailsFrom::kCommandfor;
  } else if (AXObject* popover = GetPopoverTargetForInvoker()) {
    // Add aria-details for a popover invoker.
    computed_target = popover;
    computed_details_from = ax::mojom::blink::DetailsFrom::kPopoverTarget;
  } else if (AXObject* marker_target = GetScrollMarkerTarget()) {
    // Add aria-details for a scroll marker pseudo-element.
    computed_target = marker_target;
    computed_details_from =
        ax::mojom::blink::DetailsFrom::kCssScrollMarkerPseudoElement;
  }

  if (computed_target) {
    details.clear();
    details.push_back(computed_target);
    if (details_from_out) {
      *details_from_out = computed_details_from;
    }
  }

  return details;
}

AXObject::AXObjectVector AXObject::FlowtoForSerialization() const {
  if (!GetElement()) {
    return AXObjectVector();
  }
  AXObjectVector flowto = RelationVectorFromAria(html_names::kAriaFlowtoAttr);
  EraseIf(flowto, [](const Member<AXObject>& obj) { return obj->IsIgnored(); });
  return flowto;
}

AXObject::AXObjectVector AXObject::ErrorMessageForSerialization(
    ax::mojom::blink::InvalidState invalid_state) const {
  if (invalid_state == ax::mojom::blink::InvalidState::kFalse) {
    return AXObjectVector();
  }
  AXObjectVector error_messages = ErrorMessage();
  EraseIf(error_messages,
          [](const Member<AXObject>& obj) { return obj->IsIgnored(); });
  return error_messages;
}

void AXObject::SerializeColorAttributes(ui::AXNodeData* node_data) const {
  // Text attributes.
  if (RGBA32 bg_color = BackgroundColor()) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kBackgroundColor,
                               bg_color);
  }

  if (RGBA32 color = GetColor()) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kColor, color);
  }
}

void AXObject::SerializeElementAttributes(ui::AXNodeData* node_data) const {
  Element* element = GetElement();
  if (!element)
    return;

  if (const AtomicString& class_name = element->GetClassAttribute()) {
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kClassName, class_name);
  }

  // Expose StringAttribute::kRole, which is used for the xml-roles object
  // attribute. Prefer the raw ARIA role attribute value, otherwise, the ARIA
  // equivalent role is used, if it is a role that is exposed in xml-roles.
  const AtomicString& role_str = GetRoleStringForSerialization(node_data);
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kRole, role_str);
}

void AXObject::SerializeHTMLTagAndClass(ui::AXNodeData* node_data) const {
  Element* element = GetElement();
  if (!element) {
    if (IsA<Document>(GetNode())) {
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kHtmlTag, "#document");
    }
    return;
  }

  TruncateAndAddStringAttribute(node_data,
                                ax::mojom::blink::StringAttribute::kHtmlTag,
                                element->TagQName().ToString().ToAsciiLower());

  if (const AtomicString& class_name = element->GetClassAttribute()) {
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kClassName, class_name);
  }
}

void AXObject::SerializeHTMLId(ui::AXNodeData* node_data) const {
  Element* element = GetElement();
  if (!element) {
    return;
  }

  TruncateAndAddStringAttribute(node_data,
                                ax::mojom::blink::StringAttribute::kHtmlId,
                                element->GetIdAttribute());
}

void AXObject::SerializeHTMLAttributesForSnapshot(
    ui::AXNodeData* node_data) const {
  for (const Attribute& attr : GetElement()->AttributesWithoutUpdate()) {
    const QualifiedName& attr_name = attr.GetName();
    if (attr_name == html_names::kIdAttr ||
        attr_name == html_names::kClassAttr) {
      // Attribute already in kHtmlId or kClassName.
      continue;
    }
    std::string name = attr_name.LocalName().ToAsciiLower().Utf8();
    std::string value = attr.Value().Utf8();
    node_data->html_attributes.push_back(std::make_pair(name, value));
  }
}

// For now, serialize for legacy support of nonstandard attributes equired by
// the JAWS screen reader.
// TODO(accessibility) Remove support once JAWS has released 2+ versions that
// do not require support.
void AXObject::SerializeHTMLNonStandardAttributesForJAWS(
    ui::AXNodeData* node_data) const {
#if BUILDFLAG(IS_WIN)
  static const base::NoDestructor<HashSet<AtomicString>> attributes_for_jaws(
      {// brailleonlyregion: a nonstandard attribute used by national testing
       // orgs to allow testing of reading ability by rendering only to Braille
       // display, and not to TTS.
       // TODO(https://github.com/w3c/aria/issues/2352): replace with ARIA
       // feature.
       AtomicString::FromLiteral<"brailleonlyregion">(),
       // data-at-shortcutkeys: a nonstandard attribute used by Twitter and
       // Facebook to provide keyboard shortcuts for an entire web page, in the
       // form of a parseable JSON map, which AT can use to help avoid keyboard
       // conflicts.
       // TODO(https://github.com/w3c/aria/issues/2351): Replace with ARIA
       // feature.
       AtomicString::FromLiteral<"data-at-shortcutkeys">(),
       // formcontrolname: a nonstandard attribute used by Angular and consumed
       // by some password managers (see https://crbug.com/378908266).
       AtomicString::FromLiteral<"formcontrolname">(),
       // The rest of these are used by proprietary JAWS scripts needed by
       // customers of JAWS/Vispero.
       AtomicString::FromLiteral<"headers">(),
       AtomicString::FromLiteral<"_segmentid">(),  // Nonstandard.
       AtomicString::FromLiteral<"aria-activedescendant">(),
       AtomicString::FromLiteral<"aria-checked">(),
       AtomicString::FromLiteral<"aria-describedby">(),
       AtomicString::FromLiteral<"aria-expanded">(),
       AtomicString::FromLiteral<"aria-labelledby">(),
       AtomicString::FromLiteral<"aria-pressed">(),
       AtomicString::FromLiteral<"aria-selected">(),
       AtomicString::FromLiteral<"display">(),  // Nonstandard.
       AtomicString::FromLiteral<"size">(),
       AtomicString::FromLiteral<"tabindex">(),
       AtomicString::FromLiteral<"title">()});

  for (const Attribute& attr : GetElement()->AttributesWithoutUpdate()) {
    // Add attribute if in the allow list.
    const QualifiedName& attr_qname = attr.GetName();
    const AtomicString& attr_name = attr_qname.LocalName();
    if (attributes_for_jaws->Contains(attr_name)) {
      std::string value = attr.Value().Utf8();
      node_data->html_attributes.push_back(
          std::make_pair(attr_name.Utf8(), value));
    }
  }
#endif
}

void AXObject::SerializeInlineTextBox(ui::AXNodeData* node_data) const {
  DCHECK_EQ(ax::mojom::blink::Role::kInlineTextBox, node_data->role);

  SerializeLineAttributes(node_data);
  SerializeBoundingBoxAttributes(*node_data);
  const auto text_direction = GetTextDirection();
  if (text_direction != ax::mojom::blink::WritingDirection::kNone) {
    node_data->SetTextDirection(text_direction);
  }

  Vector<int> character_offsets;
  TextCharacterOffsets(character_offsets);
  AddIntListAttributeFromOffsetVector(
      ax::mojom::blink::IntListAttribute::kCharacterOffsets, character_offsets,
      node_data);

  // TODO(accessibility) Only need these editable states on ChromeOS, which
  // should be able to infer them from the static text parent.
  if (IsEditable()) {
    node_data->AddState(ax::mojom::blink::State::kEditable);
    if (IsRichlyEditable()) {
      node_data->AddState(ax::mojom::blink::State::kRichlyEditable);
    }
  }

  ax::mojom::blink::NameFrom name_from;
  AXObjectVector name_objects;
  String name = GetName(name_from, &name_objects, nullptr);
  DCHECK_EQ(name_from, ax::mojom::blink::NameFrom::kContents);
  node_data->SetNameFrom(ax::mojom::blink::NameFrom::kContents);

  // Live frame trees can compute words across adjacent boxes on demand.
  const bool compute_words_in_browser =
      ::features::IsAccessibilityBrowserContextualWordBoundariesEnabled() &&
      !AXObjectCache().IsForSnapshot();
  if (!compute_words_in_browser && !name.ContainsOnlyWhitespaceOrEmpty()) {
    Vector<int> word_starts;
    Vector<int> word_ends;
    GetWordBoundariesForText(word_starts, word_ends, name);
    AddIntListAttributeFromOffsetVector(
        ax::mojom::blink::IntListAttribute::kWordStarts, word_starts,
        node_data);
    AddIntListAttributeFromOffsetVector(
        ax::mojom::blink::IntListAttribute::kWordEnds, word_ends, node_data);
  }

  if (ShouldOmitInlineTextBoxName(name)) {
    // The text of an only-child inline text box can be inferred directly
    // from the parent. No need to serialize redundant data.
    return;
  }

  TruncateAndAddStringAttribute(node_data,
                                ax::mojom::blink::StringAttribute::kName, name,
                                kMaxStringAttributeLength);
}

void AXObject::SerializeLangAttribute(ui::AXNodeData* node_data) const {
  AXObject* parent = ParentObject();
  if (Language().length()) {
    // Trim redundant languages.
    if (!parent || parent->Language() != Language()) {
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kLanguage, Language());
    }
  }
}

void AXObject::SerializeLineAttributes(ui::AXNodeData* node_data) const {
  AXObjectCache().ComputeNodesOnLine(GetLayoutObject());

  if (AXObject* next_on_line = NextOnLine()) {
    CHECK(!next_on_line->IsDetached());
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kNextOnLineId,
                               next_on_line->AXObjectID());
  }

  if (AXObject* prev_on_line = PreviousOnLine()) {
    CHECK(!prev_on_line->IsDetached());
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kPreviousOnLineId,
        prev_on_line->AXObjectID());
  }
}

void AXObject::SerializeListAttributes(ui::AXNodeData* node_data) const {
  if (int set_size = SetSize()) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kSetSize,
                               set_size);
  }

  if (int pos_in_set = PosInSet()) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kPosInSet,
                               pos_in_set);
  }
}

void AXObject::SerializeListMarkerAttributes(ui::AXNodeData* node_data) const {
  DCHECK_EQ(ax::mojom::blink::Role::kListMarker, node_data->role);

  Vector<int> word_starts;
  Vector<int> word_ends;
  GetWordBoundaries(word_starts, word_ends);
  AddIntListAttributeFromOffsetVector(
      ax::mojom::blink::IntListAttribute::kWordStarts, word_starts, node_data);
  AddIntListAttributeFromOffsetVector(
      ax::mojom::blink::IntListAttribute::kWordEnds, word_ends, node_data);
}

void AXObject::SerializeLiveRegionAttributes(ui::AXNodeData* node_data) const {
  DCHECK(LiveRegionRoot());

  node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kLiveAtomic,
                              LiveRegionAtomic());
  TruncateAndAddStringAttribute(node_data,
                                ax::mojom::blink::StringAttribute::kLiveStatus,
                                LiveRegionStatus());
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kLiveRelevant,
      LiveRegionRelevant());
  // If we are not at the root of an atomic live region.
  if (ContainerLiveRegionAtomic() && !LiveRegionRoot()->IsDetached() &&
      !LiveRegionAtomic()) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kMemberOfId,
                               LiveRegionRoot()->AXObjectID());
  }
  node_data->AddBoolAttribute(
      ax::mojom::blink::BoolAttribute::kContainerLiveAtomic,
      ContainerLiveRegionAtomic());
  node_data->AddBoolAttribute(
      ax::mojom::blink::BoolAttribute::kContainerLiveBusy,
      ContainerLiveRegionBusy());
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kContainerLiveStatus,
      ContainerLiveRegionStatus());
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kContainerLiveRelevant,
      ContainerLiveRegionRelevant());
}

void AXObject::SerializeNameAndDescriptionAttributes(
    ui::AXMode accessibility_mode,
    ui::AXNodeData* node_data) const {
  ax::mojom::blink::NameFrom name_from;
  AXObjectVector name_objects;
  std::string serialized_name = SerializedName(&name_from, &name_objects);

  if (name_from == ax::mojom::blink::NameFrom::kAttributeExplicitlyEmpty) {
    node_data->AddStringAttribute(ax::mojom::blink::StringAttribute::kName,
                                  std::string());
    node_data->SetNameFrom(
        ax::mojom::blink::NameFrom::kAttributeExplicitlyEmpty);
  } else if (!serialized_name.empty()) {
    node_data->AddStringAttribute(ax::mojom::blink::StringAttribute::kName,
                                  serialized_name);
    node_data->SetNameFrom(name_from);
    AddIntListAttributeFromObjects(
        ax::mojom::blink::IntListAttribute::kLabelledbyIds, name_objects,
        node_data);
  } else if (name_from == ax::mojom::blink::NameFrom::kProhibited) {
    node_data->SetNameFrom(ax::mojom::blink::NameFrom::kProhibited);
  }

  ax::mojom::blink::DescriptionFrom description_from;
  AXObjectVector description_objects;
  String description =
      Description(name_from, description_from, &description_objects);
  if (description.empty()) {
    DCHECK_NE(name_from, ax::mojom::blink::NameFrom::kProhibited)
        << "Should expose prohibited name as description: " << GetNode();
  } else {
    DCHECK_NE(description_from, ax::mojom::blink::DescriptionFrom::kNone)
        << this << "\n* Description: " << description;
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kDescription,
        description);
    node_data->SetDescriptionFrom(description_from);
    AddIntListAttributeFromObjects(
        ax::mojom::blink::IntListAttribute::kDescribedbyIds,
        description_objects, node_data);
  }

  String title = Title(name_from);
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kTooltip, title);

  if (!accessibility_mode.has_mode(ui::AXMode::kExtendedProperties)) {
    return;
  }

  String placeholder = Placeholder(name_from);
  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kPlaceholder, placeholder);
}

void AXObject::SerializeScreenReaderAttributes(ui::AXNodeData* node_data) const {
  if (ui::IsText(RoleValue())) {
    // Don't serialize these attributes on text, where it is uninteresting.
    return;
  }
  SerializeHTMLTagAndClass(node_data);

  if (Element* element = GetElement()) {
    if (const ComputedStyle* computed_style = element->GetComputedStyle()) {
      SerializeDisplayStyle(*computed_style, node_data);
    }

    // Whether it has ARIA attributes at all.
    if (ElementHasAnyAriaAttribute()) {
      node_data->AddBoolAttribute(
          ax::mojom::blink::BoolAttribute::kHasAriaAttribute, true);
    }
  }

  String keyboard_shortcut = KeyboardShortcut();
  if (keyboard_shortcut.length() &&
      !node_data->HasStringAttribute(
          ax::mojom::blink::StringAttribute::kKeyShortcuts)) {
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kKeyShortcuts,
        keyboard_shortcut);
  }

  if (AXObject* active_descendant = ActiveDescendant()) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kActivedescendantId,
        active_descendant->AXObjectID());
  }

  const ax::mojom::blink::CheckedState checked_state = CheckedState();
  if (checked_state != ax::mojom::blink::CheckedState::kNone) {
    node_data->SetCheckedState(checked_state);
  }

  SerializeTextChangeTypesAttributes(node_data);
}

String AXObject::KeyboardShortcut() const {
  const AtomicString& access_key = AccessKey();
  if (access_key.IsNull())
    return String();

  static base::NoDestructor<String> modifier_string;
  if (modifier_string->IsNull()) {
    unsigned modifiers = KeyboardEventManager::kAccessKeyModifiers;
    // Follow the same order as Mozilla MSAA implementation:
    // Ctrl+Alt+Shift+Meta+key. MSDN states that keyboard shortcut strings
    // should not be localized and defines the separator as "+".
    StringBuilder modifier_string_builder;
    if (modifiers & WebInputEvent::kControlKey)
      modifier_string_builder.Append("Ctrl+");
    if (modifiers & WebInputEvent::kAltKey)
      modifier_string_builder.Append("Alt+");
    if (modifiers & WebInputEvent::kShiftKey)
      modifier_string_builder.Append("Shift+");
    if (modifiers & WebInputEvent::kMetaKey)
      modifier_string_builder.Append("Win+");
    *modifier_string = modifier_string_builder.ReleaseString();
  }

  return StrCat({*modifier_string, access_key});
}

void AXObject::SerializeOtherScreenReaderAttributes(
    ui::AXNodeData* node_data) const {
  DCHECK_NE(node_data->role, ax::mojom::blink::Role::kUnknown);

  // Text nodes without an associated `Element` cannot have HTML/ARIA attributes
  // or role-specific properties handled below (such as links, form controls,
  // or dialogs). They only need line attributes and their default action verb
  // (e.g., `kClickAncestor` when inside a clickable element).
  if (node_data->role == ax::mojom::blink::Role::kStaticText && !GetElement()) {
    SerializeLineAttributes(node_data);
    if (const ax::mojom::blink::DefaultActionVerb action = Action();
        action != ax::mojom::blink::DefaultActionVerb::kNone) {
      node_data->SetDefaultActionVerb(action);
    }
    return;
  }

  if (IsA<Document>(GetNode())) {
    // The busy attribute is only relevant for actual Documents, not popups.
    if (RoleValue() == ax::mojom::blink::Role::kRootWebArea && !IsLoaded()) {
      node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kBusy, true);
    }

    if (AXObject* parent = ParentObject()) {
      DCHECK(parent->ChooserPopup() == this)
          << "ChooserPopup missing for: " << parent;
      node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kPopupForId,
                                 parent->AXObjectID());
    }
  } else {
    SerializeLineAttributes(node_data);
  }

  if (node_data->role == ax::mojom::blink::Role::kColorWell) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kColorValue,
                               ColorValue());
  }

  if (node_data->role == ax::mojom::blink::Role::kLink) {
    AXObject* target = InPageLinkTarget();
    if (target) {
      int32_t target_id = target->AXObjectID();
      node_data->AddIntAttribute(
          ax::mojom::blink::IntAttribute::kInPageLinkTargetId, target_id);
    }

    // `ax::mojom::blink::StringAttribute::kLinkTarget` is only valid on <a> and
    // <area> elements. <area> elements should link to something in order to be
    // considered, see `AXImageMap::Role()`.
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kLinkTarget,
        EffectiveTarget());
  }

  if (node_data->role == ax::mojom::blink::Role::kRadioButton) {
    AddIntListAttributeFromObjects(
        ax::mojom::blink::IntListAttribute::kRadioGroupIds,
        RadioButtonsInGroup(), node_data);
  }

  const ax::mojom::blink::AriaCurrentState aria_current = GetAriaCurrentState();
  if (aria_current != ax::mojom::blink::AriaCurrentState::kNone) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kAriaCurrentState,
        static_cast<int32_t>(aria_current));
  }

  const ax::mojom::blink::InvalidState invalid_state = GetInvalidState();
  if (invalid_state != ax::mojom::blink::InvalidState::kNone) {
    node_data->SetInvalidState(invalid_state);
  }

  if (node_data->role == ax::mojom::blink::Role::kListMarker) {
    SerializeListMarkerAttributes(node_data);
  }

  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kAccessKey, AccessKey());

  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kAutoComplete,
      AutoComplete());

  const ax::mojom::blink::DefaultActionVerb action = Action();
  if (action != ax::mojom::blink::DefaultActionVerb::kNone) {
    node_data->SetDefaultActionVerb(action);
  }

  AddIntListAttributeFromObjects(
      ax::mojom::blink::IntListAttribute::kErrormessageIds,
      ErrorMessageForSerialization(invalid_state), node_data,
      /*include_ignored=*/true);

  if (ui::SupportsHierarchicalLevel(node_data->role) && HierarchicalLevel()) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kHierarchicalLevel,
        HierarchicalLevel());
  }

  if (CanvasHasFallbackContent()) {
    node_data->AddBoolAttribute(
        ax::mojom::blink::BoolAttribute::kCanvasHasFallback, true);
  }

  if (node_data->role == ax::mojom::blink::Role::kCanvas) {
    String canvas_annotation = CanvasAnnotation();
    if (!canvas_annotation.empty()) {
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kCanvasAnnotation,
          canvas_annotation);
    }
  }

  if (IsRangeValueSupported()) {
    float value;
    if (ValueForRange(&value)) {
      node_data->AddFloatAttribute(
          ax::mojom::blink::FloatAttribute::kValueForRange, value);
    }

    float max_value;
    if (MaxValueForRange(&max_value)) {
      node_data->AddFloatAttribute(
          ax::mojom::blink::FloatAttribute::kMaxValueForRange, max_value);
    }

    float min_value;
    if (MinValueForRange(&min_value)) {
      node_data->AddFloatAttribute(
          ax::mojom::blink::FloatAttribute::kMinValueForRange, min_value);
    }

    float step_value;
    if (StepValueForRange(&step_value)) {
      node_data->AddFloatAttribute(
          ax::mojom::blink::FloatAttribute::kStepValueForRange, step_value);
    }
  }

  if (ui::IsDialog(node_data->role)) {
    node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kModal,
                                IsModal());
  }
}

void AXObject::SerializeMathContent(ui::AXNodeData* node_data) const {
  const Element* element = GetElement();
  if (!element) {
    return;
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  if (node_data->role == ax::mojom::blink::Role::kMath ||
      node_data->role == ax::mojom::blink::Role::kMathMLMath) {
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kMathContent,
        element->GetInnerHTMLString(), kMaxStaticTextLength);
  }
#elif BUILDFLAG(IS_ANDROID)
  if (element->IsMathMLElement()) {
    // Add `arg` and `intent` attributes if non-empty.
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kMathArg,
        element->getAttribute(mathml_names::kArgAttr));
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kMathIntent,
        element->getAttribute(mathml_names::kIntentAttr));
  }
#endif
}

void AXObject::SerializeScrollAttributes(ui::AXNodeData* node_data) const {
  // Only mark as scrollable if user has actual scrollbars to use.
  node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kScrollable,
                              IsUserScrollable());
  // Provide x,y scroll info if scrollable in any way (programmatically or via
  // user).
  gfx::Point scroll_offset = GetScrollOffset();
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollX,
                             scroll_offset.x());
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollY,
                             scroll_offset.y());

  gfx::Point min_scroll_offset = MinimumScrollOffset();
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollXMin,
                             min_scroll_offset.x());
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollYMin,
                             min_scroll_offset.y());

  gfx::Point max_scroll_offset = MaximumScrollOffset();
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollXMax,
                             max_scroll_offset.x());
  node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kScrollYMax,
                             max_scroll_offset.y());
}

void AXObject::SerializeStyleAttributes(ui::AXNodeData* node_data) const {
  // Only serialize font family if there is one, and it is different from the
  // parent. Use the value from computed style first since that is a fast lookup
  // and comparison, and serialize the user-friendly name at points in the tree
  // where the font family changes between parent/child.
  // TODO(accessibility) No need to serialize these for inline text boxes.
  const AtomicString& computed_family = ComputedFontFamily();
  if (computed_family.length()) {
    AXObject* parent = ParentObjectUnignored();
    if (!parent || parent->ComputedFontFamily() != computed_family) {
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kFontFamily,
          FontFamilyForSerialization());
    }
  }

  // Font size is in pixels. A font size of 0 is valid in CSS and makes the
  // text invisible, so serialize it whenever there is a layout object (and
  // therefore a computed style) rather than only when it is non-zero.
  if (GetLayoutObject()) {
    node_data->AddFloatAttribute(ax::mojom::blink::FloatAttribute::kFontSize,
                                 FontSize());
  }

  if (float font_weight = FontWeight()) {
    node_data->AddFloatAttribute(ax::mojom::blink::FloatAttribute::kFontWeight,
                                 font_weight);
  }

  if (RoleValue() == ax::mojom::blink::Role::kListItem) {
    ax::mojom::blink::ListStyle list_style = GetListStyle();
    if (list_style != ax::mojom::blink::ListStyle::kNone) {
      node_data->SetListStyle(list_style);
    }
  }

  ax::mojom::blink::TextAlign text_align = GetTextAlign();
  if (text_align != ax::mojom::blink::TextAlign::kNone) {
    node_data->SetTextAlign(text_align);
  }

  float text_indent = GetTextIndent();
  if (text_indent != 0.0f) {
    node_data->AddFloatAttribute(ax::mojom::blink::FloatAttribute::kTextIndent,
                                 text_indent);
  }

  ax::mojom::blink::WritingDirection text_direction = GetTextDirection();
  if (text_direction != ax::mojom::blink::WritingDirection::kNone) {
    node_data->SetTextDirection(text_direction);
  }

  ax::mojom::blink::TextPosition text_position = GetTextPosition();
  if (text_position != ax::mojom::blink::TextPosition::kNone) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kTextPosition,
                               static_cast<int32_t>(text_position));
  }

  int32_t text_style = 0;
  ax::mojom::blink::TextDecorationStyle text_overline_style;
  ax::mojom::blink::TextDecorationStyle text_strikethrough_style;
  ax::mojom::blink::TextDecorationStyle text_underline_style;
  GetTextStyleAndTextDecorationStyle(&text_style, &text_overline_style,
                                     &text_strikethrough_style,
                                     &text_underline_style);
  if (text_style) {
    node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kTextStyle,
                               text_style);
  }

  if (text_overline_style != ax::mojom::blink::TextDecorationStyle::kNone) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kTextOverlineStyle,
        static_cast<int32_t>(text_overline_style));
  }

  if (text_strikethrough_style !=
      ax::mojom::blink::TextDecorationStyle::kNone) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kTextStrikethroughStyle,
        static_cast<int32_t>(text_strikethrough_style));
  }

  if (text_underline_style != ax::mojom::blink::TextDecorationStyle::kNone) {
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kTextUnderlineStyle,
        static_cast<int32_t>(text_underline_style));
  }
}

void AXObject::SerializeTableAttributes(ui::AXNodeData* node_data) const {
  ax::mojom::blink::Role role = RoleValue();
  if (ui::IsTableLike(role)) {
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaColumnCount,
                    html_names::kAriaColcountAttr, node_data,
                    ColumnCount() + 1);
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaRowCount,
                    html_names::kAriaRowcountAttr, node_data, RowCount() + 1);
  }

  if (ui::IsTableRow(role)) {
    AXObject* header = HeaderObject();
    if (header && !header->IsDetached()) {
      // TODO(crbug.com/380211806): these should be computed by ui::AXTableInfo
      // and removed here.
      node_data->AddIntAttribute(
          ax::mojom::blink::IntAttribute::kTableRowHeaderId,
          header->AXObjectID());
    }
  }

  if (ui::IsCellOrTableHeader(role)) {
    // Both HTML rowspan/colspan and ARIA rowspan/colspan are serialized.
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaCellColumnSpan,
                    html_names::kAriaColspanAttr, node_data, 1);
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kTableCellColumnSpan, ColumnSpan());
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaCellRowSpan,
                    html_names::kAriaRowspanAttr, node_data, 1);
    node_data->AddIntAttribute(
        ax::mojom::blink::IntAttribute::kTableCellRowSpan, RowSpan());
  }

  if (ui::IsCellOrTableHeader(role) || ui::IsTableRow(role)) {
    // aria-rowindex and aria-colindex are supported on cells, headers and
    // rows.
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaCellRowIndex,
                    html_names::kAriaRowindexAttr, node_data, 1);
    AddIntAttribute(this, ax::mojom::blink::IntAttribute::kAriaCellColumnIndex,
                    html_names::kAriaColindexAttr, node_data, 1);
    if (RuntimeEnabledFeatures::AriaRowColIndexTextEnabled()) {
      // TODO(accessibility): Remove deprecated attribute support for
      // aria-rowtext/aria-coltext once Sheets uses standard attribute names
      // aria-rowindextext/aria-colindextext.
      AtomicString aria_cell_row_index_text =
          AriaAttribute(html_names::kAriaRowindextextAttr);
      if (aria_cell_row_index_text.empty()) {
        aria_cell_row_index_text =
            AriaAttribute(DeprecatedAriaRowtextAttrName());
      }
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kAriaCellRowIndexText,
          aria_cell_row_index_text);
      AtomicString aria_cell_column_index_text =
          AriaAttribute(html_names::kAriaColindextextAttr);
      if (aria_cell_column_index_text.empty()) {
        aria_cell_column_index_text =
            AriaAttribute(DeprecatedAriaColtextAttrName());
      }
      TruncateAndAddStringAttribute(
          node_data,
          ax::mojom::blink::StringAttribute::kAriaCellColumnIndexText,
          aria_cell_column_index_text);
    }
  }

  if (ui::IsTableHeader(role)) {
    ax::mojom::blink::SortDirection sort_direction = GetSortDirection();
    if (sort_direction != ax::mojom::blink::SortDirection::kNone) {
      node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kSortDirection,
                                 static_cast<int32_t>(sort_direction));
    }
  }
}

// Attributes that don't need to be serialized on ignored nodes.
void AXObject::SerializeUnignoredAttributes(ui::AXNodeData* node_data,
                                            ui::AXMode accessibility_mode,
                                            bool is_snapshot) const {
  SerializeNameAndDescriptionAttributes(accessibility_mode, node_data);

  ax::mojom::blink::Role role = RoleValue();

  if (accessibility_mode.has_mode(ui::AXMode::kExtendedProperties)) {
    SerializeMarkerAttributes(node_data);
#if BUILDFLAG(IS_ANDROID)
    // On Android, style attributes are only serialized for snapshots, or, when
    // the experimental feature flag for text formatting data is enabled.
    if (is_snapshot || ::features::IsAccessibilityTextFormattingEnabled()) {
      SerializeStyleAttributes(node_data);
    }
#else
    SerializeStyleAttributes(node_data);
#endif
  } else if (accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    // For PDF printing, we need to serialize the list style to distinguish
    // ordered vs unordered lists in the PDF structure tree.
    if (role == ax::mojom::blink::Role::kListItem) {
      ax::mojom::blink::ListStyle list_style = GetListStyle();
      if (list_style != ax::mojom::blink::ListStyle::kNone) {
        node_data->SetListStyle(list_style);
      }
    }
  }

  if (IsLinked()) {
    node_data->AddState(ax::mojom::blink::State::kLinked);
    if (IsVisited()) {
      node_data->AddState(ax::mojom::blink::State::kVisited);
    }
  }

  if (IsNotUserSelectable()) {
    node_data->AddBoolAttribute(
        ax::mojom::blink::BoolAttribute::kNotUserSelectableStyle, true);
  }

  // If text, return early as a performance tweak, as the rest of the properties
  // in this method do not apply to text.
  if (role == ax::mojom::blink::Role::kStaticText) {
    return;
  }

  AccessibilityExpanded expanded = IsExpanded();
  if (expanded) {
    if (expanded == kExpandedCollapsed)
      node_data->AddState(ax::mojom::blink::State::kCollapsed);
    else if (expanded == kExpandedExpanded)
      node_data->AddState(ax::mojom::blink::State::kExpanded);
  }

  ax::mojom::blink::HasPopup has_popup = ComputeHasPopupForSerialization();
  if (has_popup != ax::mojom::blink::HasPopup::kFalse) {
    node_data->SetHasPopup(has_popup);
  }

  ax::mojom::blink::IsPopup is_popup = IsPopup();
  if (is_popup != ax::mojom::blink::IsPopup::kNone) {
    node_data->SetIsPopup(is_popup);
  }

  if (IsAutofillAvailable())
    node_data->AddState(ax::mojom::blink::State::kAutofillAvailable);

  if (IsDefault())
    node_data->AddState(ax::mojom::blink::State::kDefault);

  if (IsHovered())
    node_data->AddState(ax::mojom::blink::State::kHovered);

  if (IsMultiline())
    node_data->AddState(ax::mojom::blink::State::kMultiline);

  if (IsMultiSelectable())
    node_data->AddState(ax::mojom::blink::State::kMultiselectable);

  if (IsPasswordField())
    node_data->AddState(ax::mojom::blink::State::kProtected);

  if (IsRequired())
    node_data->AddState(ax::mojom::blink::State::kRequired);

  AccessibilitySelectedState selected = IsSelected();
  if (selected != blink::kSelectedStateUndefined) {
    node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kSelected,
                                selected == blink::kSelectedStateTrue);
    node_data->AddBoolAttribute(
        ax::mojom::blink::BoolAttribute::kSelectedFromFocus,
        IsSelectedFromFocus());
  }

  AccessibilityOrientation orientation = Orientation();
  if (orientation == kAccessibilityOrientationVertical) {
    node_data->AddState(ax::mojom::blink::State::kVertical);
  } else if (orientation == blink::kAccessibilityOrientationHorizontal) {
    node_data->AddState(ax::mojom::blink::State::kHorizontal);
  }

  if (accessibility_mode.has_mode(ui::AXMode::kExtendedProperties) ||
      accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    // Heading level.
    if (ui::IsHeading(role)) {
      if (int heading_level = HeadingLevel()) {
        node_data->AddIntAttribute(
            ax::mojom::blink::IntAttribute::kHierarchicalLevel, heading_level);
      }
    }

    SerializeListAttributes(node_data);
    SerializeTableAttributes(node_data);
  }

  if (accessibility_mode.has_mode(ui::AXMode::kPDFPrinting)) {
    // Return early. None of the following attributes are needed for PDFs.
    return;
  }

  switch (Restriction()) {
    case AXRestriction::kRestrictionReadOnly:
      node_data->SetRestriction(ax::mojom::blink::Restriction::kReadOnly);
      break;
    case AXRestriction::kRestrictionDisabled:
      node_data->SetRestriction(ax::mojom::blink::Restriction::kDisabled);
      break;
    case AXRestriction::kRestrictionNone:
      SerializeActionAttributes(node_data);
      break;
  }

  TruncateAndAddStringAttribute(
      node_data, ax::mojom::blink::StringAttribute::kUrl, Url().GetString());

  Element* element = GetElement();
  if (element) {
    // TODO(accessibility) Consider checking role before serializing
    // aria-activedescendant, aria-errormessage.
    if (AXObject* active_descendant = ActiveDescendant()) {
      node_data->AddIntAttribute(
          ax::mojom::blink::IntAttribute::kActivedescendantId,
          active_descendant->AXObjectID());
    }
    AddIntListAttributeFromObjects(
        ax::mojom::blink::IntListAttribute::kFlowtoIds,
        FlowtoForSerialization(), node_data, /*include_ignored=*/true);

    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kAriaBrailleLabel,
        AriaAttribute(*element, html_names::kAriaBraillelabelAttr));
    if (role != ax::mojom::blink::Role::kGenericContainer) {
      // ARIA 1.2 prohibits aria-roledescription on the "generic" role.
      TruncateAndAddStringAttribute(
          node_data,
          ax::mojom::blink::StringAttribute::kAriaBrailleRoleDescription,
          AriaAttribute(*element, html_names::kAriaBrailleroledescriptionAttr));
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kRoleDescription,
          AriaAttribute(*element, html_names::kAriaRoledescriptionAttr));
    }
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kKeyShortcuts,
        AriaAttribute(*element, html_names::kAriaKeyshortcutsAttr));

    if (IsAriaAttributeTrue(*element, html_names::kAriaBusyAttr)) {
      node_data->AddBoolAttribute(ax::mojom::blink::BoolAttribute::kBusy, true);
    }

    // Do not send the value attribute for non-atomic text fields in order to
    // improve the performance of the cross-process communication with the
    // browser process, and since it can be easily computed in that process.
    TruncateAndAddStringAttribute(node_data,
                                  ax::mojom::blink::StringAttribute::kValue,
                                  GetValueForControl());
    TruncateAndAddStringAttribute(
        node_data, ax::mojom::blink::StringAttribute::kAriaValueText,
        AriaAttribute(*element, html_names::kAriaValuetextAttr));

    int max_length = 0;
    if (auto* input = DynamicTo<HTMLInputElement>(element)) {
      String type = element->getAttribute(html_names::kTypeAttr);
      if (type.empty()) {
        type = "text";
      }
      TruncateAndAddStringAttribute(
          node_data, ax::mojom::blink::StringAttribute::kInputType, type);
      // Serialize <input name> for use by password managers.
      if (const AtomicString& input_name = input->GetName()) {
        TruncateAndAddStringAttribute(
            node_data, ax::mojom::blink::StringAttribute::kHtmlInputName,
            input_name);
      }
      max_length = input->maxLength();
    } else if (auto* textarea = DynamicTo<HTMLTextAreaElement>(element)) {
      max_length = textarea->maxLength();
    }

    if (IsAtomicTextField()) {
      // Selection offsets are only used for plain text controls, (input of a
      // text field type, and textarea). Rich editable areas, such as
      // contenteditables, use AXTreeData.
      //
      // TODO(nektar): Remove kTextSelStart and kTextSelEnd from the renderer.
      const auto ax_selection = AXSelection::FromCurrentSelection(
          ToTextControl(*element), AXObjectCache());
      int start = ax_selection.Anchor().IsTextPosition()
                      ? ax_selection.Anchor().TextOffset()
                      : ax_selection.Anchor().ChildIndex();
      int end = ax_selection.Focus().IsTextPosition()
                    ? ax_selection.Focus().TextOffset()
                    : ax_selection.Focus().ChildIndex();
      node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kTextSelStart,
                                 start);
      node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kTextSelEnd,
                                 end);
    }

    // Serialize maxlength property.
    // TODO(https://github.com/w3c/aria/issues/1119): consider aria-maxlength.
    if (max_length > 0) {
      node_data->AddIntAttribute(ax::mojom::blink::IntAttribute::kMaxLength,
                                 max_length);
    }
  }

  std::optional<ax::mojom::blink::DetailsFrom> details_from;
  bool has_interest_for = false;
  AXObjectVector details =
      DetailsForSerialization(&details_from, &has_interest_for);
  if (has_interest_for) {
    node_data->AddState(ax::mojom::blink::State::kHasInterestFor);
  }
  AddIntListAttributeFromObjects(
      ax::mojom::blink::IntListAttribute::kDetailsIds, details, node_data,
      /*include_ignored=*/true);
  if (details_from.has_value()) {
    node_data->SetDetailsFrom(*details_from);
  }

  AddIntListAttributeFromObjects(
      ax::mojom::blink::IntListAttribute::kControlsIds,
      ControlsForSerialization(), node_data, /*include_ignored=*/true);

  AXObjectVector actions = ActionsForSerialization();
  AddIntListAttributeFromObjects(
      ax::mojom::blink::IntListAttribute::kActionsIds, actions, node_data,
      /*include_ignored=*/true);

  // Expose kHasActions in two cases:
  //   1. The aria-actions attribute is set on a role that supports it
  //      (Core-AAM PR 1805 #aria-actions:
  //      https://github.com/w3c/aria/pull/1805). The Core-AAM mapping
  //      requires the has-actions object attribute to be exposed
  //      whenever aria-actions is set, even when all referenced targets
  //      fail the Author MUSTs in IsValidAriaActionsTarget and
  //      kActionsIds is therefore empty.
  //   2. `ActionsForSerialization()` populated `kActionsIds` via implicit
  //      actions for a menuitem-like role. That path is gated by
  //      `AccessibilityImplicitActionsEnabled()`, so `kActionsIds` can be
  //      non-empty even when `AriaActionsEnabled()` is off.
  if ((RuntimeEnabledFeatures::AriaActionsEnabled() &&
       RoleSupportsAriaAttribute(role, html_names::kAriaActionsAttr) &&
       element && HasAriaAttribute(*element, html_names::kAriaActionsAttr)) ||
      !actions.empty()) {
    node_data->AddState(ax::mojom::blink::State::kHasActions);
  }

  if (IsScrollableContainer())
    SerializeScrollAttributes(node_data);

  if (element) {
    SerializeElementAttributes(node_data);
  }

  SerializeImageDataAttributes(node_data);
  SerializeTextInsertionDeletionOffsetAttributes(node_data);

  // Serialize datetime attribute on <time>, <ins> and <del>.
  if (const auto* node_object = DynamicTo<AXNodeObject>(this)) {
    if (node_object->native_role_ == ax::mojom::blink::Role::kTime ||
        node_object->native_role_ ==
            ax::mojom::blink::Role::kContentInsertion ||
        node_object->native_role_ == ax::mojom::blink::Role::kContentDeletion) {
      DCHECK_EQ(node_object->native_role_, NativeRoleIgnoringAria());
      if (const AtomicString& datetime =
              element->FastGetAttribute(html_names::kDatetimeAttr)) {
        TruncateAndAddStringAttribute(
            node_data, ax::mojom::blink::StringAttribute::kDateTime, datetime);
      }
    }
  }
}

bool AXObject::IsPlainContent() const {
  if (!ui::IsPlainContentElement(role_)) {
    return false;
  }
  for (const auto& child : ChildrenIncludingIgnored()) {
    if (!child->IsPlainContent()) {
      return false;
    }
  }
  return true;
}

// Shared checks for the details relation from an invoking element to its
// target popover.
AXObject* AXObject::GetPopoverForDetailsRelation(
    const HTMLElement& popover,
    bool exclude_plain_content) const {
  if (ElementTraversal::NextSkippingChildren(*GetElement()) == &popover) {
    // The next element is already the popover.
    return nullptr;
  }

  // Avoid details relation between the popover and one of its descendants.
  if (GetElement()->IsDescendantOrShadowDescendantOf(&popover)) {
    return nullptr;
  }

  // The popover may be absent from the accessibility tree, e.g. when it is
  // display-locked and its subtree has been pruned.
  AXObject* ax_popover = AXObjectCache().Get(&popover);
  if (!ax_popover) {
    return nullptr;
  }

  if (exclude_plain_content && ax_popover->IsPlainContent()) {
    return nullptr;
  }

  return ax_popover;
}

// Popover invoking elements should have details relationships with their
// target popover, when that popover is:
// a) open, and
// b) not the next element in the DOM (depth first search order), and
// c) either not a hint or a rich hint.
AXObject* AXObject::GetPopoverTargetForInvoker() const {
  auto* form_element = DynamicTo<HTMLFormControlElement>(GetElement());
  if (!form_element) {
    return nullptr;
  }
  HTMLElement* popover = form_element->popoverTargetElement().popover;
  if (!popover || !popover->popoverOpen()) {
    return nullptr;
  }

  // Hint popovers that represent plain text content should not establish a
  // details relation - as they are used to derive the text alternative - as if
  // they are a tooltip. See the TextAlternativeFromTooltip function for more on
  // this.
  const bool exclude_plain_content =
      popover->PopoverType() == PopoverValueType::kHint;
  return GetPopoverForDetailsRelation(*popover, exclude_plain_content);
}

// Buttons with the CommandFor attribute should have details relationships with
// their target element, when: a) the element is valid, and the command
// attribute is a valid command b) not the next element in the DOM (depth first
// search order), and c) either not a hint or a rich hint.
AXObject* AXObject::GetCommandForElementForDetailsRelation() const {
  auto* html_element = DynamicTo<HTMLElement>(GetElement());
  if (!html_element) {
    return nullptr;
  }
  auto* command_for = DynamicTo<HTMLElement>(html_element->commandForElement());
  if (!command_for || !command_for->popoverOpen()) {
    return nullptr;
  }

  // A button with commandfor might point to an open popover, but the command
  // might be unrelated - for example `show-modal`. Commands that aren't related
  // to the showing or hiding of popovers should not establish a details
  // relation in these cases.
  CommandEventType action = html_element->GetCommandEventType(
      html_element->command(), html_element->GetExecutionContext());
  if (action != CommandEventType::kTogglePopover &&
      action != CommandEventType::kShowPopover &&
      action != CommandEventType::kHidePopover) {
    return nullptr;
  }

  // Exclude plain-content hint popovers, as in GetPopoverTargetForInvoker().
  const bool exclude_plain_content =
      command_for->PopoverType() == PopoverValueType::kHint;
  return GetPopoverForDetailsRelation(*command_for, exclude_plain_content);
}

// The target of an interest invoker is a rich hint if it is a popover whose
// contents are not plain. A plain hint is used for the name or description of
// the invoker instead. See the TextAlternativeFromTooltip function, and
// https://open-ui.org/components/interest-invokers.explainer/#rich-hints-aka-hovercards-or-other
AXObject* AXObject::GetRichHintTargetPopover() const {
  if (!GetElement()) {
    return nullptr;
  }

  // A <menuitem> that implicitly invokes its submenu is exposed as a menu item
  // with a popup instead, so only an explicit interestfor target is used.
  HTMLElement* popover =
      DynamicTo<HTMLElement>(GetElement()->InterestForElement(
          Element::InterestForType::kExplicitOnly));
  if (!popover || !popover->IsPopover()) {
    return nullptr;
  }

  // The popover may be absent from the accessibility tree, e.g. when it is
  // display-locked and its subtree has been pruned.
  AXObject* ax_popover = AXObjectCache().Get(popover);
  if (!ax_popover || ax_popover->IsPlainContent()) {
    return nullptr;
  }

  return ax_popover;
}

bool AXObject::HasRichHintMinimumRole() const {
  auto* popover = DynamicTo<HTMLElement>(GetElement());
  if (!popover || !popover->IsPopover()) {
    return false;
  }

  // Only a popover with no explicit or implicit role gets a minimum role.
  // These elements have an implicit group role, which can't be distinguished
  // from the group minimum role of a popover by role_ alone.
  if (HasAriaAttribute(html_names::kRoleAttr) || IsFieldset() ||
      IsA<HTMLOptGroupElement>(popover) ||
      popover->HasTagName(html_names::kAddressTag) ||
      popover->HasTagName(html_names::kHgroupTag)) {
    return false;
  }

  AXRelationCache* relation_cache = AXObjectCache().RelationCache();
  if (!relation_cache || !relation_cache->HasInterestInvoker(*popover)) {
    return false;
  }

  return !IsPlainContent();
}

AXObject* AXObject::GetScrollMarkerTarget() const {
  if (!GetElement() || !GetElement()->IsScrollMarkerPseudoElement()) {
    return nullptr;
  }

  // The parent element of a ::scroll-marker pseudo-element is the originating
  // element containing or preceeding the details which is scrolled into view
  // when you interact with the pseudo-element.
  // https://www.w3.org/TR/css-overflow-5/#scroll-navigation
  return AXObjectCache().Get(GetElement()->parentElement());
}

// Try to get an aria-controls for an <input role="combobox">, because it
// helps identify focusable options in the listbox using activedescendant
// detection, even though the focus is on the textbox and not on the listbox
// ancestor.
AXObject* AXObject::GetControlsListboxForTextfieldCombobox() const {
  // Only perform work for textfields.
  if (!ui::IsTextField(RoleValue()))
    return nullptr;

  // Object is ignored for some reason, most likely hidden.
  if (IsIgnored()) {
    return nullptr;
  }

  // Authors used to be told to use aria-owns to point from the textfield to the
  // listbox. However, the aria-owns  on a textfield must be ignored for its
  // normal purpose because a textfield cannot have children. This code allows
  // the textfield's invalid aria-owns to be remapped to aria-controls.
  DCHECK(GetElement());
  const GCedHeapVector<Member<Element>>* owned_elements =
      ElementsFromAttributeOrInternals(GetElement(), html_names::kAriaOwnsAttr);
  AXObject* listbox_candidate = nullptr;
  if (owned_elements && owned_elements->size() > 0) {
    DCHECK(owned_elements->at(0));
    listbox_candidate = AXObjectCache().Get(owned_elements->at(0));
  }

  // Combobox grouping <div role="combobox"><input><div role="listbox"></div>.
  if (!listbox_candidate && RoleValue() == ax::mojom::blink::Role::kTextField &&
      ParentObject()->RoleValue() ==
          ax::mojom::blink::Role::kComboBoxGrouping) {
    listbox_candidate = UnignoredNextSiblingSlow();
  }

  // Heuristic: try the next sibling, but we are very strict about this in
  // order to avoid false positives such as an <input> followed by a
  // <select>.
  if (!listbox_candidate &&
      RoleValue() == ax::mojom::blink::Role::kTextFieldWithComboBox) {
    // Require an aria-activedescendant on the <input>.
    if (!ElementFromAttributeOrInternals(
            GetElement(), html_names::kAriaActivedescendantAttr)) {
      return nullptr;
    }
    listbox_candidate = UnignoredNextSiblingSlow();
    if (!listbox_candidate)
      return nullptr;
    // Require that the next sibling is not a <select>.
    if (IsA<HTMLSelectElement>(listbox_candidate->GetNode()))
      return nullptr;
    // Require an ARIA role on the next sibling.
    if (!ui::IsComboBoxContainer(listbox_candidate->RawAriaRole())) {
      return nullptr;
    }
    // Naming a listbox within a composite combobox widget is not part of a
    // known/used pattern. If it has a name, it's an indicator that it's
    // probably a separate listbox widget.
    if (!listbox_candidate->ComputedName().empty())
      return nullptr;
  }

  if (!listbox_candidate ||
      !ui::IsComboBoxContainer(listbox_candidate->RoleValue())) {
    return nullptr;
  }

  return listbox_candidate;
}

AXObject* AXObject::GetControlsForOverflowNavigation() const {
  if (!GetElement()) {
    return nullptr;
  }
  if (!GetElement()->IsScrollButtonPseudoElement() &&
      !GetElement()->IsScrollMarkerGroupPseudoElement()) {
    return nullptr;
  }

  // The parent element of a ::scroll-button(*) or a ::scroll-marker-group
  // is the originating scrolling container element which is scrolled
  // (i.e. controlled) when you interact with these pseudo-element controls.
  // https://www.w3.org/TR/css-overflow-5/#scroll-navigation
  return AXObjectCache().Get(GetElement()->parentElement());
}

AXObject* AXObject::GetControlsListboxForFilterableSelect() const {
  if (!RuntimeEnabledFeatures::FilterableSelectEnabled()) {
    return nullptr;
  }
  if (const auto* input = DynamicTo<HTMLInputElement>(GetElement())) {
    if (HTMLSelectElement* select = input->FilterTarget()) {
      if (HTMLElement* listbox_element = select->ListBoxForFilter()) {
        if (AXObject* listbox = AXObjectCache().Get(listbox_element)) {
          if (!listbox->IsIgnored()) {
            return listbox;
          }
        }
      }
    }
  }
  return nullptr;
}

const AtomicString& AXObject::GetRoleStringForSerialization(
    ui::AXNodeData* node_data) const {
  // All ARIA roles are exposed in xml-roles.
  if (const AtomicString& role_str = AriaAttribute(html_names::kRoleAttr)) {
    return role_str;
  }

  ax::mojom::blink::Role landmark_role = node_data->role;
  if (landmark_role == ax::mojom::blink::Role::kFooter) {
    // - Treat <footer> as "contentinfo" in xml-roles object attribute.
    landmark_role = ax::mojom::blink::Role::kContentInfo;
  } else if (landmark_role == ax::mojom::blink::Role::kHeader) {
    // - Treat <header> as "banner" in xml-roles object attribute.
    landmark_role = ax::mojom::blink::Role::kBanner;
  } else if (!ui::IsLandmark(node_data->role)) {
    // Landmarks are the only roles exposed in xml-roles, matching Firefox.
    return g_null_atom;
  }
  return AriaRoleName(landmark_role);
}

void AXObject::SerializeMarkerAttributes(ui::AXNodeData* node_data) const {
  // Implemented in subclasses.
}

void AXObject::SerializeImageDataAttributes(ui::AXNodeData* node_data) const {
  if (AXObjectID() != AXObjectCache().image_data_node_id()) {
    return;
  }

  // In general, string attributes should be truncated using
  // TruncateAndAddStringAttribute, but ImageDataUrl contains a data url
  // representing an image, so add it directly using AddStringAttribute.
  node_data->AddStringAttribute(
      ax::mojom::blink::StringAttribute::kImageDataUrl,
      ImageDataUrl(AXObjectCache().max_image_data_size()).Utf8());
}

void AXObject::SerializeTextInsertionDeletionOffsetAttributes(
    ui::AXNodeData* node_data) const {
  if (!IsEditable()) {
    return;
  }

  Vector<TextChangedOperation>* offsets =
      AXObjectCache().GetFromTextOperationInNodeIdMap(AXObjectID());
  if (!offsets) {
    return;
  }

  std::vector<int> start_offsets;
  std::vector<int> end_offsets;
  std::vector<int> start_anchor_ids;
  std::vector<int> end_anchor_ids;
  std::vector<int> operations_ints;

  start_offsets.reserve(offsets->size());
  end_offsets.reserve(offsets->size());
  start_anchor_ids.reserve(offsets->size());
  end_anchor_ids.reserve(offsets->size());
  operations_ints.reserve(offsets->size());

  for (auto operation : *offsets) {
    start_offsets.push_back(operation.start);
    end_offsets.push_back(operation.end);
    start_anchor_ids.push_back(operation.start_anchor_id);
    end_anchor_ids.push_back(operation.end_anchor_id);
    operations_ints.push_back(static_cast<int>(operation.op));
  }

  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationStartOffsets,
      start_offsets);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationEndOffsets,
      end_offsets);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationStartAnchorIds,
      start_anchor_ids);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationEndAnchorIds,
      end_anchor_ids);
  node_data->AddIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperations, operations_ints);
  AXObjectCache().ClearTextOperationInNodeIdMap();
}

void AXObject::SerializeTextChangeTypesAttributes(
    ui::AXNodeData* node_data) const {
  ImeContext* ime_context = AXObjectCache().GetImeContext(this);
  if (!ime_context) {
    return;
  }

  // The IME context was recorded for the element focused at that time, and the
  // page may have changed its role or contenteditable since then. Only text
  // fields may carry the IME attributes.
  if (node_data->IsTextField()) {
    if (ime_context->committed_text_length > 0) {
      node_data->AddIntAttribute(
          ax::mojom::blink::IntAttribute::kCommittedTextLength,
          ime_context->committed_text_length);
    } else if (ime_context->has_composition) {
      node_data->AddBoolAttribute(
          ax::mojom::blink::BoolAttribute::kHasComposition, true);
      if (ime_context->ime_state ==
          mojom::blink::ImeState::kTextSuggestionSelected) {
        node_data->AddBoolAttribute(
            ax::mojom::blink::BoolAttribute::kTextSuggestionSelectedByIME,
            true);
      }
    } else {
      NOTREACHED();
    }
  }
  AXObjectCache().ClearImeContext();
}

bool AXObject::IsAXNodeObject() const {
  return false;
}

bool AXObject::IsAXInlineTextBox() const {
  return false;
}

bool AXObject::IsSlider() const {
  return false;
}

namespace {

ListedElement* RelatedValidationMessageFormControlIfVisible(
    const AXObjectCacheImpl& ax_object_cache) {
  AXObject* focused_object = ax_object_cache.FocusedObject();
  if (!focused_object) {
    return nullptr;
  }

  Element* element = focused_object->GetElement();
  if (!element) {
    return nullptr;
  }

  ListedElement* form_control = ListedElement::From(*element);
  if (!form_control || !form_control->IsValidationMessageVisible()) {
    return nullptr;
  }

  // The method IsValidationMessageVisible() is a superset of
  // IsNotCandidateOrValid(), but has the benefit of not being true until user
  // has tried to submit data. Waiting until the error message is visible
  // before presenting to screen reader is preferable over hearing about the
  // error while the user is still attempting to input data in the first place.
  return form_control;
}

// Returns the ARIA role implied for a focusgroup item, or kUnknown when no
// role should be inferred. This encapsulates the accessibility policy for
// focusgroup item-role inference:
//  * Non-control inferred roles preserve explicit ARIA and richer native
//    semantics.
//  * The owner's role must match the behavior's minimum ARIA role, so items of
//    an owner with a non-implied explicit role are left untouched.
//  * The inferred role is the behavior's item minimum ARIA role, which is
//    kUnknown for behaviors whose items do not map to an ARIA role.
// Callers own the AXObject/cache lookups needed to supply |owner_role|.
ax::mojom::blink::Role InferFocusgroupItemRole(
    const FocusgroupData& owner_data,
    ax::mojom::blink::Role owner_role,
    ax::mojom::blink::Role item_raw_aria_role,
    ax::mojom::blink::Role item_native_role) {
  // Only infer item roles when the owner's role matches the behavior's minimum
  // ARIA role. We don't want to infer roles for focusgroup items within a
  // focusgroup owner that has an explicit role set to something other than the
  // behavior's minimum.
  if (owner_role != focusgroup::FocusgroupMinimumAriaRole(owner_data)) {
    return ax::mojom::blink::Role::kUnknown;
  }

  // Not all focusgroup behaviors map their items to an ARIA role.
  const ax::mojom::blink::Role implied_role =
      focusgroup::FocusgroupItemMinimumAriaRole(owner_data);

  // Non-control roles describe content and must not replace author-supplied or
  // native semantics. Control roles may replace button semantics as described
  // at the call site.
  if (!ui::IsControl(implied_role) &&
      (item_raw_aria_role != ax::mojom::blink::Role::kUnknown ||
       (item_native_role != ax::mojom::blink::Role::kGenericContainer &&
        item_native_role != ax::mojom::blink::Role::kUnknown))) {
    return ax::mojom::blink::Role::kUnknown;
  }

  return implied_role;
}

}  // namespace

ax::mojom::blink::Role AXObject::ComputeFinalRoleForSerialization() const {
  // Focusgroup child implied role inference:
  // Applies only when:
  //  * Parent is a focusgroup owner whose role was implied (parent has no
  //    explicit role attribute and was generic before inference).
  //  * Current element has no explicit ARIA role (aria_role_ still kUnknown).
  //  * Current element's native role is generic container, button, or popup
  //    button (to avoid overriding richer native semantics like <a>, <input>,
  //    etc.). Button and popup button are included because they are the most
  //    common interactive elements used inside focusgroup patterns (e.g. tabs,
  //    menu items, submenu triggers) and authors expect their roles to be
  //    inferred from the focusgroup behavior. Toggle button (kToggleButton,
  //    from aria-pressed) is intentionally excluded: aria-pressed declares
  //    explicit stateful semantics that should not be overridden by implied
  //    role inference.
  //  * The focusgroup owner's behavior maps to a child role (e.g. tablist->tab,
  //    radiogroup->radio, etc.).
  // TODO(crbug.com/40074157): Investigate why we need to check
  // NeedsStyleRecalc. and fix if possible. At this point, all nodes that are
  // not display:none or content-visibility:hidden should have updated style,
  // which means it is safe to call Element::SupportsFocus(),
  // Element::IsKeyboardFocusable(), and Element::IsFocusableStyle() without
  // causing an update.
  Element* element = GetElement();
  if (element && cached_can_set_focus_attribute_ &&
      !element->NeedsStyleRecalc() &&
      RuntimeEnabledFeatures::FocusgroupEnabled(
          element->GetExecutionContext()) &&
      (role_ == ax::mojom::blink::Role::kGenericContainer ||
       role_ == ax::mojom::blink::Role::kUnknown ||
       role_ == ax::mojom::blink::Role::kButton ||
       role_ == ax::mojom::blink::Role::kPopUpButton)) {
    // Avoid calling GetFocusgroupOwnerOfItem here to prevent
    // unnecessary style recalcs, and state-associated CHECKS.
    // Calling IsKeyboardFocusableSlow is safe here because we are passing the
    // update behavior for accessibility.
    bool is_item =
        element->IsKeyboardFocusableSlow(
            Element::UpdateBehavior::kNoneForAccessibility) &&
        !FocusgroupControllerUtils::IsExcludedFromAncestorFocusgroup(element);
    Element* focusgroup_owner =
        is_item ? focusgroup::FindFocusgroupOwner(element) : nullptr;
    if (focusgroup_owner) {
      AXObject* focusgroup_owner_axobj = AXObjectCache().Get(focusgroup_owner);
      if (focusgroup_owner_axobj) {
        // Orchestrate the AX/cache lookups here and delegate the inference
        // policy to InferFocusgroupItemRole().
        const ax::mojom::blink::Role implied_role = InferFocusgroupItemRole(
            focusgroup_owner->GetFocusgroupData(),
            focusgroup_owner_axobj->RoleValue(), RawAriaRole(), role_);
        if (implied_role != ax::mojom::blink::Role::kUnknown) {
          return implied_role;
        }
      }
    }
  }

  // An SVG with no accessible children should be exposed as an image rather
  // than a document. See https://github.com/w3c/svg-aam/issues/12.
  // We do this check here for performance purposes: When
  // AXNodeObject::RoleFromLayoutObjectOrNode is called, that node's
  // accessible children have not been calculated. Rather than force calculation
  // there, wait until we have the full tree.
  if (role_ == ax::mojom::blink::Role::kSvgRoot &&
      IsIncludedInTree() && !UnignoredChildCountSlow()) {
    return ax::mojom::blink::Role::kImage;
  }

  // DPUB ARIA 1.1 deprecated doc-biblioentry and doc-endnote, but it's still
  // possible to create these internal roles / platform mappings with a listitem
  // (native or ARIA) inside of a doc-bibliography or doc-endnotes section.
  if (role_ == ax::mojom::blink::Role::kListItem) {
    AXObject* ancestor = ParentObject();
    if (ancestor && ancestor->RoleValue() == ax::mojom::blink::Role::kList) {
      // Go up to the root, or next list, checking to see if the list item is
      // inside an endnote or bibliography section. If it is, remap the role.
      // The remapping does not occur for list items multiple levels deep.
      while (true) {
        ancestor = ancestor->ParentObject();
        if (!ancestor)
          break;
        ax::mojom::blink::Role ancestor_role = ancestor->RoleValue();
        if (ancestor_role == ax::mojom::blink::Role::kList)
          break;
        if (ancestor_role == ax::mojom::blink::Role::kDocBibliography)
          return ax::mojom::blink::Role::kDocBiblioEntry;
        if (ancestor_role == ax::mojom::blink::Role::kDocEndnotes)
          return ax::mojom::blink::Role::kDocEndnote;
      }
    }
  }

  if (role_ == ax::mojom::blink::Role::kHeader) {
    if (IsDescendantOfLandmarkDisallowedElement()) {
      return ax::mojom::blink::Role::kSectionHeader;
    }
  }

  if (role_ == ax::mojom::blink::Role::kFooter) {
    if (IsDescendantOfLandmarkDisallowedElement()) {
      return ax::mojom::blink::Role::kSectionFooter;
    }
  }

  // An <aside> element should not be considered a landmark region
  // if it is a child of a landmark disallowed element, UNLESS it has
  // an accessible name.
  if (role_ == ax::mojom::blink::Role::kComplementary &&
      RawAriaRole() != ax::mojom::blink::Role::kComplementary) {
    if (IsDescendantOfLandmarkDisallowedElement() &&
        !IsNameFromAuthorAttribute()) {
      return ax::mojom::blink::Role::kGenericContainer;
    }
  }

  // Treat a named <section> as role="region".
  if (role_ == ax::mojom::blink::Role::kSection) {
    return IsNameFromAuthorAttribute()
               ? ax::mojom::blink::Role::kRegion
               : ax::mojom::blink::Role::kSectionWithoutName;
  }

  if (role_ == ax::mojom::blink::Role::kCell) {
    AncestorsIterator ancestor =
        std::ranges::find_if(UnignoredAncestorsBegin(), UnignoredAncestorsEnd(),
                             &AXObject::IsTableLikeRole);
    if (ancestor.current_ &&
        (ancestor.current_->RoleValue() == ax::mojom::blink::Role::kGrid ||
         ancestor.current_->RoleValue() == ax::mojom::blink::Role::kTreeGrid)) {
      return ax::mojom::blink::Role::kGridCell;
    }
  }

  if (RuntimeEnabledFeatures::AccessibilityMinRoleTabbableEnabled()) {
    // Expose focused generic containers as a group.
    // Focused generics also get a repaired name from contents.
    // Therefore, the event generator will also fire role and name change events
    // as they receive focus.
    if (role_ == ax::mojom::blink::Role::kGenericContainer && IsFocused() &&
        !HasAriaAttribute(html_names::kRoleAttr)) {
      return ax::mojom::blink::Role::kGroup;
    }
  }

  // In some cases custom elements are ignored to avoid duplicated semantics,
  // since authors will often copy the ARIA properties into an element within
  // the shadow dom. In these cases the role is also supposed to be "none". We
  // do that here so a complex internal role change does not need to occur when
  // focusability, aria-owns or aria-live change. See also
  // AXNodeObject::ShouldIncludeBasedOnSemantics(). Note: since the node is
  // ignored this does not impact any platform trees, but it does make this case
  // easier to spot in blink dump tree tests
  if (RuntimeEnabledFeatures::AccessibilityCustomElementRoleNoneEnabled()) {
    if (role_ == ax::mojom::blink::Role::kGenericContainer && IsIgnored() &&
        GetElement() && GetElement()->IsCustomElement()) {
      return ax::mojom::blink::Role::kNone;
    }
  }

  // Customizable select elements which have interactive content in their popup
  // get their role changed to dialog. This is computed before serialization
  // because there is a lot of other code which looks at kMenuListPopup which we
  // don't want to adjust for the popup being changed to a dialog.
  if (role_ == ax::mojom::blink::Role::kMenuListPopup) {
    if (auto* parent = ParentObject()) {
      if (auto* select = DynamicTo<HTMLSelectElement>(parent->GetNode())) {
        if (select->IsAppearanceBasePicker() && select->IsInDialogMode()) {
          return ax::mojom::blink::Role::kDialog;
        }
      }
    }
  }

  // A popover that is the rich hint of an interest invoker gets a minimum role
  // of tooltip, instead of the minimum role of group used for other popovers.
  // See
  // https://open-ui.org/components/interest-invokers.explainer/#rich-hints-aka-hovercards-or-other
  if (role_ == ax::mojom::blink::Role::kGroup && HasRichHintMinimumRole()) {
    return ax::mojom::blink::Role::kTooltip;
  }

  // TODO(accessibility): Consider moving the image vs. image map role logic
  // here. Currently it is implemented in AXPlatformNode subclasses and thus
  // not available to the InspectorAccessibilityAgent.
  return role_;
}

ax::mojom::blink::Role AXObject::RoleValue() const {
  return role_;
}

bool AXObject::IsARIATextField() const {
  if (IsAtomicTextField())
    return false;  // Native role supercedes the ARIA one.
  return ui::IsTextField(RawAriaRole());
}

bool AXObject::IsButton() const {
  return ui::IsButton(RoleValue());
}

bool AXObject::ShouldUseComboboxMenuButtonRole() const {
  DCHECK(GetElement());
  if (GetElement()->SupportsFocus(
          Element::UpdateBehavior::kNoneForAccessibility) !=
      FocusableState::kNotFocusable) {
    return true;
  }
  if (IsA<HTMLButtonElement>(GetNode())) {
    return true;
  }
  if (auto* input = DynamicTo<HTMLInputElement>(GetNode())) {
    if (input && input->IsButton()) {
      return true;
    }
  }
  return false;
}

bool AXObject::IsCanvas() const {
  return RoleValue() == ax::mojom::blink::Role::kCanvas;
}

bool AXObject::IsColorWell() const {
  return RoleValue() == ax::mojom::blink::Role::kColorWell;
}

bool AXObject::IsControl() const {
  return ui::IsControl(RoleValue());
}

bool AXObject::IsDefault() const {
  return false;
}

bool AXObject::IsFieldset() const {
  return false;
}

bool AXObject::IsHeading() const {
  return ui::IsHeading(RoleValue());
}

bool AXObject::IsImage() const {
  // Canvas is not currently included so that it is not exposed unless there is
  // a label, fallback content or something to make it accessible. This decision
  // may be revisited at a later date.
  return ui::IsImage(RoleValue()) &&
         RoleValue() != ax::mojom::blink::Role::kCanvas;
}

bool AXObject::IsInputImage() const {
  return false;
}

bool AXObject::IsLink() const {
  return ui::IsLink(RoleValue());
}

bool AXObject::IsCheckable() const {
  switch (RoleValue()) {
    case ax::mojom::blink::Role::kCheckBox:
    case ax::mojom::blink::Role::kMenuItemCheckBox:
    case ax::mojom::blink::Role::kMenuItemRadio:
    case ax::mojom::blink::Role::kRadioButton:
    case ax::mojom::blink::Role::kSwitch:
    case ax::mojom::blink::Role::kToggleButton:
      return true;
    case ax::mojom::blink::Role::kTreeItem:
    case ax::mojom::blink::Role::kListBoxOption:
    case ax::mojom::blink::Role::kMenuListOption:
      return AriaTokenAttribute(html_names::kAriaCheckedAttr) != g_null_atom;
    default:
      return false;
  }
}

ax::mojom::blink::CheckedState AXObject::CheckedState() const {
  const Node* node = GetNode();
  if (!IsCheckable() || !node) {
    return ax::mojom::blink::CheckedState::kNone;
  }

  // First test for native checked state
  if (const auto* input = DynamicTo<HTMLInputElement>(node)) {
    if (!input) {
      return ax::mojom::blink::CheckedState::kNone;
    }

    const auto inputType = input->type();
    // The native checked state is processed exlusively. Aria is ignored because
    // the native checked value takes precedence for input elements with type
    // `checkbox` or `radio` according to the HTML-AAM specification.
    if (inputType == input_type_names::kCheckbox ||
        inputType == input_type_names::kRadio) {
      // Expose native checkbox mixed state as accessibility mixed state (unless
      // the role is switch). However, do not expose native radio mixed state as
      // accessibility mixed state. This would confuse the JAWS screen reader,
      // which reports a mixed radio as both checked and partially checked, but
      // a native mixed native radio button simply means no radio buttons have
      // been checked in the group yet.
      if (IsNativeCheckboxInMixedState(node)) {
        return ax::mojom::blink::CheckedState::kMixed;
      }

      return input->ShouldAppearChecked()
                 ? ax::mojom::blink::CheckedState::kTrue
                 : ax::mojom::blink::CheckedState::kFalse;
    }
  } else if (auto* menu_item =
                 DynamicTo<HTMLMenuItemCheckableElementBase>(node)) {
    return menu_item->ShouldAppearChecked()
               ? ax::mojom::blink::CheckedState::kTrue
               : ax::mojom::blink::CheckedState::kFalse;
  }

  // Try ARIA checked/pressed state
  const ax::mojom::blink::Role role = RoleValue();
  const QualifiedName& prop = role == ax::mojom::blink::Role::kToggleButton
                                  ? html_names::kAriaPressedAttr
                                  : html_names::kAriaCheckedAttr;
  const AtomicString& checked_attribute = AriaTokenAttribute(prop);
  if (checked_attribute) {
    if (EqualIgnoringAsciiCase(checked_attribute, "mixed")) {
      if (role == ax::mojom::blink::Role::kCheckBox ||
          role == ax::mojom::blink::Role::kMenuItemCheckBox ||
          role == ax::mojom::blink::Role::kListBoxOption ||
          role == ax::mojom::blink::Role::kToggleButton ||
          role == ax::mojom::blink::Role::kTreeItem) {
        // Mixed value is supported in these roles: checkbox, menuitemcheckbox,
        // option, togglebutton, and treeitem.
        return ax::mojom::blink::CheckedState::kMixed;
      } else {
        // Mixed value is not supported in these roles: radio, menuitemradio,
        // and switch.
        return ax::mojom::blink::CheckedState::kFalse;
      }
    }

    // Anything other than "false" should be treated as "true".
    return EqualIgnoringAsciiCase(checked_attribute, "false")
               ? ax::mojom::blink::CheckedState::kFalse
               : ax::mojom::blink::CheckedState::kTrue;
  }

  return ax::mojom::blink::CheckedState::kFalse;
}

String AXObject::GetValueForControl() const {
  return String();
}

String AXObject::GetValueForControl(AXObjectSet& visited) const {
  return String();
}

String AXObject::SlowGetValueForControlIncludingContentEditable() const {
  return String();
}

String AXObject::SlowGetValueForControlIncludingContentEditable(
    AXObjectSet& visited) const {
  return String();
}

bool AXObject::IsNativeCheckboxInMixedState(const Node* node) {
  const auto* input = DynamicTo<HTMLInputElement>(node);
  if (!input)
    return false;

  const auto inputType = input->type();
  if (inputType != input_type_names::kCheckbox)
    return false;
  return input->ShouldAppearIndeterminate();
}

bool AXObject::IsNativeSpinButton() const {
  return false;
}

bool AXObject::IsAtomicTextField() const {
  return blink::IsTextControl(GetNode());
}

bool AXObject::IsNonAtomicTextField() const {
  // Consivably, an <input type=text> or a <textarea> might also have the
  // contenteditable attribute applied. In such cases, the <input> or <textarea>
  // tags should supercede.
  if (IsAtomicTextField())
    return false;
  return HasContentEditableAttributeSet() || IsARIATextField();
}

AXObject* AXObject::GetTextFieldAncestor() {
  AXObject* ancestor = this;
  while (ancestor && !ancestor->IsTextField()) {
    ancestor = ancestor->ParentObject();
  }
  return ancestor;
}

bool AXObject::IsPasswordField() const {
  auto* input_element = DynamicTo<HTMLInputElement>(GetNode());
  return input_element &&
         input_element->FormControlType() == FormControlType::kInputPassword;
}

bool AXObject::IsPasswordFieldAndShouldHideValue() const {
  if (!IsPasswordField())
    return false;
  const Settings* settings = GetDocument()->GetSettings();
  return settings && !settings->GetAccessibilityPasswordValuesEnabled();
}

bool AXObject::IsPresentational() const {
  return ui::IsPresentational(RoleValue());
}

bool AXObject::IsTextObject() const {
  // Objects with |ax::mojom::blink::Role::kLineBreak| are HTML <br> elements
  // and are not backed by DOM text nodes. We can't mark them as text objects
  // for that reason.
  switch (RoleValue()) {
    case ax::mojom::blink::Role::kInlineTextBox:
    case ax::mojom::blink::Role::kStaticText:
      return true;
    default:
      return false;
  }
}

bool AXObject::IsRangeValueSupported() const {
  if (RoleValue() == ax::mojom::blink::Role::kSplitter) {
    // According to the ARIA spec, role="separator" acts as a splitter only
    // when focusable, and supports a range only in that case.
    // However, contenteditable makes elements focusable for editing purposes,
    // not as interactive widgets, so we exclude that case.
    return CanSetFocusAttribute() && !IsEditable();
  }
  return ui::IsRangeValueSupported(RoleValue());
}

bool AXObject::IsNativeSlider() const {
  return false;
}

bool AXObject::IsSpinButton() const {
  return RoleValue() == ax::mojom::blink::Role::kSpinButton;
}

bool AXObject::IsTabItem() const {
  return RoleValue() == ax::mojom::blink::Role::kTab;
}

bool AXObject::IsTextField() const {
  if (IsDetached())
    return false;
  return IsAtomicTextField() || HasContentEditableAttributeSet() ||
         ui::IsTextField(RawAriaRole());
}

bool AXObject::IsAutofillAvailable() const {
  return false;
}

bool AXObject::IsClickable() const {
  return ui::IsClickable(RoleValue());
}

AccessibilityExpanded AXObject::IsExpanded() const {
  return kExpandedUndefined;
}

bool AXObject::IsFocused() const {
  return false;
}

bool AXObject::IsHovered() const {
  return false;
}

bool AXObject::IsLineBreakingObject() const {
  // We assume that most images on the Web are inline.
  return !IsImage() && ui::IsStructure(RoleValue()) &&
         !IsA<SVGElement>(GetNode());
}

bool AXObject::IsLinked() const {
  return false;
}

bool AXObject::IsLoaded() const {
  return false;
}

bool AXObject::IsMultiSelectable() const {
  return false;
}

bool AXObject::IsRequired() const {
  return false;
}

AccessibilitySelectedState AXObject::IsSelected() const {
  return kSelectedStateUndefined;
}

bool AXObject::IsSelectedFromFocusSupported() const {
  return false;
}

bool AXObject::IsSelectedFromFocus() const {
  return false;
}

bool AXObject::IsNotUserSelectable() const {
  return false;
}

bool AXObject::IsVisited() const {
  return false;
}

bool AXObject::IsIgnored() const {
  DCHECK(cached_is_ignored_ || !IsDetached())
      << "A detached object should always indicate that it is ignored so that "
         "it won't ever accidentally be included in the tree.";
  return cached_is_ignored_;
}

bool AXObject::IsIgnored() {
  CheckCanAccessCachedValues();
  UpdateCachedAttributeValuesIfNeeded();
#if AX_FAIL_FAST_BUILD()
  if (!cached_is_ignored_ && IsDetached()) {
    NOTREACHED()
        << "A detached node cannot be ignored: " << this
        << "\nThe Detach() method sets cached_is_ignored_ to true, but "
           "something has recomputed it.";
  }
#endif
  return cached_is_ignored_;
}

bool AXObject::IsIgnoredButIncludedInTree() const {
  return cached_is_ignored_but_included_in_tree_;
}

bool AXObject::IsIgnoredButIncludedInTree() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_ignored_but_included_in_tree_;
}

// IsIncludedInTree should be true for all nodes that should be
// included in the tree, even if they are ignored
bool AXObject::CachedIsIncludedInTree() const {
  return !cached_is_ignored_ || cached_is_ignored_but_included_in_tree_;
}

bool AXObject::IsIncludedInTree() const {
  return CachedIsIncludedInTree();
}

bool AXObject::IsIncludedInTree() {
  return !IsIgnored() || IsIgnoredButIncludedInTree();
}

void AXObject::CheckCanAccessCachedValues() const {
  if (!IsDetached() && AXObjectCache().IsFrozen()) {
    // TODO(crbug.com/500793607): Investigate and convert to CHECK.
    DCHECK(!NeedsToUpdateCachedValues())
        << "Stale values: " << this;
  }
}

void AXObject::InvalidateCachedValues(TreeUpdateReason reason) {
  CHECK(AXObjectCache().lifecycle().StateAllowsAXObjectsToBeDirtied())
      << AXObjectCache();
#if DCHECK_IS_ON()
  DCHECK(!is_updating_cached_values_)
      << "Should not invalidate cached values while updating them.";
#endif

  SetCachedValuesNeedUpdate(true, reason);
}

void AXObject::UpdateCachedAttributeValuesIfNeeded(
    bool notify_parent_of_ignored_changes) {
  if (IsDetached()) {
    cached_is_ignored_ = true;
    cached_is_ignored_but_included_in_tree_ = false;
    return;
  }

  if (!NeedsToUpdateCachedValues()) {
    return;
  }

  SetCachedValuesNeedUpdate(false);

  // TODO(almaher): This should never happen and should be updated back to a
  // CHECK once the root cause of the related crashes is better understood.
  if (!AXObjectCache().lifecycle().StateAllowsImmediateTreeUpdates()) {
    std::string parent_chain = "";
#if AX_FAIL_FAST_BUILD()
    parent_chain = "\n* Parent Chain:\n" + ParentChainToStringHelper(this);
#endif
    // TODO(crbug.com/500774800): Investigate and convert to CHECK.
    DCHECK(false)
        << AXObjectCache() << "\n* Object: " << this << parent_chain;
  }

  // Queue children-changed dispatch while this update is on the stack; see
  // ScopedCachedAttributeValuesUpdate.
  AXObjectCacheImpl::ScopedCachedAttributeValuesUpdate
      cached_attribute_values_update_guard(AXObjectCache());

#if DCHECK_IS_ON()  // Required in order to get Lifecycle().ToString()
  DCHECK(!is_computing_role_)
      << "Updating cached values while computing a role is dangerous as it "
         "can lead to code that uses the AXObject before it is ready.";
  DCHECK(!is_updating_cached_values_)
      << "Reentering UpdateCachedAttributeValuesIfNeeded() on same node: "
      << GetNode();

  base::AutoReset<bool> reentrancy_protector(&is_updating_cached_values_, true);

  DCHECK(!GetDocument() || GetDocument()->Lifecycle().GetState() >=
                               DocumentLifecycle::kAfterPerformLayout)
      << "Unclean document at lifecycle "
      << GetDocument()->Lifecycle().ToString();
#endif  // DCHECK_IS_ON()

  // TODO(crbug.com/500774799): Investigate and convert to CHECK.
  DCHECK(!IsMissingParent()) << "Missing parent: " << this;

  const ComputedStyle* style = GetComputedStyle();

  cached_is_hidden_via_style_ = ComputeIsHiddenViaStyle(style);

  // Decisions in what subtree descendants are included (each descendant's
  // cached children_) depends on the ARIA hidden state. When it changes,
  // the entire subtree needs to recompute descendants.
  // In addition, the below computations for is_ignored_but_included_in_tree is
  // dependent on having the correct new cached value.
  bool is_inert = ComputeIsInertViaStyle(style);
  bool is_aria_hidden = ComputeIsAriaHidden();
  bool is_in_menu_list_subtree = ComputeIsInMenuListSubtree();
  bool is_descendant_of_disabled_node = ComputeIsDescendantOfDisabledNode();
  bool is_ignored_as_inside_inactive_scroll_marker_tab =
      ComputeIsIgnoredAsInsideInactiveScrollMarkerTab();
  bool is_changing_inherited_values = false;
  if (cached_is_inert_ != is_inert ||
      cached_is_aria_hidden_ != is_aria_hidden ||
      cached_is_in_menu_list_subtree_ != is_in_menu_list_subtree ||
      cached_is_descendant_of_disabled_node_ !=
          is_descendant_of_disabled_node ||
      cached_is_ignored_as_inside_inactive_scroll_marker_tab_ !=
          is_ignored_as_inside_inactive_scroll_marker_tab) {
    is_changing_inherited_values = true;
    cached_is_inert_ = is_inert;
    cached_is_aria_hidden_ = is_aria_hidden;
    cached_is_in_menu_list_subtree_ = is_in_menu_list_subtree;
    cached_is_descendant_of_disabled_node_ = is_descendant_of_disabled_node;
    cached_is_ignored_as_inside_inactive_scroll_marker_tab_ =
        is_ignored_as_inside_inactive_scroll_marker_tab;
  }

  // Must be after inert computation, because focusability depends on that, but
  // before the included in tree computation, which depends on focusability.
  CHECK(!IsDetached());
  cached_can_set_focus_attribute_ = ComputeCanSetFocusAttribute();
  CHECK(!IsDetached());

  // Must be computed before is_used_for_label_or_description computation.
  bool was_included_in_tree = IsIncludedInTree();
  bool is_ignored = ComputeIsIgnored();
  if (is_ignored != IsIgnored()) {
    // Presence of inline text children depends on ignored state.
    if (ui::CanHaveInlineTextBoxChildren(RoleValue())) {
      is_changing_inherited_values = true;
    }
    cached_is_ignored_ = is_ignored;

    if (IsCanvas()) {
      NotifyCanvasIgnoredStateChanged(is_ignored);
    }
  }

  // This depends on cached_is_ignored_ and cached_can_set_focus_attribute_.
  bool is_used_for_label_or_description = ComputeIsUsedForLabelOrDescription();
  if (is_used_for_label_or_description !=
      cached_is_used_for_label_or_description_) {
    is_changing_inherited_values = true;
    cached_is_used_for_label_or_description_ = is_used_for_label_or_description;
  }

  // This depends on cached_is_used_for_label_or_description_.
  bool is_ignored_but_included_in_tree =
      is_ignored && ComputeIsIgnoredButIncludedInTree();
  bool is_included_in_tree = !is_ignored || is_ignored_but_included_in_tree;
#if DCHECK_IS_ON()
  if (!is_included_in_tree && GetNode()) {
    Node* dom_parent = NodeTraversal::Parent(*GetNode());
    DCHECK(dom_parent)
        << "A node with no DOM parent must be included in the tree, so that it "
           "can be found while traversing descendants.";
    Node* flat_tree_parent = LayoutTreeBuilderTraversal::Parent(*GetNode());
    DCHECK_EQ(dom_parent, flat_tree_parent)
        << "\nA node with a different flat tree parent must be included in the "
           "tree, so that it can be found while traversing descendants.";
  }
#endif
  bool included_in_tree_changed = is_included_in_tree != was_included_in_tree;
  bool notify_included_in_tree_changed = false;
  if (included_in_tree_changed) {
    // If the inclusion bit is changing, we need to repair the
    // has_dirty_descendants, because it is only set on included nodes.
    if (is_included_in_tree) {
      // This is being inserted in the hierarchy as an included node: if the
      // parent has dirty descendants copy that bit to this as well, so as not
      // to interrupt the chain of descendant updates.
      if (AXObjectCache().EntireDocumentIsDirty()) {
        has_dirty_descendants_ = true;
      } else if (AXObject* included_parent = ParentObjectIncludedInTree()) {
        if (included_parent->HasDirtyDescendants()) {
          has_dirty_descendants_ = true;
        }
      }
    } else {
      // The has dirty descendant bits will only be cleared on included
      // nodes, so it should not be set on nodes that becomes unincluded.
      has_dirty_descendants_ = false;
    }
    // If the child's "included in tree" state changes, we will be notifying the
    // parent to recompute its children.
    // Exceptions:
    // - Caller passes in |notify_parent_of_ignored_changes = false| -- this
    //   occurs when this is a new child, or when a parent is in the middle of
    //   adding this child, and doing this would be redundant.
    // - Inline text boxes: their "included in tree" state is entirely dependent
    //   on their static text parent.
    if (notify_parent_of_ignored_changes) {
      notify_included_in_tree_changed = true;
    }
  }

  // If the child's "included in tree" state changes, we will be notifying the
  // parent to recompute it's children.
  // Exceptions:
  // - Caller passes in |notify_parent_of_ignored_changes = false| -- this
  //   occurs when this is a new child, or when a parent is in the middle of
  //   adding this child, and doing this would be redundant.
  // - Inline text boxes: their "included in tree" state is entirely dependent
  //   on their static text parent.
  // This must be called before cached_is_ignored_* are updated, otherwise a
  // performance optimization depending on IsIncludedInTree()
  // may misfire.
  if (RoleValue() != ax::mojom::blink::Role::kInlineTextBox) {
    if (notify_included_in_tree_changed) {
      if (AXObject* parent = ParentObject()) {
        SANITIZER_CHECK(!AXObjectCache().IsFrozen())
            << "Objects cannot change their inclusion state during "
               "serialization:\n"
            << "* Object: " << this << "\n* Ignored will become " << is_ignored
            << "\n* Included in tree will become "
            << (!is_ignored || is_ignored_but_included_in_tree)
            << "\n* Parent: " << parent;
        // Defers a ChildrenChanged() on the first included ancestor.
        // Must defer it, otherwise it can cause reentry into
        // UpdateCachedAttributeValuesIfNeeded() on |this|.
        // ParentObjectUnignored()->SetNeedsToUpdateChildren();
        AXObjectCache().ChildrenChangedOnAncestorOf(this);
      }
    } else if (included_in_tree_changed && AXObjectCache().IsUpdatingTree()) {
      // In some cases changes to inherited properties can cause an object
      // inclusion change in the tree updating phase, where it's too late to use
      // the usual dirty object mechanisms, but we can still queue the dirty
      // object for the serializer. The dirty object is the parent.
      // TODO(accessibility) Do we need to de-dupe these?
      AXObject* unignored_parent = ParentObjectUnignored();
      CHECK(unignored_parent);
      AXObjectCache().AddDirtyObjectToSerializationQueue(unignored_parent);
    }
  }

  cached_is_ignored_ = is_ignored;
  cached_is_ignored_but_included_in_tree_ = is_ignored_but_included_in_tree;

  // Compute live region root, which can be from any ARIA live value, including
  // "off", or from an automatic ARIA live value, e.g. from role="status".
  AXObject* previous_live_region_root = cached_live_region_root_;
  if (RoleValue() == ax::mojom::blink::Role::kInlineTextBox) {
    // Inline text boxes do not need live region properties.
    cached_live_region_root_ = nullptr;
  } else if (IsA<Document>(GetNode())) {
    // The document root is never a live region root.
    cached_live_region_root_ = nullptr;
  } else {
    // TODO(crbug.com/500774799): Investigate and convert to CHECK.
    DCHECK(!IsMissingParent()) << this;
    // Is a live region root if this or an ancestor is a live region.
    if (IsLiveRegionRoot()) {
      cached_live_region_root_ = this;
    } else {
      // TODO(accessibility) Remove null parent check after above missing parent
      // check stops occurring.
      cached_live_region_root_ = parent_ ? parent_->LiveRegionRoot() : nullptr;
    }
  }
  if (cached_live_region_root_ != previous_live_region_root) {
    is_changing_inherited_values = true;
  }

  if (GetLayoutObject() && GetLayoutObject()->IsText()) {
    cached_local_bounding_box_ =
        GetLayoutObject()->LocalBoundingBoxRectForAccessibility();
    is_cached_local_bounding_box_valid_ = true;
  }

  if (is_changing_inherited_values) {
    // Update children if not already dirty.
    OnInheritedCachedValuesChanged();
  }

#if AX_FAIL_FAST_BUILD()
  CHECK(!NeedsToUpdateCachedValues())
      << "While recomputing cached values, they were invalidated again.";
  if (included_in_tree_changed) {
    AXObjectCache().UpdateIncludedNodeCount(this);
  }
#endif
}

void AXObject::NotifyCanvasIgnoredStateChanged(bool is_ignored) {
  if (auto* canvas = DynamicTo<HTMLCanvasElement>(GetNode())) {
    // PostTask to avoid modifying DOM/Style during the AX lifecycle phase
    canvas->GetDocument()
        .GetTaskRunner(TaskType::kInternalDefault)
        ->PostTask(FROM_HERE,
                   BindOnce(&HTMLCanvasElement::OnAxObjectIgnoredStateChanged,
                            WrapWeakPersistent(canvas), is_ignored));
  }
}

void AXObject::OnInheritedCachedValuesChanged() {
  // When a cached value that can inherit its value changes, it means that
  // all descendants need to recompute its value. We do this by ensuring
  // that FinalizeTree() will visit all descendants and recompute
  // cached values.
  if (!CanHaveChildren()) {
    return;  // Nothing to do.
  }

  // This flag is checked and cleared when children are added.
  child_cached_values_need_update_ = true;

  if (children_dirty_) {
    return;
  }

  if (AXObjectCache().IsUpdatingTree()) {
    // When already in the middle of updating the tree, we know we are building
    // from the top down, and that its ok to mark things below (descendants) as
    // dirty and alter/rebuild them, but at this point we must not alter
    // ancestors. Mark the current children and their cached values dirty, and
    // set a flag so that
    children_dirty_ = true;
    if (AXObject* parent = ParentObjectIncludedInTree()) {
      // Make sure the loop in FinalizeTree() recursively will continue
      // and rebuild children whenever cached values of children have changed.
      // The loop continues if |has_dirty_descendants_| is set on the parent
      // that added this child.
      parent->SetHasDirtyDescendants(true);
    }
  } else {
    // Ensure that all children of this node will be updated during the next
    // tree update in AXObjectCacheImpl::FinalizeTree().
    SetNeedsToUpdateChildren();
    if (!IsIncludedInTree()) {
      // Make sure that, starting at an included node, children will
      // recursively be updated until we reach |this|.
      AXObjectCache().ChildrenChangedOnAncestorOf(this);
    }
  }
}

bool AXObject::ComputeIsIgnored(
    IgnoredReasons* ignored_reasons) const {
  if (is_validation_message_) {
    return false;
  }
  return ShouldIgnoreForHiddenOrInert(ignored_reasons);
}

bool AXObject::ShouldIgnoreForHiddenOrInert(
    IgnoredReasons* ignored_reasons) const {
  // TODO(crbug.com/500793607): Investigate and convert to CHECK.
  DCHECK(!cached_values_need_update_)
      << "Tried to compute ignored value without up-to-date hidden/inert "
         "values on "
      << this;

  // All nodes must have an unignored parent within their tree under
  // the root node of the web area, so force that node to always be unignored.
  if (IsA<Document>(GetNode())) {
    return false;
  }

  if (cached_is_aria_hidden_) {
    if (ignored_reasons) {
      ComputeIsAriaHidden(ignored_reasons);
    }
    return true;
  }

  if (cached_is_inert_) {
    if (ignored_reasons) {
      ComputeIsInert(ignored_reasons);
    }
    return true;
  }

  if (cached_is_hidden_via_style_) {
    if (ignored_reasons) {
      ignored_reasons->push_back(
          IgnoredReason(GetLayoutObject() ? kAXNotVisible : kAXNotRendered));
    }
    return true;
  }

  // Hide nodes that are whitespace or are occluded by CSS alt text.
  if (!GetLayoutObject() && GetNode() && !IsA<HTMLAreaElement>(GetNode()) &&
      !DisplayLockUtilities::IsDisplayLockedPreventingPaint(GetNode()) &&
      (!GetElement() || !GetElement()->HasDisplayContentsStyle()) &&
      !IsA<HTMLOptionElement>(GetNode())) {
    if (ignored_reasons) {
      ignored_reasons->push_back(IgnoredReason(kAXNotRendered));
    }
    return true;
  }

  return false;
}

// Note: do not rely on the value of this inside of display:none.
// In practice, it does not matter because nodes in display:none subtrees are
// marked ignored either way.
bool AXObject::IsInert() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_inert_;
}

bool AXObject::ComputeIsInertViaStyle(const ComputedStyle* style,
                                      IgnoredReasons* ignored_reasons) const {
  if (IsAXInlineTextBox()) {
    return ParentObject()->IsInert()
               ? ParentObject()->ComputeIsInertViaStyle(style, ignored_reasons)
               : false;
  }
  // TODO(szager): This method is n^2 -- it recurses into itself via
  // ComputeIsInert().
  if (style) {
    if (style->IsInert()) {
      if (ignored_reasons) {
        if (style->IsHTMLInert()) {
          // HTML inertness is either forced by a modal dialog or a fullscreen
          // element (see ApplyInertness in style_resolver.cc).
          Document& document = GetNode()->GetDocument();
          if (HTMLDialogElement* dialog = document.ActiveModalDialog()) {
            if (AXObject* dialog_object = AXObjectCache().Get(dialog)) {
              ignored_reasons->push_back(
                  IgnoredReason(kAXActiveModalDialog, dialog_object));
              return true;
            }
          } else if (Element* fullscreen =
                         Fullscreen::FullscreenElementFrom(document)) {
            if (AXObject* fullscreen_object = AXObjectCache().Get(fullscreen)) {
              ignored_reasons->push_back(
                  IgnoredReason(kAXActiveFullscreenElement, fullscreen_object));
              return true;
            }
          }
        }
        // Inertness set by interactivity:inert
        ignored_reasons->push_back(IgnoredReason(kAXInertStyle));
        return true;
      }
      return true;
    } else if (IsBlockedByAriaModalDialog(ignored_reasons)) {
      if (ignored_reasons)
        ignored_reasons->push_back(IgnoredReason(kAXAriaModalDialog));
      return true;
    } else if (const LocalFrame* frame = GetNode()->GetDocument().GetFrame()) {
      // Inert frames don't expose the inertness to the style of their contents,
      // but accessibility should consider them inert anyways.
      if (frame->IsInert()) {
        if (ignored_reasons)
          ignored_reasons->push_back(IgnoredReason(kAXInertSubtree));
        return true;
      }
    }
    return false;
  }

  // Either GetNode() is null, or it's locked by content-visibility, or we
  // failed to obtain a ComputedStyle. Make a guess iterating the ancestors.
  if (IsBlockedByAriaModalDialog(ignored_reasons)) {
    if (ignored_reasons)
      ignored_reasons->push_back(IgnoredReason(kAXAriaModalDialog));
    return true;
  }
  if (GetNode()) {
    if (const LocalFrame* frame = GetNode()->GetDocument().GetFrame()) {
      // Inert frames don't expose the inertness to the style of their contents,
      // but accessibility should consider them inert anyways.
      if (frame->IsInert()) {
        if (ignored_reasons)
          ignored_reasons->push_back(IgnoredReason(kAXInertSubtree));
        return true;
      }
    }
  }

  AXObject* parent = ParentObject();
  if (parent && parent->IsInert()) {
    if (ignored_reasons)
      parent->ComputeIsInert(ignored_reasons);
    return true;
  }

  return false;
}

bool AXObject::ComputeIsInert(IgnoredReasons* ignored_reasons) const {
  return ComputeIsInertViaStyle(GetComputedStyle(), ignored_reasons);
}

bool AXObject::IsAriaHiddenRoot() const {
  const Element* element = GetElement();
  // aria-hidden:true works a bit like display:none.
  // * aria-hidden=true affects entire subtree.
  // * aria-hidden=false is a noop.
  if (!element || !IsAriaAttributeTrue(*element, html_names::kAriaHiddenAttr) ||
      AXObjectCache().HasBadAriaHidden(*this)) {
    return false;
  }

  // The aria-hidden attribute is not valid for the main html and body elements:
  // See more at https://github.com/w3c/aria/pull/1880.
  // Also ignored for <option> because it would unnecessarily complicate the
  // logic in the case where the option is selected, and aria-hidden does not
  // prevent selection of the option (it cannot because ARIA does not affect
  // behavior outside of assistive tech driven by a11y API).
  if (IsA<HTMLBodyElement>(element) ||
      element == GetDocument()->documentElement() ||
      IsA<HTMLOptionElement>(element)) {
    AXObjectCache().DiscardBadAriaHiddenBecauseOfElement(*this);
    return false;
  }

  return true;
}

bool AXObject::IsAriaHidden() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_aria_hidden_;
}

bool AXObject::ComputeIsAriaHidden(IgnoredReasons* ignored_reasons) const {
  // The root node of a document or popup document cannot be aria-hidden:
  // - The root node of the main document cannot be hidden because there
  // is no element to place aria-hidden markup on.
  // - The root node of the popup document cannot be aria-hidden because it
  // seems like a bad idea to not allow access to it if it's actually there and
  // visible.
  if (IsA<Document>(GetNode())) {
    return false;
  }

  if (IsAriaHiddenRoot()) {
    if (ignored_reasons)
      ignored_reasons->push_back(IgnoredReason(kAXAriaHiddenElement));
    return true;
  }

  if (AXObject* parent = ParentObject()) {
    if (parent->IsAriaHidden()) {
      if (ignored_reasons) {
        ignored_reasons->push_back(
            IgnoredReason(kAXAriaHiddenSubtree, AriaHiddenRoot()));
      }
      return true;
    }
  }

  return false;
}

bool AXObject::IsModal() const {
  if (RoleValue() != ax::mojom::blink::Role::kDialog &&
      RoleValue() != ax::mojom::blink::Role::kAlertDialog)
    return false;

  bool modal = false;
  if (AriaBooleanAttribute(html_names::kAriaModalAttr, &modal)) {
    return modal;
  }

  if (GetNode() && IsA<HTMLDialogElement>(*GetNode()))
    return To<Element>(GetNode())->IsInTopLayer();

  return false;
}

bool AXObject::IsBlockedByAriaModalDialog(
    IgnoredReasons* ignored_reasons) const {
  if (IsDetached()) {
    return false;
  }

  Element* active_aria_modal_dialog =
      AXObjectCache().GetActiveAriaModalDialog();

  // On platforms that don't require manual pruning of the accessibility tree,
  // the active aria modal dialog should never be set, so has no effect.
  if (!active_aria_modal_dialog) {
    return false;
  }

  AXObject* dialog_object = AXObjectCache().Get(active_aria_modal_dialog);
  for (const AXObject* ancestor = this; ancestor;
       ancestor = ancestor->ParentObject()) {
    if (ancestor == dialog_object) {
      return false;
    }
  }

  if (ignored_reasons) {
    ignored_reasons->push_back(
        IgnoredReason(kAXAriaModalDialog, dialog_object));
  }
  return true;
}

Document* AXObject::GetDocument() const {
  CHECK(is_validation_message_);
  return &AXObjectCache().GetDocument();
}

ax::mojom::blink::Role AXObject::NativeRoleIgnoringAria() const {
  CHECK(is_validation_message_);
  return ax::mojom::blink::Role::kAlert;
}

void AXObject::AddChildren() {
  CHECK(is_validation_message_);
}

String AXObject::TextAlternative(bool recursive,
                                 const AXObject* aria_label_or_description_root,
                                 AXObjectSet& visited,
                                 ax::mojom::blink::NameFrom& name_from,
                                 AXRelatedObjectVector* related_objects,
                                 NameSources* name_sources,
                                 const AXObject* name_root) const {
  if (!is_validation_message_) {
    return String();
  }
  // If nameSources is non-null, relatedObjects is used in filling it in, so it
  // must be non-null as well.
  if (name_sources) {
    DCHECK(related_objects);
  }

  ListedElement* form_control_element =
      RelatedValidationMessageFormControlIfVisible(AXObjectCache());
  if (!form_control_element) {
    return String();
  }

  StringBuilder message;
  message.Append(form_control_element->validationMessage());
  if (const String sub_message = form_control_element->ValidationSubMessage()) {
    message.Append(' ');
    message.Append(sub_message);
  }

  String message_string = message.ReleaseString();
  if (name_sources) {
    name_sources->push_back(NameSource(true));
    name_sources->back().type = ax::mojom::blink::NameFrom::kContents;
    name_sources->back().text = message_string;
  }

  return message_string;
}

bool AXObject::IsVisible() const {
  if (is_validation_message_) {
    bool is_visible =
        RelatedValidationMessageFormControlIfVisible(AXObjectCache());
    DCHECK(!is_visible || ParentObject() == AXObjectCache().Root())
        << "A visible validation message's parent must be the root object'.";
    return is_visible;
  }
  // TODO(accessibility) Consider exposing inert objects as visible, since they
  // are visible. It should be fine, since the objexcts are ignored.
  return !IsDetached() && !IsAriaHidden() && !IsInert() && !IsHiddenViaStyle();
}

const AXObject* AXObject::AriaHiddenRoot() const {
  return IsAriaHidden() ? FindAncestorWithAriaHidden(this) : nullptr;
}

bool AXObject::IsDescendantOfDisabledNode() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_descendant_of_disabled_node_;
}

bool AXObject::ComputeIsDescendantOfDisabledNode() {
  Node* node = GetNode();
  if (IsA<Document>(node)) {
    return false;
  }

  if (const Element* element = DynamicTo<Element>(node)) {
    bool disabled = false;
    if (AriaBooleanAttribute(*element, html_names::kAriaDisabledAttr,
                             &disabled)) {
      return disabled;
    }
  }

  if (AXObject* parent = ParentObject()) {
    // Native rangegroup disabledness is resolved per control, including legend
    // exceptions. Its aggregate state must not disable unrelated descendants.
    // The inherited state still carries explicit and ancestor aria-disabled.
    return parent->IsDescendantOfDisabledNode() ||
           (!IsA<HTMLRangeGroupElement>(parent->GetNode()) &&
            parent->IsDisabled());
  }

  return false;
}

bool AXObject::IsExcludedByFormControlsFilter() const {
  AXObjectCacheImpl& cache = AXObjectCache();
  const ui::AXMode& mode = cache.GetAXMode();

  bool filter_to_form_controls =
      mode.HasFilterFlags(ui::AXMode::kFormsAndLabelsOnly);

  if (!filter_to_form_controls) {
    return false;
  }

  // Nodes at which another tree has been stitched should always remain in the
  // tree so that browser code can traverse through them to the child tree.
  if (AXObjectCache().GetAXObjectChildAXTreeID(AXObjectID())) {
    return false;
  }

  // Filter out elements hidden via style.
  if (IsHiddenViaStyle()) {
    return true;
  }

  // Keep control elements.
  if (IsControl()) {
    return false;
  }

  // Keep any relevant contextual labels on form controls.
  // TODO (aldietz): this check could have further nuance to filter out
  // irrelevant text. Potential future adjustments include: Trim out text nodes
  // with length > 40 (or some threshold), as these are likely to be prose. Trim
  // out text nodes that would end up as siblings of other text in the reduced
  // tree.
  if (RoleValue() == ax::mojom::blink::Role::kStaticText) {
    return false;
  }

  // Keep generic container shadow DOM nodes inside text controls like input
  // elements.
  if (RoleValue() == ax::mojom::blink::Role::kGenericContainer &&
      EnclosingTextControl(GetNode())) {
    return false;
  }

  // Keep focusable elements to avoid breaking focus events.
  if (CanSetFocusAttribute()) {
    return false;
  }

  // Keep elements with rich text editing.
  // This is an O(1) check that will return true for matching elements and
  // avoid the O(n) IsEditable() check below.
  // It is unlikely that password managers will need elements within
  // the content editable, but if we do then consider adding a check
  // for IsEditable(). IsEditable() is O(n) where n is the number of
  // ancestors so it should only be added if necessary.
  // We may also consider caching IsEditable value so that the
  // HasContentEditableAttributeSet call can potentially be folded into a single
  // IsEditable call. See crbug/1420757.
  if (HasContentEditableAttributeSet()) {
    return false;
  }

  return true;
}

#if BUILDFLAG(IS_ANDROID)
void AXObject::AnnotateXrHitTestOrder(const Document& document,
                                      const HashMap<DOMNodeId, int>& order_map,
                                      int inherited_paint_order) {
  CHECK(blink::features::IsXrDevice());
  if (IsDetached() || GetDocument() != &document) {
    return;
  }

  // If we don't find a paint order for this node, use the paint order
  // inherited from its nearest ancestor.
  paint_order_ = inherited_paint_order;
  Node* node = GetNode();
  if (node) {
    DOMNodeId dom_node_id = node->GetDomNodeId();
    if (dom_node_id != kInvalidDOMNodeId) {
      auto it = order_map.find(dom_node_id);
      if (it != order_map.end()) {
        paint_order_ = it->value;
      }
    }
  }

  for (auto& child : CachedChildrenIncludingIgnored()) {
    child->AnnotateXrHitTestOrder(document, order_map, paint_order_);
  }
}
#endif

bool AXObject::ComputeIsIgnoredButIncludedInTree() {
  CHECK(!IsDetached());

  // Nothing inside an inactive scroll marker's tab is included in the tree.
  if (InsideInactiveScrollMarkerTab()) {
    return false;
  }

  // If an inline text box is ignored, it is never included in the tree.
  if (IsAXInlineTextBox()) {
    return false;
  }

  Node* node = GetNode();
  Element* element = DynamicTo<Element>(node);

  if (AXObjectCache().IsAriaOwned(this, /*checks=*/DCHECK_IS_ON()) ||
      HasARIAOwns(element)) {
    // Always include an aria-owned object. It must be a child of the
    // element with aria-owns.
    return true;
  }

  if (!node) {
    if (GetLayoutObject()) {
      // All AXObjects created for anonymous layout objects are included.
      // See IsLayoutObjectRelevantForAccessibility() in
      // ax_object_cache_impl.cc.
      // - Visible content, such as text, images and quotes (can't have
      // children).
      // - Any containers inside of pseudo-elements.
      DCHECK(GetLayoutObject()->IsAnonymous())
          << "Object has layout object but no node and is not anonymous: "
          << GetLayoutObject();
    } else {
      NOTREACHED();
    }
    // By including all of these objects in the tree, it is ensured that
    // ClearChildren() will be able to find these children and detach them
    // from their parent.
    return true;
  }

  // Labels are sometimes marked ignored, to prevent duplication when the AT
  // reads the label and the control it labels (see
  // AXNodeObject::IsRedundantLabel), but we will need them to calculate the
  // name of the control.
  if (IsA<HTMLLabelElement>(node)) {
    return true;
  }

  Node* dom_parent = NodeTraversal::Parent(*node);
  if (!dom_parent) {
    // No DOM parent, so will not be able to reach this node when cleaning uo
    // subtrees.
    return true;
  }

  if (dom_parent != LayoutTreeBuilderTraversal::Parent(*node)) {
    // If the flat tree parent from LayoutTreeBuilderTraversal is different than
    // the DOM parent, we must include this object in the tree so that we can
    // find it using cached children_. Otherwise, the object could be missed --
    // LayoutTreeBuilderTraversal and its cousin FlatTreeTraversal cannot
    // always be safely used, e.g. when slot assignments are pending.
    return true;
  }

  // Include children of <label> elements, for accname calculation purposes.
  // <span>s are ignored because they are considered uninteresting. Do not add
  // them back inside labels.
  if (IsA<HTMLLabelElement>(dom_parent) && !IsA<HTMLSpanElement>(node)) {
    return true;
  }

  // Always include the children of a map.
  if (IsA<HTMLMapElement>(dom_parent)) {
    return true;
  }

  // Necessary to calculate the accessible description of a ruby node.
  if (dom_parent->HasTagName(html_names::kRtTag)) {
    return true;
  }

  // We need to keep the <select>'s author provided <button> in the tree despite
  // being ignored in order to use it to calculate a value for the <select>
  if (IsInMenuListSubtree() && IsInert()) {
    for (auto* ancestor = this;
         ancestor &&
         ancestor->RoleValue() != ax::mojom::blink::Role::kMenuListPopup;
         ancestor = ancestor->ParentObject()) {
      if (HTMLSelectElement::IsSlottedButton(ancestor->GetNode())) {
        return true;
      }
    }
  }

  if (const Element* owner = node->OwnerShadowHost()) {
    // The ignored state of media controls can change without a layout update.
    // Keep them in the tree at all times so that the serializer isn't
    // accidentally working with unincluded nodes, which is not allowed.
    if (IsA<HTMLMediaElement>(owner)) {
      return true;
    }

    // Do not include ignored descendants of an <input type="search"> or
    // <input type="number"> because they interfere with AXPosition code that
    // assumes a plain input field structure. Specifically, due to the ignored
    // node at the end of textfield, end of editable text position will get
    // adjusted to past text field or caret moved events will not be emitted for
    // the final offset because the associated tree position. In some cases
    // platform accessibility code will instead incorrectly emit a caret moved
    // event for the AXPosition which follows the input.
    if (auto* input = DynamicTo<HTMLInputElement>(owner);
        input && (input->FormControlType() == FormControlType::kInputSearch ||
                  input->FormControlType() == FormControlType::kInputNumber)) {
      return false;
    }
  }

  // Include all pseudo-element content. Any anonymous subtree is included
  // from above, in the condition where there is no node.
  if (element && element->IsPseudoElement()) {
    return true;
  }

  // Include all parents of ::before/::after/::marker/::scroll-marker-group
  // pseudo-elements to help ClearChildren() find all children, and assist
  // naming computation. It is unnecessary to include a rule for other types of
  // pseudo-elements: Specifically, ::first-letter/::backdrop are not visited by
  // LayoutTreeBuilderTraversal, and cannot be in the tree, therefore do not add
  // a special rule to include their parents.
  if (element && element->HasAXIncludedPseudos()) {
    return true;
  }

  if (IsUsedForLabelOrDescription()) {
    // We identify nodes in display none subtrees, or nodes that are display
    // locked, because they lack a layout object.
    if (!GetLayoutObject()) {
      // Datalists and options inside them will never a layout object. They
      // match the condition above, but we don't need them for accessible
      // naming nor have any other use in the accessibility tree, so we exclude
      // them specifically. What's more, including them breaks the browser test
      // SelectToSpeakKeystrokeSelectionTest.textFieldWithComboBoxSimple.
      // Selection and position code takes into account ignored nodes, and it
      // looks like including ignored nodes for datalists and options is totally
      // unexpected, making selections misbehave.
      if (!IsA<HTMLDataListElement>(node) && !IsA<HTMLOptionElement>(node)) {
        return true;
      }
    } else {  // GetLayoutObject() != nullptr.
      // We identify hidden or collapsed nodes by their associated style values.
      if (IsHiddenViaStyle()) {
        return true;
      }

      // Allow the browser side ax tree to access "aria-hidden" nodes.
      // This is useful for APIs that return the node referenced by
      // aria-labeledby and aria-describedby.
      // Exception: iframes. Do not expose aria-hidden iframes, where
      // there is no possibility for the content within to know it's
      // aria-hidden, and therefore the entire iframe must be hidden from the
      // outer document.
      if (IsAriaHidden()) {
        return !IsEmbeddingElement();
      }
    }
  }

  if (IsExcludedByFormControlsFilter()) {
    return false;
  }

  if (!element)
    return false;

  // Include the <html> element in the accessibility tree, which will be
  // "ignored".
  if (IsA<HTMLHtmlElement>(element))
    return true;

  // Keep the internal accessibility tree consistent for videos which lack
  // a player and also inner text.
  if (RoleValue() == ax::mojom::blink::Role::kVideo ||
      RoleValue() == ax::mojom::blink::Role::kAudio) {
    return true;
  }

  // Expose menus even if hidden, enabling event generation as they open.
  if (RoleValue() == ax::mojom::blink::Role::kMenu) {
    return true;
  }

  // Always pass through Line Breaking objects, this is necessary to
  // detect paragraph edges, which are defined as hard-line breaks.
  if (IsVisible() && IsLineBreakingObject()) {
    return true;
  }

  // Ruby annotations (i.e. <rt> elements) need to be included because they are
  // used for calculating an accessible description for the ruby. We explicitly
  // exclude from the tree any <rp> elements, even though they also have the
  // kRubyAnnotation role, because such elements provide fallback content for
  // browsers that do not support ruby. Hence, their contents should not be
  // included in the accessible description, unless another condition in this
  // method decides to keep them in the tree for some reason.
  if (element->HasTagName(html_names::kRtTag)) {
    return true;
  }

  // Keep table-related elements in the tree, because it's too easy for them
  // to in and out of being ignored based on their ancestry, as their role
  // can depend on several levels up in the hierarchy.
  if (IsA<HTMLTableElement>(element) ||
      element->HasTagName(html_names::kTbodyTag) ||
      IsA<HTMLTableRowElement>(element) || IsA<HTMLTableCellElement>(element)) {
    return true;
  }

  // Preserve nodes with language attributes.
  if (HasAriaAttribute(*element, html_names::kLangAttr)) {
    return true;
  }

  return false;
}

const AXObject* AXObject::GetAtomicTextFieldAncestor(
    int max_levels_to_check) const {
  if (IsAtomicTextField())
    return this;

  if (max_levels_to_check == 0)
    return nullptr;

  if (AXObject* parent = ParentObject())
    return parent->GetAtomicTextFieldAncestor(max_levels_to_check - 1);

  return nullptr;
}

const AXObject* AXObject::DatetimeAncestor() const {
  ShadowRoot* shadow_root = GetNode()->ContainingShadowRoot();
  if (!shadow_root || shadow_root->GetMode() != ShadowRootMode::kUserAgent) {
    return nullptr;
  }
  auto* input = DynamicTo<HTMLInputElement>(&shadow_root->host());
  if (!input) {
    return nullptr;
  }
  FormControlType type = input->FormControlType();
  if (type != FormControlType::kInputDatetimeLocal &&
      type != FormControlType::kInputDate &&
      type != FormControlType::kInputTime &&
      type != FormControlType::kInputMonth &&
      type != FormControlType::kInputWeek) {
    return nullptr;
  }
  return AXObjectCache().Get(input);
}

ax::mojom::blink::Role AXObject::DetermineRoleValue() {
#if DCHECK_IS_ON()
  base::AutoReset<bool> reentrancy_protector(&is_computing_role_, true);
  DCHECK(!IsDetached());
  // Check parent object to work around circularity issues during AXObject::Init
  // (DetermineRoleValue is called there but before the parent is set).
  if (ParentObject()) {
    DCHECK(GetDocument());
    DCHECK(GetDocument()->Lifecycle().GetState() >=
           DocumentLifecycle::kLayoutClean)
        << "Unclean document at lifecycle "
        << GetDocument()->Lifecycle().ToString();
  }
#endif

  return NativeRoleIgnoringAria();
}

void AXObject::UpdateRole() {
  DCHECK(!IsDetached());
  role_ = DetermineRoleValue();
}

bool AXObject::CanSetValueAttribute() const {
  switch (RoleValue()) {
    case ax::mojom::blink::Role::kColorWell:
    case ax::mojom::blink::Role::kDate:
    case ax::mojom::blink::Role::kDateTime:
    case ax::mojom::blink::Role::kInputTime:
    case ax::mojom::blink::Role::kScrollBar:
    case ax::mojom::blink::Role::kSearchBox:
    case ax::mojom::blink::Role::kSlider:
    case ax::mojom::blink::Role::kSpinButton:
    case ax::mojom::blink::Role::kSplitter:
    case ax::mojom::blink::Role::kTextField:
    case ax::mojom::blink::Role::kTextFieldWithComboBox:
      return Restriction() == kRestrictionNone;
    default:
      return false;
  }
}

bool AXObject::CanSetFocusAttribute() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_can_set_focus_attribute_;
}

bool AXObject::ComputeCanSetFocusAttribute() {
  DCHECK(!IsDetached());
  DCHECK(GetDocument());

  // Focusable: web area -- this is the only focusable non-element.
  if (IsWebArea()) {
    return true;
  }

  // NOT focusable: objects with no DOM node, e.g. extra layout blocks inserted
  // as filler, or objects where the node is not an element, such as a text
  // node or an HTML comment.
  Element* elem = GetElement();
  if (!elem)
    return false;

  if (cached_is_inert_) {
    return false;
  }

  // NOT focusable: child tree owners (it's the content area that will be marked
  // focusable in the a11y tree).
  if (IsEmbeddingElement()) {
    return false;
  }

  // NOT focusable: disabled form controls.
  if (IsDisabledFormControl(elem)) {
    return false;
  }

  // Option elements do not receive DOM focus but they do receive a11y focus,
  // unless they are part of a <datalist>, in which case they can be displayed
  // by the browser process, but not the renderer.
  // TODO(crbug.com/1399852) Address gaps in datalist a11y.
  if (auto* option = DynamicTo<HTMLOptionElement>(elem)) {
    return !option->OwnerDataListElement();
  }

  // Invisible nodes are never focusable.
  // We already have these cached, so it's a very quick check.
  // This also prevents implementations of Element::SupportsFocus()
  // from trying to update style on descendants of content-visibility:hidden
  // nodes, or display:none nodes, which are the only nodes that don't have
  // updated style at this point.
  if (cached_is_hidden_via_style_) {
    return false;
  }

  // TODO(crbug.com/1489580) Investigate why this is not yet true, and the
  // early return is necessary, rather than just having a CHECK().
  // At this point, all nodes that are not display:none or
  // content-visibility:hidden should have updated style, which means it is safe
  // to call Element::SupportsFocus(), Element::IsKeyboardFocusable(), and
  // Element::IsFocusableStyle() without causing an update.
  // Updates are problematic when we are expecting the tree to be frozen,
  // or are in the middle of ProcessDeferredAccessibilityEvents(), where an
  // update would cause unwanted recursion.
  // Code that pvoes that this is impossible to reach is at:
  // AXObjectCacheImpl::CheckStyleIsComplete().
  if (elem->NeedsStyleRecalc()) {
    DCHECK(false) << "Avoiding IsFocusableStyle() crash for style update on:"
                  << "\n* Element: " << elem
                  << "\n* LayoutObject: " << elem->GetLayoutObject()
                  << "\n* NeedsStyleRecalc: " << elem->NeedsStyleRecalc()
                  << "\n* IsDisplayLockedPreventingPaint: "
                  << DisplayLockUtilities::IsDisplayLockedPreventingPaint(elem);
    return false;
  }

  // NOT focusable: hidden elements.
  if (!IsA<HTMLAreaElement>(elem) &&
      !elem->IsFocusableStyle(Element::UpdateBehavior::kNoneForAccessibility)) {
    return false;
  }

  // We should not need style updates at this point.
  CHECK(!elem->NeedsStyleRecalc())
      << "\n* Element: " << elem << "\n* Object: " << this
      << "\n* LayoutObject: " << GetLayoutObject();

  // Focusable: an element is focusable if it is either mouse or keyboard
  // focusable. Most elements that are mouse focusable are also keyboard
  // focusable, but given a negative tabindex it is only mouse focusable.
  if (elem->IsMouseFocusable(Element::UpdateBehavior::kNoneForAccessibility)) {
    return true;
  }

  // Most keyboard focusable elements are also mouse focusable and already
  // covered by the above mouse focusable check. However, an element can be
  // only keyboard focusable if it a scroller without tabindex and no focusable
  // child. In the case of a scroll element without tabindex and
  // with focusable child, this should return false.
  // Calling Element::SupportsFocus() is not enough because scroll elements
  // support focus, but are not always focusable.
  // This is only done for screen readers, which need exact info on the
  // focusable state, because we only are ensured to have a fully updated
  // style and layout subtree for the slow traversals in that case.
  // In the other cases, optimizing for performance is more important.
  if (AXObjectCache().IsScreenReaderActive()) {
    if (elem->IsKeyboardFocusableSlow(
            Element::UpdateBehavior::kNoneForAccessibility)) {
      return true;
    }
  }

  return false;
}

bool AXObject::CanSetSelectedAttribute() const {
  // Sub-widget elements can be selected if not disabled (native or ARIA)
  return IsSubWidget() && Restriction() != kRestrictionDisabled;
}

bool AXObject::IsSubWidget() const {
  switch (RoleValue()) {
    case ax::mojom::blink::Role::kCell:
    case ax::mojom::blink::Role::kColumnHeader:
    case ax::mojom::blink::Role::kRowHeader:
    case ax::mojom::blink::Role::kColumn:
    case ax::mojom::blink::Role::kRow: {
      // It's only a subwidget if it's in a grid or treegrid, not in a table.
      AncestorsIterator ancestor = std::ranges::find_if(
          UnignoredAncestorsBegin(), UnignoredAncestorsEnd(),
          &AXObject::IsTableLikeRole);
      return ancestor.current_ &&
             (ancestor.current_->RoleValue() == ax::mojom::blink::Role::kGrid ||
              ancestor.current_->RoleValue() ==
                  ax::mojom::blink::Role::kTreeGrid);
    }
    case ax::mojom::blink::Role::kGridCell:
    case ax::mojom::blink::Role::kListBoxOption:
    case ax::mojom::blink::Role::kMenuListOption:
    case ax::mojom::blink::Role::kTab:
    case ax::mojom::blink::Role::kTreeItem:
      return true;
    default:
      return false;
  }
}

bool AXObject::SupportsARIASetSizeAndPosInSet() const {
  if (RoleValue() == ax::mojom::blink::Role::kRow) {
    AncestorsIterator ancestor =
        std::ranges::find_if(UnignoredAncestorsBegin(), UnignoredAncestorsEnd(),
                             &AXObject::IsTableLikeRole);
    return ancestor.current_ &&
           ancestor.current_->RoleValue() == ax::mojom::blink::Role::kTreeGrid;
  }
  return ui::IsSetLike(RoleValue()) || ui::IsItemLike(RoleValue());
}

std::string AXObject::GetProhibitedNameError(
    const String& prohibited_name,
    ax::mojom::blink::NameFrom& prohibited_name_from) const {
  std::ostringstream error;
  error << "An accessible name was placed on a prohibited role. This "
           "causes inconsistent behavior in screen readers. For example, "
           "<div aria-label=\"foo\"> is invalid as it is not accessible in "
           "every screen reader, because they expect only to read the inner "
           "contents of certain types of containers. Please add a valid role "
           "or put the name on a different object. As a repair technique, "
           "the browser will place the prohibited name in the accessible "
           "description field. To learn more, see the section 'Roles which "
           "cannot be named' in the ARIA specification at "
           "https://w3c.github.io/aria/#namefromprohibited."
        << "\nError details:" << "\n* Element: " << GetElement()
        << "\n* Role: " << InternalRoleName(RoleValue())
        << "\n* Prohibited name: " << prohibited_name
        << "\n* Name from = " << prohibited_name_from << "\n";
  return error.str();
}

// Simplify whitespace, but preserve a single leading and trailing whitespace
// character if it's present.
String AXObject::SimplifyName(const String& str,
                              ax::mojom::blink::NameFrom& name_from) const {
  if (str.empty())
    return "";  // Fast path / early return for many objects in tree.

  // Do not simplify name for text, unless it is pseudo content.
  // TODO(accessibility) There seems to be relatively little value for the
  // special pseudo content rule, and that the null check for node can
  // probably be removed without harm.
  if (GetNode() && ui::IsText(RoleValue()))
    return str;

  String simplified = str.SimplifyWhiteSpace(IsHTMLSpace<UChar>);

  // TODO(crbug.com/350528330): Role::kTerm still computes its name from
  // contents in SupportsNameFromContents(), even though RoleIsNameProhibited()
  // returns true for it. Do not treat that Blink-generated kContents name as a
  // prohibited author name until kTerm stops supporting name from contents.
  const bool is_term_name_from_contents =
      RoleValue() == ax::mojom::blink::Role::kTerm &&
      name_from == ax::mojom::blink::NameFrom::kContents;
  if (GetElement() && !simplified.empty() && IsNameProhibited() &&
      !is_term_name_from_contents) {
    // Enforce that names cannot occur on prohibited roles in Web UI.
    static bool name_on_prohibited_role_error_shown;
    if (!name_on_prohibited_role_error_shown) {
      name_on_prohibited_role_error_shown = true;  // Reduce console spam.
#if DCHECK_IS_ON()
      if (AXObjectCache().IsInternalUICheckerOn(*this)) {
        DCHECK(false)
            << "A prohibited accessible name was used in chromium web UI:\n"
            << GetProhibitedNameError(str, name_from)
            << "* URL: " << GetDocument()->Url()
            << "\n* Outer html: " << GetElement()->outerHTML()
            << "\n* AXObject ancestry:\n"
            << ParentChainToStringHelper(this);
      }
#endif
      if (RuntimeEnabledFeatures::AccessibilityProhibitedNamesEnabled()) {
        // Log error on dev tools console the first time.
        GetElement()->AddConsoleMessage(
            mojom::blink::ConsoleMessageSource::kRendering,
            mojom::blink::ConsoleMessageLevel::kError,
            String(GetProhibitedNameError(str, name_from)));
      }
    }

    if (RuntimeEnabledFeatures::AccessibilityProhibitedNamesEnabled()) {
      // Prohibited names are repaired by moving them to the description field,
      // where they will not override the contents of the element for screen
      // reader users. Exception: if it would be redundant with the inner
      // contents, then the name is stripped out rather than repaired.
      name_from = ax::mojom::blink::NameFrom::kProhibited;
      // If already redundant with inner text, do not repair to description
      if (name_from == ax::mojom::blink::NameFrom::kContents ||
          simplified ==
              GetElement()->GetInnerTextWithoutUpdate().StripWhiteSpace()) {
        name_from = ax::mojom::blink::NameFrom::kProhibitedAndRedundant;
      }
      return "";
    }
  }

  bool has_before_space = IsHTMLSpace<UChar>(str[0]);
  bool has_after_space = IsHTMLSpace<UChar>(str[str.length() - 1]);
  if (!has_before_space && !has_after_space) {
    return simplified;
  }

  // Preserve a trailing and/or leading space.
  StringBuilder result;
  if (has_before_space) {
    result.Append(' ');
  }
  result.Append(simplified);
  if (has_after_space) {
    result.Append(' ');
  }
  return result.ReleaseString();
}

String AXObject::ComputedName(ax::mojom::blink::NameFrom* name_from_out) const {
  ax::mojom::blink::NameFrom name_from;
  AXObjectVector name_objects;
  return GetName(name_from_out ? *name_from_out : name_from, &name_objects,
                 nullptr);
}

bool AXObject::ShouldOmitInlineTextBoxName(const StringView& name) const {
  DCHECK_EQ(RoleValue(), ax::mojom::blink::Role::kInlineTextBox);
  DCHECK(parent_);
  DCHECK(parent_->GetLayoutObject()->IsText());
  if (!IsOnlyChild()) {
    return false;
  }
  auto* layout_text = To<LayoutText>(parent_->GetLayoutObject());
  return name == layout_text->PlainText();
}

std::string AXObject::SerializedName(ax::mojom::blink::NameFrom* name_from_out,
                                     AXObjectVector* name_objects_out) const {
  ax::mojom::blink::NameFrom local_name_from;
  ax::mojom::blink::NameFrom& name_from =
      name_from_out ? *name_from_out : local_name_from;
  String name = GetName(name_from, name_objects_out, nullptr);

  if (RoleValue() == ax::mojom::blink::Role::kInlineTextBox) {
    if (ShouldOmitInlineTextBoxName(name)) {
      return std::string();
    }
    return TruncateString(name);
  }

  if (name_from == ax::mojom::blink::NameFrom::kAttributeExplicitlyEmpty ||
      name.empty()) {
    return std::string();
  }

  DCHECK_NE(name_from, ax::mojom::blink::NameFrom::kProhibited);
  const uint32_t max_length = RoleValue() == ax::mojom::blink::Role::kStaticText
                                  ? kMaxStaticTextLength
                                  : kMaxStringAttributeLength;
  return TruncateString(name, max_length);
}

bool AXObject::IsNameProhibited() const {
  if (CanSetFocusAttribute() &&
      !RuntimeEnabledFeatures::AccessibilityMinRoleTabbableEnabled()) {
    // Make an exception for focusable elements. ATs will likely read the name
    // of a focusable element even if it has the wrong role.
    // We do not need to do this if/when AccessibilityMinRoleTabbableEnabled
    // becomes enabled by default, because focusable objects will get a
    // minimum role of group, which can support an accessible name.
    // TODO(crbug.com/350528330): Test to see whether the following content
    // works in all screen readers we support, and if not, we should return true
    // here: <div tabindex="0" aria-label="Some label"></div>. Either way,
    // we should still disallow this pattern in Chromium Web UI.
    return false;
  }

  // Will not be in platform tree.
  if (IsIgnored()) {
    return false;
  }
  // This is temporary in order for web-ui to pass tests.
  // For example, <cr-expand-button> in cr_expand_button.ts expects authors
  // to supply the label by putting aria-label on the <cr-expand-button>
  // element, which it then copies to a second element inside the shadow root,
  // and resulting in two elements with the same aria-label. This could be
  // modified to use data-label instead of aria-label.
  // TODO(crbug.com/350528330):  Fix WebUI and remove this.
  if (GetElement() && GetElement()->IsCustomElement()) {
    return false;
  }

  // The ARIA specification disallows providing accessible names on certain
  // roles because doing so causes problems in screen readers.
  // https://w3c.github.io/aria/#namefromprohibited
  return RoleIsNameProhibited(RoleValue());
}

String AXObject::GetName(ax::mojom::blink::NameFrom& name_from,
                         AXObject::AXObjectVector* name_objects,
                         AXObject::NameSources* name_sources) const {
  HeapHashSet<Member<const AXObject>> visited;
  AXRelatedObjectVector related_objects;

  // Initialize |name_from|, as TextAlternative() might never set it in some
  // cases.
  name_from = ax::mojom::blink::NameFrom::kNone;
  String text = TextAlternative(
      /*recursive=*/false, /*aria_label_or_description_root=*/nullptr, visited,
      name_from, &related_objects, name_sources, /*name_root=*/this);

  if (name_objects) {
    name_objects->clear();
    for (NameSourceRelatedObject* related_object : related_objects)
      name_objects->push_back(related_object->object);
  }

  return SimplifyName(text, name_from);
}

String AXObject::RecursiveTextAlternative(
    const AXObject& ax_obj,
    const AXObject* aria_label_or_description_root,
    AXObjectSet& visited,
    const AXObject* name_root) {
  ax::mojom::blink::NameFrom tmp_name_from;
  return RecursiveTextAlternative(ax_obj, aria_label_or_description_root,
                                  visited, tmp_name_from, name_root);
}

String AXObject::RecursiveTextAlternative(
    const AXObject& ax_obj,
    const AXObject* aria_label_or_description_root,
    AXObjectSet& visited,
    ax::mojom::blink::NameFrom& name_from,
    const AXObject* name_root) {
  if (visited.Contains(&ax_obj) && !aria_label_or_description_root) {
    return String();
  }

  return ax_obj.TextAlternative(true, aria_label_or_description_root, visited,
                                name_from, nullptr, nullptr, name_root);
}

const ComputedStyle* AXObject::GetComputedStyle() const {
  if (IsAXInlineTextBox()) {
    return ParentObject()->GetComputedStyle();
  }
  Node* node = GetNode();
  if (!node) {
    return nullptr;
  }

#if DCHECK_IS_ON()
  DCHECK(GetDocument());
  DCHECK(GetDocument()->Lifecycle().GetState() >=
         DocumentLifecycle::kLayoutClean)
      << "Unclean document at lifecycle "
      << GetDocument()->Lifecycle().ToString();
#endif

  // content-visibility:hidden or content-visibility: auto.
  if (DisplayLockUtilities::IsDisplayLockedPreventingPaint(node)) {
    return nullptr;
  }

  // For elements with layout objects we can get their style directly.
  if (LayoutObject* layout_object = GetLayoutObject()) {
    return &layout_object->Style();
  }
  if (const Element* element = DynamicTo<Element>(node)) {
    return element->GetComputedStyle();
  }
  return nullptr;
}

// There are 4 ways to use CSS to hide something:
// * "display: none" is "destroy rendering state and don't do anything in the
//   subtree"
// * "visibility: [hidden|collapse]" are "don't visually show things, but still
//   keep all of the rendering up to date"
// * "content-visibility: hidden" is "don't show anything, skip all of the
//   work, but don't destroy the work that was already there"
// * "content-visibility: auto" is "paint when it's scrolled into the viewport,
//   but its layout information is not updated when it isn't"
bool AXObject::ComputeIsHiddenViaStyle(const ComputedStyle* style) {
  // If the parent element of text is hidden, then the text is hidden too.
  // This helps provide more consistent results in edge cases, e.g. text inside
  // of a <canvas> or display:none content.
  if (RoleValue() == ax::mojom::blink::Role::kStaticText) {
    // TODO(accessibility) All text objects should have a parent, and therefore
    // the extra null check should be unnecessary.
    DCHECK(ParentObject());
    if (ParentObject() && ParentObject()->IsHiddenViaStyle()) {
      return true;
    }
  }

  if (style) {
    if (GetLayoutObject()) {
      return style->Visibility() != EVisibility::kVisible;
    }

    // <area> is display:none by default, in which case it has no box of its
    // own, but it is rendered as part of the <img> that uses its <map>. Its
    // visibility is the image's.
    if (const auto* area = DynamicTo<HTMLAreaElement>(GetNode())) {
      HTMLImageElement* image = area->ImageElement();
      const LayoutObject* image_layout_object =
          image ? image->GetLayoutObject() : nullptr;
      return !image_layout_object ||
             image_layout_object->Style().Visibility() != EVisibility::kVisible;
    }

    // A style without a LayoutObject only comes from an element, e.g. one in a
    // display:none subtree or in canvas fallback content. Layoutless text has
    // no style and inherits the hidden state from its parent above. Inline
    // text boxes reuse their parent's style but have no node, and are never
    // hidden via style.
    return GetElement() && (style->IsEnsuredInDisplayNone() ||
                            style->Visibility() != EVisibility::kVisible);
  }

  // ---- Rules for AXObjectswith no style ------

  Node* node = GetNode();
  if (!node)
    return false;

  // For screen readers, check for situations involving content-visibility.
  // For non-screen readers, display locked content is already pruned.
  if (AXObjectCache().IsScreenReaderActive() &&
      DisplayLockUtilities::IsDisplayLockedPreventingPaint(node)) {
    // Ensure contents of head, style and script are not exposed when
    // display-locked --the only time they are ever exposed is if author
    // explicitly makes them visible.
    DCHECK(!Traversal<SVGStyleElement>::FirstAncestorOrSelf(*node)) << node;
    DCHECK(!Traversal<HTMLHeadElement>::FirstAncestorOrSelf(*node)) << node;
    DCHECK(!Traversal<HTMLStyleElement>::FirstAncestorOrSelf(*node)) << node;
    DCHECK(!Traversal<HTMLScriptElement>::FirstAncestorOrSelf(*node)) << node;

    // Screen readers:
    // content-visibility: hidden subtrees are always hidden.
    // content-visibility: auto subtrees are treated as visible, as we must
    // make a guess since computed style is not available. We need these nodes
    // so that screen reader commands to find text or navigate to the next
    // heading still work for all content-visibility: auto content.
    return DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
        *node, DisplayLockActivationReason::kAccessibility);
  }

  return node->IsElementNode();
}

bool AXObject::IsHiddenViaStyle() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_hidden_via_style_;
}

// Return true if this should be removed from accessible name computations.
// We must take into account if we are traversing an aria-labelledby or
// describedby relation, because those can use hidden subtrees. When the target
// node of the aria-labelledby or describedby relation is hidden, we contribute
// all its children, because there is no way to know if they are explicitly
// hidden or they inherited the hidden value. See:
// https://github.com/w3c/accname/issues/57
bool AXObject::IsHiddenForTextAlternativeCalculation(
    const AXObject* aria_label_or_description_root) const {
  auto* node = GetNode();
  if (!node)
    return false;

  // Display-locked elements are available for text/name resolution.
  if (DisplayLockUtilities::IsDisplayLockedPreventingPaint(node))
    return false;

  Document* document = GetDocument();
  if (!document || !document->GetFrame())
    return false;

  // Do not contribute <noscript> to text alternative of an ancestor.
  if (IsA<HTMLNoScriptElement>(node))
    return true;

  // Always contribute SVG <title> despite it having a hidden style by default.
  if (IsA<SVGTitleElement>(node))
    return false;

  // Always contribute SVG <desc> despite it having a hidden style by default.
  if (IsA<SVGDescElement>(node))
    return false;

  // Always contribute text nodes, because they don't have display-related
  // properties of their own, only their parents do. Parents should have been
  // checked for their contribution earlier in the process.
  if (IsA<Text>(node))
    return false;

  // Markers do not contribute to the accessible name.
  // TODO(accessibility): Chrome has never included markers, but that's
  // actually undefined behavior. We will have to revisit after this is
  // settled, see: https://github.com/w3c/accname/issues/76
  if (node->IsMarkerPseudoElement())
    return true;

  // HTML Options build their accessible name even when they are hidden in a
  // collapsed <select>.
  if (!IsAriaHidden() && AncestorMenuListOption()) {
    return false;
  }

  // Step 2A from: http://www.w3.org/TR/accname-aam-1.1
  // When traversing an aria-labelledby relation where the targeted node is
  // hidden, we must contribute its children. There is no way to know if they
  // are explicitly hidden or they inherited the hidden value, so we resort to
  // contributing them all. See also: https://github.com/w3c/accname/issues/57
  if (aria_label_or_description_root &&
      !aria_label_or_description_root->IsVisible()) {
    return false;
  }

  // aria-hidden nodes are generally excluded, with the exception:
  // when computing name/description through an aria-labelledby/describedby
  // relation, if the target of the relation is hidden it will expose the entire
  // subtree, including aria-hidden=true nodes. The exception was accounted in
  // the previous if block, so we are safe to hide any node with a valid
  // aria-hidden=true at this point.
  if (IsAriaHiddenRoot()) {
    return true;
  }

  return IsHiddenViaStyle();
}

bool AXObject::IsUsedForLabelOrDescription() {
  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_used_for_label_or_description_;
}

bool AXObject::ComputeIsUsedForLabelOrDescription() {
  if (GetElement()) {
    // Return true if a <label> or the target of a naming/description
    // relation (aria-labelledby, aria-describedby or interestfor).
    if (AXObjectCache().IsLabelOrDescription(*GetElement())) {
      return true;
    }
    // Also return true if a visible, focusable object that gets its name
    // from contents. Requires visibility because a hidden node can only partake
    // in a name or description in the relation case. Note: objects that are
    // visible and focused but aria-hidden can still compute their name from
    // contents as a repair.
    // Note: this must match the SupportsNameFromContents() rule in
    // AXRelationCache::UpdateRelatedText().
    if ((!IsIgnored() || CanSetFocusAttribute()) &&
        SupportsNameFromContents(/*recursive*/ false)) {
      // Descendants of nodes that label themselves via their inner contents
      // and are visible are effectively part of the label for that node.
      return true;
    }
  }

  if (RoleValue() == ax::mojom::blink::Role::kGroup) {
    // Groups do not contribute to ancestor names. There are other roles that
    // don't (listed in SupportsNameFromContents()), but it is not worth
    // the complexity to list each case. Group is relatively common, and
    // also prevents us from considering the popup document (which has kGroup)
    // from returning true.
    return false;
  }

  // Finally, return true if an ancetor is part of a label or description and
  // visibility hasn't changed from visible to hidden
  if (AXObject* parent = ParentObject()) {
    if (parent->IsUsedForLabelOrDescription()) {
      // The parent was part of a label or description. If this object is not
      // hidden, or the parent was also hidden, continue the label/description
      // state into the child.
      bool is_hidden = IsHiddenViaStyle() || IsAriaHidden();
      bool is_parent_hidden =
          parent->IsHiddenViaStyle() || parent->IsAriaHidden();
      if (!is_hidden || is_parent_hidden) {
        return true;
      }
      // Visibility has changed to hidden, where the parent was visible.
      // Iterate through the ancestors that are part of a label/description.
      // If any are part of a label/description relation, consider the hidden
      // node as also part of the label/description, because label and
      // descriptions computed from relations include hidden nodes.
      while (parent && parent->IsUsedForLabelOrDescription()) {
        if (AXObjectCache().IsLabelOrDescription(*parent->GetElement())) {
          return true;
        }
        parent = parent->ParentObject();
      }
    }
  }

  return false;
}

String AXObject::AriaTextAlternative(
    bool recursive,
    const AXObject* aria_label_or_description_root,
    AXObjectSet& visited,
    ax::mojom::blink::NameFrom& name_from,
    AXRelatedObjectVector* related_objects,
    NameSources* name_sources,
    bool* found_text_alternative,
    const AXObject* name_root) const {
  String text_alternative;

  bool already_visited = !visited.insert(this).is_new_entry;

  // Slots are elements that cannot be named.
  if (IsA<HTMLSlotElement>(GetNode())) {
    *found_text_alternative = false;
    return String();
  }

  // Step 2A from: http://www.w3.org/TR/accname-aam-1.1
  if (IsHiddenForTextAlternativeCalculation(aria_label_or_description_root)) {
    *found_text_alternative = true;
    return String();
  }

  Element* element = GetElement();

  // Step 2B from: http://www.w3.org/TR/accname-aam-1.1
  // If you change this logic, update AXObject::IsNameFromAriaAttribute, too.
  if (!aria_label_or_description_root && !already_visited) {
    name_from = ax::mojom::blink::NameFrom::kRelatedElement;

    if (element || name_sources) {
      // Check ARIA attributes.
      const QualifiedName* attr = &html_names::kAriaLabelledbyAttr;
      AtomicString aria_labelledby =
          element ? AriaAttribute(*element, html_names::kAriaLabelledbyAttr)
                  : g_null_atom;
      if (aria_labelledby.IsNull() && element) {
        aria_labelledby =
            AriaAttribute(*element, html_names::kAriaLabeledbyAttr);
        if (!aria_labelledby.IsNull()) {
          attr = &html_names::kAriaLabeledbyAttr;
        }
      }

      if (name_sources) {
        name_sources->push_back(NameSource(*found_text_alternative, *attr));
        name_sources->back().type = name_from;
      }

      if (!aria_labelledby.IsNull()) {
        if (name_sources) {
          name_sources->back().attribute_value = aria_labelledby;
        }

        String text_from_aria_labelledby;
        // TODO(crbug.com/41469336): Show ElementInternals name sources in
        // DevTools
        if (const GCedHeapVector<Member<Element>>* elements_from_attribute =
                ElementsFromAttributeOrInternals(element, *attr)) {
          text_from_aria_labelledby =
              TextFromElements(true, visited, *elements_from_attribute,
                               related_objects, name_root);
        }
        if (!text_from_aria_labelledby.ContainsOnlyWhitespaceOrEmpty()) {
          if (name_sources) {
            NameSource& source = name_sources->back();
            source.type = name_from;
            source.related_objects = *related_objects;
            source.text = text_alternative = text_from_aria_labelledby;
            *found_text_alternative = true;
          } else {
            *found_text_alternative = true;
            return text_from_aria_labelledby;
          }
        } else if (name_sources) {
          name_sources->back().invalid = true;
        }
      }
    }
  }

  // Step 2C from: http://www.w3.org/TR/accname-aam-1.1
  // If you change this logic, update AXObject::IsNameFromAriaAttribute, too.
  name_from = ax::mojom::blink::NameFrom::kAttribute;
  if (name_sources) {
    name_sources->push_back(
        NameSource(*found_text_alternative, html_names::kAriaLabelAttr));
    name_sources->back().type = name_from;
  }
  if (element) {
    const AtomicString& aria_label =
        AriaAttribute(*element, html_names::kAriaLabelAttr);
    if (!aria_label.GetString().ContainsOnlyWhitespaceOrEmpty()) {
      String text_from_aria_label = aria_label;

      if (name_sources) {
        NameSource& source = name_sources->back();
        source.text = text_alternative = text_from_aria_label;
        source.attribute_value = aria_label;
        *found_text_alternative = true;
      } else {
        *found_text_alternative = true;
        return text_from_aria_label;
      }
    }
  }

  return text_alternative;
}

#if EXPENSIVE_DCHECKS_ARE_ON()
void AXObject::CheckSubtreeIsForLabelOrDescription(const AXObject* obj) const {
  DCHECK(obj->IsUsedForLabelOrDescription())
      << "This object is being used for a label or description, but isn't "
         "flagged as such, which will cause problems for determining whether "
         "invisible nodes should be included in the tree."
      << obj;

  // Set of all children, whether in included or not.
  HeapHashSet<Member<AXObject>> children;

  // If the current object is included, check its children.
  if (obj->IsIncludedInTree()) {
    for (const auto& child : obj->ChildrenIncludingIgnored()) {
      children.insert(child);
    }
  }

  if (obj->GetNode()) {
    // Also check unincluded children.
    for (Node* child_node = NodeTraversal::FirstChild(*obj->GetNode());
         child_node; child_node = NodeTraversal::NextSibling(*child_node)) {
      // Get the child object that should be detached from this parent.
      // Do not invalidate from layout, because it may be unsafe to check layout
      // at this time. However, do allow invalidations if an object changes its
      // display locking (content-visibility: auto) status, as this may be the
      // only chance to do that, and it's safe to do now.
      AXObject* ax_child_from_node = obj->AXObjectCache().Get(child_node);
      if (ax_child_from_node && ax_child_from_node->ParentObject() == this) {
        children.insert(ax_child_from_node);
      }
    }
  }

  for (const auto& ax_child : children) {
    if (ax_child->SupportsNameFromContents(/*recursive*/ false)) {
      CheckSubtreeIsForLabelOrDescription(ax_child);
    }
  }
}
#endif

String AXObject::TextFromElements(bool in_aria_labelledby_traversal,
                                  AXObjectSet& visited,
                                  base::span<const Member<Element>> elements,
                                  AXRelatedObjectVector* related_objects,
                                  const AXObject* name_root) const {
  StringBuilder accumulated_text;
  bool found_valid_element = false;
  AXRelatedObjectVector local_related_objects;

  for (const auto& element : elements) {
    AXObject* ax_element = AXObjectCache().Get(element);
    if (ax_element) {
#if EXPENSIVE_DCHECKS_ARE_ON()
      CheckSubtreeIsForLabelOrDescription(ax_element);
#endif
      found_valid_element = true;
      AXObject* aria_labelled_by_node = nullptr;
      if (in_aria_labelledby_traversal)
        aria_labelled_by_node = ax_element;
      String result = RecursiveTextAlternative(
          *ax_element, aria_labelled_by_node, visited, name_root);
      visited.insert(ax_element);
      local_related_objects.push_back(
          MakeGarbageCollected<NameSourceRelatedObject>(ax_element, result));
      if (!result.empty()) {
        if (!accumulated_text.empty())
          accumulated_text.Append(' ');
        accumulated_text.Append(result);
      }
    }
  }
  if (!found_valid_element)
    return String();
  if (related_objects)
    *related_objects = local_related_objects;
  return accumulated_text.ReleaseString();
}

// static
const GCedHeapVector<Member<Element>>*
AXObject::ElementsFromAttributeOrInternals(const Element* from,
                                           const QualifiedName& attribute) {
  if (!from)
    return nullptr;

  return from->ElementsFromAttributeOrInternals(attribute);
}

// static
Element* AXObject::ElementFromAttributeOrInternals(
    const Element* from,
    const QualifiedName& attribute) {
  // This method only makes sense for aria-activedescendant, so make sure nobody
  // has made a typo trying to use ElementsFromAttributeOrInternals.
  DCHECK(attribute == html_names::kAriaActivedescendantAttr);

  if (!from) {
    return nullptr;
  }

  bool has_content_attribute = from->hasAttribute(attribute);
  if (has_content_attribute) {
    return from->GetElementAttributeResolvingReferenceTarget(attribute);
  }

  const ElementInternals* element_internals = from->GetElementInternals();
  if (!element_internals) {
    return nullptr;
  }

  const FrozenArray<Element>* element_internals_attr_elements =
      element_internals->GetElementArrayAttribute(attribute);

  if (!element_internals_attr_elements ||
      element_internals_attr_elements->empty()) {
    return nullptr;
  }

  DCHECK_EQ(element_internals_attr_elements->size(), 1u);
  return element_internals_attr_elements->at(0).Get();
}

// static
bool AXObject::HasAriaLabelledbyElements(Element* from) {
  // Try both spellings, but prefer aria-labelledby, which is the official spec.
  const GCedHeapVector<Member<Element>>* aria_labelledby_elements =
      ElementsFromAttributeOrInternals(from, html_names::kAriaLabelledbyAttr);
  if (aria_labelledby_elements && aria_labelledby_elements->size() > 0) {
    return true;
  }

  const GCedHeapVector<Member<Element>>* aria_labeledby_elements =
      ElementsFromAttributeOrInternals(from, html_names::kAriaLabeledbyAttr);
  return aria_labeledby_elements && aria_labeledby_elements->size() > 0;
}

// static
bool AXObject::IsNameFromAriaAttribute(Element* element) {
  if (!element)
    return false;

  if (HasAriaLabelledbyElements(element)) {
    return true;
  }

  const AtomicString& aria_label =
      AriaAttribute(*element, html_names::kAriaLabelAttr);
  if (!aria_label.GetString().ContainsOnlyWhitespaceOrEmpty()) {
    return true;
  }

  return false;
}

bool AXObject::IsNameFromAuthorAttribute() const {
  return GetElement() &&
         (IsNameFromAriaAttribute(GetElement()) ||
          GetElement()->FastHasAttribute(html_names::kTitleAttr));
}

AXObject* AXObject::InPageLinkTarget() const {
  return nullptr;
}

const AtomicString& AXObject::EffectiveTarget() const {
  return g_null_atom;
}

AccessibilityOrientation AXObject::Orientation() const {
  // In ARIA 1.1, the default value for aria-orientation changed from
  // horizontal to undefined.
  return kAccessibilityOrientationUndefined;
}

bool AXObject::IsDescendantOfLandmarkDisallowedElement() const {
  return false;
}

void AXObject::LoadInlineTextBoxes() {}

void AXObject::LoadInlineTextBoxesHelper() {}

bool AXObject::CanHaveInlineTextBoxChildren(const blink::AXObject* obj) const {
  if (!ui::CanHaveInlineTextBoxChildren(obj->RoleValue())) {
    return false;
  }

  // Requires a layout object for there to be any inline text boxes.
  if (!obj->GetLayoutObject()) {
    return false;
  }

  // Inline text boxes are included if and only if the parent is unignored.
  // If the parent is ignored but included in tree, the inline textbox is
  // still withheld.
  return !obj->IsIgnored();
}

bool AXObject::ShouldLoadInlineTextBoxes() const {
  CHECK(!IsDetached());

  if (!CanHaveInlineTextBoxChildren(this)) {
    return false;
  }

  if (!AXObjectCache().GetAXMode().has_mode(ui::AXMode::kInlineTextBoxes)) {
    return false;
  }

#if defined(REDUCE_AX_INLINE_TEXTBOXES)
  // On Android, once an object has loaded inline text boxes, it will keep
  // them refreshed.
  return always_load_inline_text_boxes_;
#else
  // Other platforms keep all inline text boxes in the tree and refreshed,
  // depending on the AXMode.
  return true;
#endif
}

AXObject* AXObject::NextOnLine() const {
  return nullptr;
}

AXObject* AXObject::PreviousOnLine() const {
  return nullptr;
}

std::optional<const DocumentMarker::MarkerType>
AXObject::GetAriaSpellingOrGrammarMarker() const {
  // TODO(accessibility) It looks like we are walking ancestors when we
  // shouldn't need to do that. At the most we should need get this via
  // GetClosestElement().
  AtomicString aria_invalid_value;
  const AncestorsIterator iter = std::find_if(
      UnignoredAncestorsBegin(), UnignoredAncestorsEnd(),
      [&aria_invalid_value](const AXObject& ancestor) {
        aria_invalid_value =
            ancestor.AriaTokenAttribute(html_names::kAriaInvalidAttr);
        return aria_invalid_value || ancestor.IsLineBreakingObject();
      });

  if (iter == UnignoredAncestorsEnd())
    return std::nullopt;
  if (EqualIgnoringAsciiCase(aria_invalid_value, "spelling")) {
    return DocumentMarker::kSpelling;
  }
  if (EqualIgnoringAsciiCase(aria_invalid_value, "grammar")) {
    return DocumentMarker::kGrammar;
  }
  return std::nullopt;
}

void AXObject::TextCharacterOffsets(Vector<int>&) const {}

void AXObject::GetWordBoundaries(Vector<int>& word_starts,
                                 Vector<int>& word_ends) const {}

// LINT.IfChange(AXWordBoundaries)
// static
void AXObject::GetWordBoundariesForText(Vector<int>& word_starts,
                                        Vector<int>& word_ends,
                                        const String& text) {
  if (text.empty()) {
    return;
  }

  TextBreakIterator* it = WordBreakIterator(text);
  if (!it) {
    return;
  }
  std::optional<int> word_start;
  for (int offset = 0;
       offset != kTextBreakDone && offset < static_cast<int>(text.length());
       offset = it->following(offset)) {
    // Unlike in ICU's WordBreakIterator, a word boundary is valid only if it is
    // before, or immediately preceded by a word break as defined by the Editing
    // code (see `IsWordBreak`). We therefore need to filter the boundaries
    // returned by ICU's WordBreakIterator and return a subset of them. For
    // example we should exclude a word boundary that is between two space
    // characters, "Hello | there".
    //
    // IMPORTANT: This algorithm needs to stay in sync with the one used to
    // find the next/previous word boundary in the Editing layer. See
    // `NextWordPositionInternal` in `position_units_word.cc` for more info.
    // There's one noticeable difference between our implementation and the one
    // in the Editing layer: in the Editing layer, we only skip spaces before
    // word starts when on Windows. However, we skip spaces for accessible word
    // offsets on all platforms because:
    //   1. It doesn't have an impact on the screen reader user (ATs never
    //      announce spaces).
    //   2. The implementation is simpler.
    if (IsWordBoundary(text[offset])) {
      // Case 1: A new word should start before and end after a series of
      // punctuation marks, i.e., Consecutive punctuation marks should be
      // accumulated into a single word. For example, "|Hello|+++---|there|".
      // Surrogate pair runs should also be collapsed.
      //
      // At beginning of text, or right after an alphanumeric character or a
      // character that cannot be a word break.
      if (offset == 0 || unicode::IsAlphanumeric(text[offset - 1]) ||
          !IsWordBreak(text[offset - 1])) {
        if (word_start) {
          word_starts.push_back(*word_start);
          word_ends.push_back(offset);
        }
        word_start = offset;
      } else {
        // Skip to the end of the punctuation/surrogate pair run.
        continue;
      }
    } else if (IsWordBreak(text[offset])) {
      // Case 2: A new word should start if `offset` is before an alphanumeric
      // character, an underscore or a hard line break.
      //
      // We found a new word start or end. Append the previous word (if it
      // exists) to the results, otherwise save this offset as a word start.
      if (word_start) {
        word_starts.push_back(*word_start);
        word_ends.push_back(offset);
      }
      word_start = offset;
    } else if (offset > 0) {
      // Case 3: A word should end if `offset` is proceeded by a word break or
      // a punctuation.
      UChar prev_character = text[offset - 1];
      if (IsWordBreak(prev_character) || IsWordBoundary(prev_character)) {
        if (word_start) {
          word_starts.push_back(*word_start);
          word_ends.push_back(offset);
          word_start = std::nullopt;
        }
      }
    }
  }

  // Case 4: If the character at last `offset` in `text` was a word break, then
  // it would have started a new word. We need to add its corresponding word end
  // boundary which should be at `text`'s length.
  if (word_start) {
    word_starts.push_back(*word_start);
    word_ends.push_back(text.length());
    word_start = std::nullopt;
  }
}
// LINT.ThenChange(//ui/accessibility/ax_text_utils.cc:AXWordBoundaries)

int AXObject::TextOffsetInFormattingContext(int offset) const {
  DCHECK_GE(offset, 0);
  return offset;
}

ax::mojom::blink::DefaultActionVerb AXObject::Action() const {
  Element* action_element = ActionElement();

  if (!action_element)
    return ax::mojom::blink::DefaultActionVerb::kNone;

  // TODO(dmazzoni): Ensure that combo box text field is handled here.
  if (IsTextField())
    return ax::mojom::blink::DefaultActionVerb::kActivate;

  if (IsCheckable()) {
    return CheckedState() != ax::mojom::blink::CheckedState::kTrue
               ? ax::mojom::blink::DefaultActionVerb::kCheck
               : ax::mojom::blink::DefaultActionVerb::kUncheck;
  }

  switch (RoleValue()) {
    case ax::mojom::blink::Role::kButton:
    case ax::mojom::blink::Role::kDisclosureTriangle:
    case ax::mojom::blink::Role::kDisclosureTriangleGrouped:
    case ax::mojom::blink::Role::kToggleButton:
      return ax::mojom::blink::DefaultActionVerb::kPress;
    case ax::mojom::blink::Role::kListBoxOption:
    case ax::mojom::blink::Role::kMenuItemRadio:
    case ax::mojom::blink::Role::kMenuItem:
    case ax::mojom::blink::Role::kMenuListOption:
      return ax::mojom::blink::DefaultActionVerb::kSelect;
    case ax::mojom::blink::Role::kLink:
      return ax::mojom::blink::DefaultActionVerb::kJump;
    case ax::mojom::blink::Role::kComboBoxMenuButton:
    case ax::mojom::blink::Role::kComboBoxSelect:
    case ax::mojom::blink::Role::kPopUpButton:
      return ax::mojom::blink::DefaultActionVerb::kOpen;
    default:
      if (action_element == GetNode()) {
        if (use_layout_based_action_) {
          ui::AXRelativeBounds bounds;
          bool clips_children;
          PopulateAXRelativeBounds(bounds, &clips_children);

          HitTestRequest request(
              HitTestRequest::kReadOnly | HitTestRequest::kActive |
              HitTestRequest::kListBased | HitTestRequest::kPenetratingList);
          HitTestLocation location(PhysicalRect::EnclosingRect(bounds.bounds));
          HitTestResult result(request, location);
          GetDocument()->GetLayoutView()->HitTestNoLifecycleUpdate(location,
                                                                  result);
          const HitTestResult::NodeSet& hits = result.ListBasedTestResult();
          for (Node* hit : hits) {
            while (hit) {
              if (hit == GetNode()) {
                return ax::mojom::DefaultActionVerb::kClickInHitTest;
              }
              hit = hit->parentNode();
            }
          }
          return ax::mojom::DefaultActionVerb::kClickNotInHitTest;
        } else {
          return ax::mojom::DefaultActionVerb::kClick;
        }
      }
      return ax::mojom::blink::DefaultActionVerb::kClickAncestor;
  }
}

bool AXObject::SupportsARIAExpanded() const {
  if (RoleSupportsAriaAttribute(RoleValue(), html_names::kAriaExpandedAttr)) {
    return true;
  }

  // Nonstandard. For Read Anything's Gmail thread support, likely temporary:
  // TODO(accessibility): remove once Gmail uses standards-compliant markup.
  // Alternatively, consider adding aria-expanded support to listitem.
  if (RoleValue() == ax::mojom::blink::Role::kListItem) {
    return true;
  }

  switch (RoleValue()) {
    // TODO(accessibility): Should these map to the "button" ARIA role?
    // If so, they should be added to the `internalRoles` field of "button"
    // in `aria_properties.json5`.
    case ax::mojom::blink::Role::kDisclosureTriangle:
    case ax::mojom::blink::Role::kDisclosureTriangleGrouped:
      return true;
    default:
      return false;
  }
}

bool DoesUndoRolePresentation(const AtomicString& name) {
  // This is the list of global ARIA properties that force
  // role="presentation"/"none" to be exposed, and does not contain ARIA
  // properties who's global status is being deprecated.
  // clang-format off
  static const base::NoDestructor<HashSet<AtomicString>> aria_global_properties(
      {
        AtomicString::FromLiteral<"ARIA-ATOMIC">(),
        AtomicString::FromLiteral<"ARIA-BRAILLELABEL">(),
        AtomicString::FromLiteral<"ARIA-BRAILLEROLEDESCRIPTION">(),
        AtomicString::FromLiteral<"ARIA-BUSY">(),
        AtomicString::FromLiteral<"ARIA-CONTROLS">(),
        AtomicString::FromLiteral<"ARIA-CURRENT">(),
        AtomicString::FromLiteral<"ARIA-DESCRIBEDBY">(),
        AtomicString::FromLiteral<"ARIA-DESCRIPTION">(),
        AtomicString::FromLiteral<"ARIA-DETAILS">(),
        AtomicString::FromLiteral<"ARIA-FLOWTO">(),
        AtomicString::FromLiteral<"ARIA-KEYSHORTCUTS">(),
        AtomicString::FromLiteral<"ARIA-LABEL">(),
        AtomicString::FromLiteral<"ARIA-LABELEDBY">(),
        AtomicString::FromLiteral<"ARIA-LABELLEDBY">(),
        AtomicString::FromLiteral<"ARIA-LIVE">(),
        AtomicString::FromLiteral<"ARIA-OWNS">(),
        AtomicString::FromLiteral<"ARIA-RELEVANT">(),
        AtomicString::FromLiteral<"ARIA-ROLEDESCRIPTION">()
      });
  // clang-format on

  return aria_global_properties->Contains(name);
}

bool AXObject::ElementHasAnyAriaAttribute(
    bool does_undo_role_presentation) const {
  auto* element = GetElement();
  if (!element)
    return false;

  // A role is considered an ARIA attribute.
  if (!does_undo_role_presentation &&
      RawAriaRole() != ax::mojom::blink::Role::kUnknown) {
    return true;
  }

  // Check for any attribute that begins with "aria-".
  AttributeCollection attributes = element->AttributesWithoutUpdate();
  for (const Attribute& attr : attributes) {
    // Attributes cache their uppercase names.
    auto name = attr.GetName().LocalNameUpper();
    if (name.starts_with("ARIA-")) {
      if (!does_undo_role_presentation || DoesUndoRolePresentation(name))
        return true;
    }
  }

  return false;
}

int AXObject::IndexInParent() const {
  DCHECK(IsIncludedInTree())
      << "IndexInParent is only valid when a node is included in the tree";
  AXObject* ax_parent_included = ParentObjectIncludedInTree();
  if (!ax_parent_included)
    return 0;

  const AXObjectVector& siblings =
      ax_parent_included->ChildrenIncludingIgnored();

  wtf_size_t index = siblings.Find(this);

  DCHECK_NE(index, kNotFound)
      << "Could not find child in parent:" << "\nChild: " << this
      << "\nParent: " << ax_parent_included
      << "  #children=" << siblings.size();
  return (index == kNotFound) ? 0 : static_cast<int>(index);
}

bool AXObject::IsOnlyChild() const {
  DCHECK(IsIncludedInTree())
      << "IsOnlyChild is only valid when a node is included in the tree";
  AXObject* ax_parent_included = ParentObjectIncludedInTree();
  if (!ax_parent_included) {
    return false;
  }

  return ax_parent_included->ChildrenIncludingIgnored().size() == 1;
}

bool AXObject::IsInMenuListSubtree() {
  CheckCanAccessCachedValues();
  UpdateCachedAttributeValuesIfNeeded();
  return cached_is_in_menu_list_subtree_;
}

bool AXObject::ComputeIsInMenuListSubtree() {
  if (IsRoot()) {
    return false;
  }
  if (IsMenuList()) {
    return true;
  }
  return ParentObject() && ParentObject()->IsInMenuListSubtree();
}

bool AXObject::IsMenuList() const {
  return RoleValue() == ax::mojom::blink::Role::kComboBoxSelect;
}

const AXObject* AXObject::AncestorMenuListOption() const {
  if (!IsInMenuListSubtree()) {
    return nullptr;
  }
  for (const AXObject* ax_option = this; ax_option;
       ax_option = ax_option->ParentObject()) {
    if (ax_option->RoleValue() == ax::mojom::blink::Role::kMenuListOption &&
        IsA<HTMLOptionElement>(ax_option->GetNode())) {
      return ax_option;
    }
  }

  return nullptr;
}

const AXObject* AXObject::AncestorMenuList() const {
  if (!IsInMenuListSubtree()) {
    return nullptr;
  }
  for (const AXObject* ax_menu_list = this; ax_menu_list;
       ax_menu_list = ax_menu_list->ParentObject()) {
    if (ax_menu_list->IsMenuList()) {
      DCHECK(IsA<HTMLSelectElement>(ax_menu_list->GetNode()));
      DCHECK(To<HTMLSelectElement>(ax_menu_list->GetNode())->UsesMenuList());
      return ax_menu_list;
    }
  }
#if DCHECK_IS_ON()
  NOTREACHED() << "No menu list found:\n" << ParentChainToStringHelper(this);
#else
  NOTREACHED();
#endif
}

bool AXObject::IsLiveRegionRoot() const {
  const AtomicString& live_region = LiveRegionStatus();
  return !live_region.empty();
}

bool AXObject::IsActiveLiveRegionRoot() const {
  const AtomicString& live_region = LiveRegionStatus();
  return !live_region.empty() && !EqualIgnoringAsciiCase(live_region, "off");
}

const AtomicString& AXObject::LiveRegionStatus() const {
  if (is_validation_message_) {
    static const base::NoDestructor<AtomicString> live_region_status_assertive(
        AtomicString::FromLiteral<"assertive">());
    return *live_region_status_assertive;
  }

  static const base::NoDestructor<AtomicString> live_region_status_undefined(
      AtomicString::FromLiteral<"undefined">());

  if (const Element* element = GetElement()) {
    const AtomicString& live_region_status = AriaTokenAttributeFromValue(
        html_names::kAriaLiveAttr,
        AriaAttribute(*element, html_names::kAriaLiveAttr));
    if (!live_region_status.empty()) {
      return live_region_status;
    }
  }

  const AtomicString& implicit_value = GetImplicitAriaLive(RoleValue());
  // "undefined" means this element is not a live region.
  // See: https://github.com/w3c/aria/issues/2653
  return implicit_value == *live_region_status_undefined ? g_null_atom
                                                         : implicit_value;
}

const AtomicString& AXObject::LiveRegionRelevant() const {
  if (is_validation_message_) {
    static const base::NoDestructor<AtomicString>
        live_region_relevant_additions(
            AtomicString::FromLiteral<"additions">());
    return *live_region_relevant_additions;
  }

  static const base::NoDestructor<AtomicString> default_live_region_relevant(
      AtomicString::FromLiteral<"additions text">());
  const AtomicString& relevant =
      AriaTokenAttribute(html_names::kAriaRelevantAttr);

  // Default aria-relevant = "additions text".
  if (relevant.empty())
    return *default_live_region_relevant;

  return relevant;
}

bool AXObject::IsDisabled() const {
  Element* element = GetElement();
  if (!element) {
    return false;
  }

  // <embed> or <object> with unsupported plugin, or more iframes than allowed.
  if (IsEmbeddingElement()) {
    if (IsAriaHidden()) {
      return true;
    }
    auto* html_frame_owner_element = To<HTMLFrameOwnerElement>(element);
    return !html_frame_owner_element->ContentFrame();
  }

  // Check for HTML form control with the disabled attribute.
  if (element->IsDisabledFormControl()) {
    return true;
  }
  // This is for complex pickers, such as a date picker.
  if (AXObject::IsControl()) {
    Element* owner_shadow_host = element->OwnerShadowHost();
    if (owner_shadow_host &&
        owner_shadow_host->FastHasAttribute(html_names::kDisabledAttr)) {
      return true;
    }
  }
  // Check aria-disabled. According to ARIA in HTML section 3.1, aria-disabled
  // attribute does NOT override the native HTML disabled attribute.
  // https://www.w3.org/TR/html-aria/
  if (IsAriaAttributeTrue(*element, html_names::kAriaDisabledAttr)) {
    return true;
  }

  // A focusable object with a disabled container.
  return cached_is_descendant_of_disabled_node_ && CanSetFocusAttribute();
}

AXRestriction AXObject::Restriction() const {
  // According to ARIA, all elements of the base markup can be disabled.
  // According to CORE-AAM, any focusable descendant of aria-disabled
  // ancestor is also disabled.
  if (IsDisabled())
    return kRestrictionDisabled;

  // Check aria-readonly if supported by current role.
  bool is_read_only;
  if (SupportsARIAReadOnly() &&
      AriaBooleanAttribute(html_names::kAriaReadonlyAttr, &is_read_only)) {
    // ARIA overrides other readonly state markup.
    return is_read_only ? kRestrictionReadOnly : kRestrictionNone;
  }

  // This is a node that is not readonly and not disabled.
  return kRestrictionNone;
}

ax::mojom::blink::Role AXObject::RawAriaRole() const {
  return ax::mojom::blink::Role::kUnknown;
}

ax::mojom::blink::Role AXObject::DetermineRawAriaRoleWithContext() const {
  if (!GetElement()) {
    return ax::mojom::blink::Role::kUnknown;
  }
  const AtomicString& role_str = AriaAttribute(html_names::kRoleAttr);
  return FirstValidRoleInRoleStringWithContext(role_str);
}

// static
ax::mojom::blink::Role AXObject::DetermineRawAriaRole(const Element& element) {
  // Only consult the explicit role attribute so callers can opt into ARIA
  // semantics without picking up any native or implicit roles.
  const AtomicString& aria_role =
      AXObject::AriaAttribute(element, html_names::kRoleAttr);
  if (aria_role.empty()) {
    return ax::mojom::blink::Role::kUnknown;
  }
  return FirstValidRoleInRoleString(aria_role);
}

bool AXObject::HasRequiredParentContext(ax::mojom::blink::Role role) const {
  const Element* element = GetElement();
  if (!element) {
    return true;
  }

  if (role == ax::mojom::blink::Role::kListItem) {
    return !IsOrphanedListItem(*element);
  }

  if (role == ax::mojom::blink::Role::kListBoxOption) {
    return !IsOrphanedOption(*element);
  }

  if (role == ax::mojom::blink::Role::kTreeItem) {
    return !IsOrphanedTreeItem(*element);
  }

  return true;
}

bool AXObject::IsOrphanedListItem(const Element& element) const {
  // Check if owned via aria-owns (Relation Cache lookup).
  AXRelationCache* relation_cache = AXObjectCache().RelationCache();
  if (relation_cache && relation_cache->IsAriaOwned(this)) {
    AXObject* owner = relation_cache->ValidatedAriaOwner(this);
    if (owner) {
      ax::mojom::blink::Role owner_role = owner->RoleValue();
      if (owner_role == ax::mojom::blink::Role::kList ||
          owner_role == ax::mojom::blink::Role::kGroup) {
        return false;  // It has a valid owner, so it is not an orphan.
      }
    }
  }

  // Walk up the DOM tree looking for a valid list container.
  for (Node* curr = LayoutTreeBuilderTraversal::Parent(element); curr;
       curr = LayoutTreeBuilderTraversal::Parent(*curr)) {
    auto* parent = DynamicTo<Element>(curr);
    if (!parent) {
      continue;
    }

    // Valid list element tags.
    if (parent->HasTagName(html_names::kUlTag) ||
        parent->HasTagName(html_names::kOlTag) ||
        parent->HasTagName(html_names::kMenuTag)) {
      return false;  // Found valid list, so it is not an orphan.
    }

    // Valid list ARIA roles.
    const AtomicString& role_str =
        AXObject::AriaAttribute(*parent, html_names::kRoleAttr);
    ax::mojom::blink::Role parent_role = ax::mojom::blink::Role::kUnknown;
    if (!role_str.empty()) {
      parent_role = FirstValidRoleInRoleString(role_str);
    }
    if (parent_role == ax::mojom::blink::Role::kList ||
        parent_role == ax::mojom::blink::Role::kGroup) {
      return false;  // Found valid list, so it is not an orphan.
    }

    // Skip presentational wrappers that do not affect tree structure.
    if (ui::IsPresentational(parent_role)) {
      continue;
    }

    if (IsGenericWrapper(*parent, role_str)) {
      continue;
    }

    // Any other non-generic structural element interrupts the context.
    break;
  }

  return true;  // No list parent found, it is an orphan.
}

bool AXObject::IsOrphanedOption(const Element& element) const {
  // Check if owned via aria-owns.
  AXRelationCache* relation_cache = AXObjectCache().RelationCache();
  if (relation_cache && relation_cache->IsAriaOwned(this)) {
    AXObject* owner = relation_cache->ValidatedAriaOwner(this);
    if (owner) {
      ax::mojom::blink::Role owner_role = owner->RoleValue();
      if (owner_role == ax::mojom::blink::Role::kListBox ||
          owner_role == ax::mojom::blink::Role::kGroup) {
        return false;
      }
    }
  }

  // Walk up the DOM tree looking for a valid select/listbox.
  for (Node* curr = LayoutTreeBuilderTraversal::Parent(element); curr;
       curr = LayoutTreeBuilderTraversal::Parent(*curr)) {
    auto* parent = DynamicTo<Element>(curr);
    if (!parent) {
      continue;
    }

    if (parent->HasTagName(html_names::kSelectTag)) {
      return false;
    }

    const AtomicString& role_str =
        AXObject::AriaAttribute(*parent, html_names::kRoleAttr);
    ax::mojom::blink::Role parent_role = ax::mojom::blink::Role::kUnknown;
    if (!role_str.empty()) {
      parent_role = FirstValidRoleInRoleString(role_str);
    }
    if (parent_role == ax::mojom::blink::Role::kListBox ||
        parent_role == ax::mojom::blink::Role::kGroup) {
      return false;
    }

    // Skip presentational wrappers that do not affect tree structure.
    if (ui::IsPresentational(parent_role)) {
      continue;
    }

    if (IsGenericWrapper(*parent, role_str)) {
      continue;
    }

    break;
  }

  return true;
}

bool AXObject::IsOrphanedTreeItem(const Element& element) const {
  // Check if owned via aria-owns (Relation Cache lookup).
  AXRelationCache* relation_cache = AXObjectCache().RelationCache();
  if (relation_cache && relation_cache->IsAriaOwned(this)) {
    AXObject* owner = relation_cache->ValidatedAriaOwner(this);
    if (owner) {
      ax::mojom::blink::Role owner_role = owner->RoleValue();
      if (owner_role == ax::mojom::blink::Role::kTree ||
          owner_role == ax::mojom::blink::Role::kGroup) {
        return false;  // It has a valid owner, so it is not an orphan.
      }
    }
  }

  // Walk up the DOM tree looking for a valid tree or group container parent.
  for (Node* curr = LayoutTreeBuilderTraversal::Parent(element); curr;
       curr = LayoutTreeBuilderTraversal::Parent(*curr)) {
    auto* parent = DynamicTo<Element>(curr);
    if (!parent) {
      continue;
    }

    const AtomicString& role_str =
        AXObject::AriaAttribute(*parent, html_names::kRoleAttr);
    ax::mojom::blink::Role parent_role = ax::mojom::blink::Role::kUnknown;
    if (!role_str.empty()) {
      parent_role = FirstValidRoleInRoleString(role_str);
    }
    if (parent_role == ax::mojom::blink::Role::kTree ||
        parent_role == ax::mojom::blink::Role::kGroup) {
      return false;  // Found valid tree/group parent, so it is not an orphan.
    }

    // Allow walking up through parent treeitem elements in nested tree
    // structures.
    if (parent_role == ax::mojom::blink::Role::kTreeItem) {
      continue;
    }

    // Skip presentational wrappers that do not affect tree structure.
    if (ui::IsPresentational(parent_role)) {
      continue;
    }

    if (IsGenericWrapper(*parent, role_str)) {
      continue;
    }

    // Any other non-generic structural element interrupts the context.
    break;
  }

  return true;  // No tree/group parent found, it is an orphan.
}

ax::mojom::blink::Role AXObject::FirstValidRoleInRoleStringWithContext(
    const String& role_str,
    bool ignore_form_and_region) const {
  if (role_str.empty()) {
    return ax::mojom::blink::Role::kUnknown;
  }

  Vector<String> role_tokens = role_str.SimplifyWhiteSpace().Split(' ');

  for (const String& token : role_tokens) {
    if (token.empty()) {
      continue;
    }
    ax::mojom::blink::Role role =
        FirstValidRoleInRoleString(token, ignore_form_and_region);
    if (role != ax::mojom::blink::Role::kUnknown) {
      if (HasRequiredParentContext(role)) {
        return role;
      }
    }
  }

  return ax::mojom::blink::Role::kUnknown;
}

ax::mojom::blink::Role AXObject::DetermineAriaRole() const {
  if (!GetElement()) {
    return ax::mojom::blink::Role::kUnknown;
  }

  ax::mojom::blink::Role role = DetermineRawAriaRoleWithContext();

  if (IsNameDependentAriaRole(role) && !IsNameFromAuthorAttribute() &&
      !HasAriaAttribute(html_names::kAriaRoledescriptionAttr)) {
    // If form or region is nameless, use a valid fallback role (if present
    // in the role attribute) or the native element's role (by returning
    // kUnknown). We only check aria-label/aria-labelledby because those are the
    // only allowed ways to name an ARIA role.
    // TODO(accessibility) The aria-roledescription logic is required, otherwise
    // ChromeVox will ignore the aria-roledescription. It only speaks the role
    // description on certain roles, and ignores it on the generic role.
    // See also https://github.com/w3c/aria/issues/1463.
    const AtomicString& role_str = AriaAttribute(html_names::kRoleAttr);
    if (!role_str.empty()) {
      return FirstValidRoleInRoleStringWithContext(
          role_str, /*ignore_form_and_region*/ true);
    }
    return ax::mojom::blink::Role::kUnknown;
  }

  // ARIA states if an item can get focus, it should not be presentational.
  // It also states user agents should ignore the presentational role if
  // the element has global ARIA states and properties.
  if (ui::IsPresentational(role)) {
    if (IsFrame(GetNode())) {
      return ax::mojom::blink::Role::kIframePresentational;
    }
    // Focusable nodes can never be presentational.
    if (GetElement()->SupportsFocus(
            Element::UpdateBehavior::kNoneForAccessibility) !=
        FocusableState::kNotFocusable) {
      return ax::mojom::blink::Role::kUnknown;
    }
    // ARIA attributes undoe presentational roles unless its a custom element.
    if (ElementHasAnyAriaAttribute(true /* does_undo_role_presentation */)) {
      // Must be exposed with a role if focusable or has a global ARIA
      // property that is allowed in this context. See
      // https://w3c.github.io/aria/#presentation for more information about
      // the conditions upon which elements with role="none"/"presentation"
      // must be included in the tree. Return Role::kUnknown, so that the
      // native HTML role is used instead.
      if (RuntimeEnabledFeatures::AccessibilityCustomElementRoleNoneEnabled()) {
        if (!GetElement()->IsCustomElement()) {
          // Custom elements that have ARIA
          // attributes are allowed to use role="none" to hide themselves,
          // because it's assumed they will copy the ARIA attributes into inner
          // elements. See https://github.com/w3c/aria/issues/2303.
          return ax::mojom::blink::Role::kUnknown;
        }
      } else {
        return ax::mojom::blink::Role::kUnknown;
      }
    }
  }

  if (role == ax::mojom::blink::Role::kButton)
    role = ButtonRoleType();

  // Distinguish between different uses of the "combobox" role:
  //
  // ax::mojom::blink::Role::kComboBoxGrouping:
  //   <div role="combobox"><input></div>
  // ax::mojom::blink::Role::kTextFieldWithComboBox:
  //   <input role="combobox">
  // ax::mojom::blink::Role::kComboBoxMenuButton:
  //   <div tabindex=0 role="combobox">Select</div>
  // Note: make sure to exclude this aria role if the element is a <select>,
  // where this role would be redundant and may cause problems for screen
  // readers.
  if (role == ax::mojom::blink::Role::kComboBoxGrouping) {
    if (IsAtomicTextField()) {
      role = ax::mojom::blink::Role::kTextFieldWithComboBox;
    } else if (auto* select_element =
                   DynamicTo<HTMLSelectElement>(*GetNode())) {
      if (select_element->UsesMenuList()) {
        // This is a select element. Don't set the aria role for it.
        role = ax::mojom::blink::Role::kUnknown;
      }
    } else if (ShouldUseComboboxMenuButtonRole()) {
      role = ax::mojom::blink::Role::kComboBoxMenuButton;
    }
  }

  return role;
}

bool AXObject::IsNameDependentAriaRole(ax::mojom::blink::Role role) {
  return role == ax::mojom::blink::Role::kForm ||
         role == ax::mojom::blink::Role::kRegion;
}

ax::mojom::blink::HasPopup AXObject::HasPopup() const {
  return ax::mojom::blink::HasPopup::kFalse;
}

// static
std::optional<ax::mojom::blink::HasPopup> AXObject::HasPopupFromAttribute(
    const Element& element) {
  auto has_popup = AriaTokenAttributeFromValue(
      html_names::kAriaHaspopupAttr,
      AriaAttribute(element, html_names::kAriaHaspopupAttr));
  if (!has_popup) {
    return std::nullopt;
  }

  if (EqualIgnoringAsciiCase(has_popup, "false")) {
    return ax::mojom::blink::HasPopup::kFalse;
  }

  if (EqualIgnoringAsciiCase(has_popup, "listbox")) {
    return ax::mojom::blink::HasPopup::kListbox;
  }

  if (EqualIgnoringAsciiCase(has_popup, "tree")) {
    return ax::mojom::blink::HasPopup::kTree;
  }

  if (EqualIgnoringAsciiCase(has_popup, "grid")) {
    return ax::mojom::blink::HasPopup::kGrid;
  }

  if (EqualIgnoringAsciiCase(has_popup, "dialog")) {
    return ax::mojom::blink::HasPopup::kDialog;
  }

  // To provide backward compatibility with ARIA 1.0 content,
  // user agents MUST treat an aria-haspopup value of true
  // as equivalent to a value of menu.
  if (EqualIgnoringAsciiCase(has_popup, "true") ||
      EqualIgnoringAsciiCase(has_popup, "menu")) {
    return ax::mojom::blink::HasPopup::kMenu;
  }

  return std::nullopt;
}

ax::mojom::blink::IsPopup AXObject::IsPopup() const {
  return ax::mojom::blink::IsPopup::kNone;
}

bool AXObject::IsEditable() const {
  const Node* node = GetClosestNode();
  if (IsDetached() || !node)
    return false;
#if DCHECK_IS_ON()  // Required in order to get Lifecycle().ToString()
  DCHECK(GetDocument());
  DCHECK_GE(GetDocument()->Lifecycle().GetState(),
            DocumentLifecycle::kStyleClean)
      << "Unclean document style at lifecycle state "
      << GetDocument()->Lifecycle().ToString();
#endif  // DCHECK_IS_ON()

  if (blink::IsEditable(*node))
    return true;

  // For the purposes of accessibility, atomic text fields  i.e. input and
  // textarea are editable because the user can potentially enter text in them.
  if (IsAtomicTextField())
    return true;

  return false;
}

bool AXObject::IsEditableRoot() const {
  return false;
}

bool AXObject::HasContentEditableAttributeSet() const {
  return false;
}

bool AXObject::IsMultiline() const {
  if (IsDetached() || !GetNode() || !IsTextField())
    return false;

  // While the specs don't specify that we can't do <input aria-multiline=true>,
  // it is in direct contradiction to the `HTMLInputElement` which is always
  // single line. Ensure that we can't make an input report that it's multiline
  // by returning early.
  if (IsA<HTMLInputElement>(*GetNode()))
    return false;

  bool is_multiline = false;
  if (AriaBooleanAttribute(html_names::kAriaMultilineAttr, &is_multiline)) {
    return is_multiline;
  }

  return IsA<HTMLTextAreaElement>(*GetNode()) ||
         HasContentEditableAttributeSet();
}

bool AXObject::IsRichlyEditable() const {
  const Node* node = GetClosestNode();
  if (IsDetached() || !node)
    return false;

  return node->IsRichlyEditableForAccessibility();
}

AXObject* AXObject::LiveRegionRoot() {
  CheckCanAccessCachedValues();

  UpdateCachedAttributeValuesIfNeeded();
  return cached_live_region_root_;
}

bool AXObject::LiveRegionAtomic() const {
  bool atomic = false;
  if (AriaBooleanAttribute(html_names::kAriaAtomicAttr, &atomic)) {
    return atomic;
  }

  const String& implicit_value = GetImplicitAriaAtomic(RoleValue());
  return implicit_value == keywords::kTrue;
}

const AtomicString& AXObject::ContainerLiveRegionStatus() const {
  return cached_live_region_root_ ? cached_live_region_root_->LiveRegionStatus()
                                  : g_null_atom;
}

const AtomicString& AXObject::ContainerLiveRegionRelevant() const {
  return cached_live_region_root_
             ? cached_live_region_root_->LiveRegionRelevant()
             : g_null_atom;
}

bool AXObject::ContainerLiveRegionAtomic() const {
  return cached_live_region_root_ &&
         cached_live_region_root_->LiveRegionAtomic();
}

bool AXObject::ContainerLiveRegionBusy() const {
  return cached_live_region_root_ &&
         cached_live_region_root_->IsAriaAttributeTrue(
             html_names::kAriaBusyAttr);
}

AXObject* AXObject::ElementAccessibilityHitTest(const gfx::Point& point) const {
  PhysicalOffset physical_point(point);
  if (AXObjectCache().GetAXObjectChildAXTreeID(AXObjectID()) &&
      GetBoundsInFrameCoordinates().Contains(physical_point)) {
    // The children of this object are hidden by a stitched child tree, so
    // return early.
    return const_cast<AXObject*>(this);
  }
  for (const auto& child : ChildrenIncludingIgnored()) {
    if (child->is_validation_message_ &&
        child->GetBoundsInFrameCoordinates().Contains(physical_point)) {
      return child->ElementAccessibilityHitTest(point);
    }
  }
  return const_cast<AXObject*>(this);
}

AXObject::AncestorsIterator AXObject::UnignoredAncestorsBegin() const {
  AXObject* parent = ParentObjectUnignored();
  if (parent)
    return AXObject::AncestorsIterator(*parent);
  return UnignoredAncestorsEnd();
}

AXObject::AncestorsIterator AXObject::UnignoredAncestorsEnd() const {
  return AXObject::AncestorsIterator();
}

int AXObject::ChildCountIncludingIgnored() const {
  return static_cast<int>(ChildrenIncludingIgnored().size());
}

AXObject* AXObject::ChildAtIncludingIgnored(int index) const {
  DCHECK_GE(index, 0);
  DCHECK_LE(index, ChildCountIncludingIgnored());
  if (index >= ChildCountIncludingIgnored())
    return nullptr;
  return ChildrenIncludingIgnored()[index].Get();
}

const AXObject::AXObjectVector& AXObject::ChildrenIncludingIgnored() const {
  DCHECK(!IsDetached());
  return children_;
}

const AXObject::AXObjectVector& AXObject::ChildrenIncludingIgnored() {
  UpdateChildrenIfNecessary();
  return children_;
}

const AXObject::AXObjectVector AXObject::UnignoredChildrenSlow() const {
  return const_cast<AXObject*>(this)->UnignoredChildrenSlow();
}

const AXObject::AXObjectVector AXObject::UnignoredChildrenSlow() {
  UpdateChildrenIfNecessary();

  if (!IsIncludedInTree()) {
    NOTREACHED() << "We don't support finding the unignored children of "
                    "objects excluded from the accessibility tree: "
                 << this;
  }

  // Capture only descendants that are not accessibility ignored, and that are
  // one level deeper than the current object after flattening any accessibility
  // ignored descendants.
  //
  // For example :
  // ++A
  // ++++B
  // ++++C IGNORED
  // ++++++F
  // ++++D
  // ++++++G
  // ++++E IGNORED
  // ++++++H IGNORED
  // ++++++++J
  // ++++++I
  //
  // Objects [B, F, D, I, J] will be returned, since after flattening all
  // ignored objects ,those are the ones that are one level deep.

  AXObjectVector unignored_children;
  if (RuntimeEnabledFeatures::AccessibilityLinearUnignoredChildrenEnabled()) {
    // Collect the children in order, replacing each ignored child with its own
    // children. A stack of the children left to visit avoids stepping between
    // siblings, which searches the parent's child list each time and made this
    // quadratic.
    AXObjectVector pending;
    pending.append_range(std::views::reverse(CachedChildrenIncludingIgnored()));
    while (!pending.empty()) {
      AXObject* child = pending.back();
      pending.pop_back();
      if (child->IsIgnored()) {
        pending.append_range(
            std::views::reverse(child->CachedChildrenIncludingIgnored()));
        continue;
      }
      unignored_children.push_back(child);
    }
    return unignored_children;
  }

  AXObject* child = FirstChildIncludingIgnored();
  while (child && child != this) {
    if (child->IsIgnored()) {
      child = child->NextInPreOrderIncludingIgnored(this);
      continue;
    }

    unignored_children.push_back(child);
    for (; child != this; child = child->ParentObjectIncludedInTree()) {
      if (AXObject* sibling = child->NextSiblingIncludingIgnored()) {
        child = sibling;
        break;
      }
    }
  }

  return unignored_children;
}

AXObject* AXObject::FirstChildIncludingIgnored() const {
  return ChildCountIncludingIgnored() ? ChildrenIncludingIgnored().front()
                                      : nullptr;
}

AXObject* AXObject::LastChildIncludingIgnored() const {
  DCHECK(!IsDetached());
  return ChildCountIncludingIgnored() ? ChildrenIncludingIgnored().back()
                                      : nullptr;
}

AXObject* AXObject::DeepestFirstChildIncludingIgnored() const {
  if (IsDetached()) {
    NOTREACHED();
  }
  if (!ChildCountIncludingIgnored())
    return nullptr;

  AXObject* deepest_child = FirstChildIncludingIgnored();
  while (deepest_child->ChildCountIncludingIgnored())
    deepest_child = deepest_child->FirstChildIncludingIgnored();

  return deepest_child;
}

AXObject* AXObject::DeepestLastChildIncludingIgnored() const {
  if (IsDetached()) {
    NOTREACHED();
  }
  if (!ChildCountIncludingIgnored())
    return nullptr;

  AXObject* deepest_child = LastChildIncludingIgnored();
  while (deepest_child->ChildCountIncludingIgnored())
    deepest_child = deepest_child->LastChildIncludingIgnored();

  return deepest_child;
}

AXObject* AXObject::NextSiblingIncludingIgnored() const {
  if (!IsIncludedInTree()) {
    NOTREACHED() << "We don't support iterating children of objects excluded "
                    "from the accessibility tree: "
                 << this;
  }

  const AXObject* parent_in_tree = ParentObjectIncludedInTree();
  if (!parent_in_tree)
    return nullptr;

  const int index_in_parent = IndexInParent();
  if (index_in_parent < parent_in_tree->ChildCountIncludingIgnored() - 1)
    return parent_in_tree->ChildAtIncludingIgnored(index_in_parent + 1);
  return nullptr;
}

AXObject* AXObject::PreviousSiblingIncludingIgnored() const {
  if (!IsIncludedInTree()) {
    NOTREACHED() << "We don't support iterating children of objects excluded "
                    "from the accessibility tree: "
                 << this;
  }

  const AXObject* parent_in_tree = ParentObjectIncludedInTree();
  if (!parent_in_tree)
    return nullptr;

  const int index_in_parent = IndexInParent();
  if (index_in_parent > 0)
    return parent_in_tree->ChildAtIncludingIgnored(index_in_parent - 1);
  return nullptr;
}

AXObject* AXObject::NextInPreOrderIncludingIgnored(
    const AXObject* within) const {
  if (!IsIncludedInTree()) {
    // TODO(crbug.com/1421052): Make sure this no longer fires then turn the
    // above into CHECK(IsIncludedInTree());
    DUMP_WILL_BE_NOTREACHED()
        << "We don't support iterating children of objects excluded "
           "from the accessibility tree: "
        << this;
    return nullptr;
  }

  if (ChildCountIncludingIgnored())
    return FirstChildIncludingIgnored();

  if (within == this)
    return nullptr;

  const AXObject* current = this;
  AXObject* next = current->NextSiblingIncludingIgnored();
  for (; !next; next = current->NextSiblingIncludingIgnored()) {
    current = current->ParentObjectIncludedInTree();
    if (!current || within == current)
      return nullptr;
  }
  return next;
}

AXObject* AXObject::PreviousInPreOrderIncludingIgnored(
    const AXObject* within) const {
  if (!IsIncludedInTree()) {
    NOTREACHED() << "We don't support iterating children of objects excluded "
                    "from the accessibility tree: "
                 << this;
  }
  if (within == this)
    return nullptr;

  if (AXObject* sibling = PreviousSiblingIncludingIgnored()) {
    if (sibling->ChildCountIncludingIgnored())
      return sibling->DeepestLastChildIncludingIgnored();
    return sibling;
  }

  return ParentObjectIncludedInTree();
}

AXObject* AXObject::PreviousInPostOrderIncludingIgnored(
    const AXObject* within) const {
  if (!IsIncludedInTree()) {
    NOTREACHED() << "We don't support iterating children of objects excluded "
                    "from the accessibility tree: "
                 << this;
  }

  if (ChildCountIncludingIgnored())
    return LastChildIncludingIgnored();

  if (within == this)
    return nullptr;

  const AXObject* current = this;
  AXObject* previous = current->PreviousSiblingIncludingIgnored();
  for (; !previous; previous = current->PreviousSiblingIncludingIgnored()) {
    current = current->ParentObjectIncludedInTree();
    if (!current || within == current)
      return nullptr;
  }
  return previous;
}

AXObject* AXObject::FirstObjectWithRole(ax::mojom::blink::Role role) const {
  AXObject* object = const_cast<AXObject*>(this);
  for (; object && object->RoleValue() != role;
       object = object->NextInPreOrderIncludingIgnored()) {
  }
  return object;
}

int AXObject::UnignoredChildCountSlow() const {
  return static_cast<int>(UnignoredChildrenSlow().size());
}

AXObject* AXObject::UnignoredChildAtSlow(int index) const {
  const AXObjectVector unignored_children = UnignoredChildrenSlow();
  if (index < 0 || index >= static_cast<int>(unignored_children.size()))
    return nullptr;
  return unignored_children[index].Get();
}

AXObject* AXObject::UnignoredNextSiblingSlow() const {
  if (!IsIgnoredButIncludedInTree() && IsIgnored()) {
    // TODO(crbug.com/1407397): Make sure this no longer fires then turn this
    // block into CHECK(!IsIgnored());
    DUMP_WILL_BE_NOTREACHED()
        << "We don't support finding unignored siblings for ignored "
           "not-included in tree objects because it is not clear whether to "
           "search for the "
           "sibling in the unignored tree or in the whole tree: "
        << this;
    return nullptr;
  }

  // Find the next sibling for the same unignored parent object,
  // flattening accessibility ignored objects.
  //
  // For example :
  // ++A
  // ++++B
  // ++++C IGNORED
  // ++++++E
  // ++++D
  // Objects [B, E, D] will be siblings since C is ignored.

  const AXObject* unignored_parent = ParentObjectUnignored();
  const AXObject* current_obj = this;
  while (current_obj) {
    AXObject* sibling = current_obj->NextSiblingIncludingIgnored();
    if (sibling) {
      // If we found an ignored sibling, walk in next pre-order
      // until an unignored object is found, flattening the ignored object.
      while (sibling && sibling->IsIgnored()) {
        sibling = sibling->NextInPreOrderIncludingIgnored(unignored_parent);
      }
      return sibling;
    }

    // If a sibling has not been found, try again with the parent object,
    // until the unignored parent is reached.
    current_obj = current_obj->ParentObjectIncludedInTree();
    if (!current_obj || !current_obj->IsIgnored())
      return nullptr;
  }
  return nullptr;
}

AXObject* AXObject::UnignoredPreviousSiblingSlow() const {
  if (!IsIgnoredButIncludedInTree() && IsIgnored()) {
    NOTREACHED() << "We don't support finding unignored siblings for ignored "
                    "not-included in tree objects because it is not clear "
                    "whether to search for the "
                    "sibling in the unignored tree or in the whole tree: "
                 << this;
  }

  // Find the previous sibling for the same unignored parent object,
  // flattening accessibility ignored objects.
  //
  // For example :
  // ++A
  // ++++B
  // ++++C IGNORED
  // ++++++E
  // ++++D
  // Objects [B, E, D] will be siblings since C is ignored.

  const AXObject* current_obj = this;
  while (current_obj) {
    AXObject* sibling = current_obj->PreviousSiblingIncludingIgnored();
    if (sibling) {
      const AXObject* unignored_parent = ParentObjectUnignored();
      // If we found an ignored sibling, walk in previous post-order
      // until an unignored object is found, flattening the ignored object.
      while (sibling && sibling->IsIgnored()) {
        sibling =
            sibling->PreviousInPostOrderIncludingIgnored(unignored_parent);
      }
      return sibling;
    }

    // If a sibling has not been found, try again with the parent object,
    // until the unignored parent is reached.
    current_obj = current_obj->ParentObjectIncludedInTree();
    if (!current_obj || !current_obj->IsIgnored())
      return nullptr;
  }
  return nullptr;
}

AXObject* AXObject::UnignoredNextInPreOrderSlow() const {
  AXObject* next = NextInPreOrderIncludingIgnored();
  while (next && next->IsIgnored()) {
    next = next->NextInPreOrderIncludingIgnored();
  }
  return next;
}

AXObject* AXObject::UnignoredPreviousInPreOrderSlow() const {
  AXObject* previous = PreviousInPreOrderIncludingIgnored();
  while (previous && previous->IsIgnored()) {
    previous = previous->PreviousInPreOrderIncludingIgnored();
  }
  return previous;
}

AXObject* AXObject::ParentObject() const {
  // TODO(crbug.com/500774799): Investigate and convert to CHECK.
  DCHECK(!IsDetached());
  // TODO(crbug.com/500774799): Investigate and convert to CHECK.
  DCHECK(!IsMissingParent()) << "Missing parent: " << this;

  return parent_;
}

AXObject* AXObject::ParentObject() {
  // TODO(crbug.com/500774799): Investigate and convert to CHECK.
  DCHECK(!IsDetached());
  // Calling IsMissingParent can cause us to dereference pointers that
  // are null on detached objects, return early here to avoid crashing.
  // TODO(accessibility) Remove early return and change above assertion
  // to CHECK() once this no longer occurs.
  if (IsDetached()) {
    return nullptr;
  }
  // TODO(crbug.com/500774799): Investigate and convert to CHECK.
  DCHECK(!IsMissingParent()) << "Missing parent: " << this;

  // TODO(crbug.com/337178753): this should not be necessary once subtree
  // removals can be immediate, complete and safe.
  if (IsMissingParent()) {
    // If the node is still in the document, do not self-prune. The parent will
    // be re-established when tree building reaches this node's ancestor. This
    // avoids crashing when aria-owns re-evaluation during eager subtree
    // construction clears the parent before the natural parent's AXObject
    // exists. See crbug.com/501371770.
    if (GetNode() && GetNode()->isConnected()) {
      return nullptr;
    }
    AXObjectCache().RemoveSubtree(GetNode());
    return nullptr;
  }

  return parent_;
}

AXObject* AXObject::ParentObjectUnignored() const {
  AXObject* parent;
  for (parent = ParentObject(); parent && parent->IsIgnored();
       parent = parent->ParentObject()) {
  }

  return parent;
}

AXObject* AXObject::ParentObjectIncludedInTree() const {
  AXObject* parent;
  for (parent = ParentObject();
       parent && !parent->IsIncludedInTree();
       parent = parent->ParentObject()) {
  }

  return parent;
}

Element* AXObject::GetClosestElement() const {
  Element* element = GetElement();
  // Certain AXObjects, such as those created from layout tree traversal,
  // have null values for `AXObject::GetNode()` and `AXObject::GetElement()`.
  // Just look for the closest parent that can handle this request.
  if (!element) {
    for (AXObject* parent = ParentObject(); parent;
         parent = parent->ParentObject()) {
      // It's possible to have a parent without a node here if the parent is a
      // pseudo-element descendant. Since we're looking for the nearest element,
      // keep going up the ancestor chain until we find a parent that has one.
      element = parent->GetElement();
      if (element) {
        return element;
      }
    }
  }

  return element;
}

// Container widgets are those that a user tabs into and arrows around
// sub-widgets
bool AXObject::IsContainerWidget() const {
  return ui::IsContainerWithSelectableChildren(RoleValue());
}

AXObject* AXObject::ContainerWidget() const {
  AXObject* ancestor = ParentObjectUnignored();
  while (ancestor && !ancestor->IsContainerWidget())
    ancestor = ancestor->ParentObjectUnignored();

  return ancestor;
}

AXObject* AXObject::ContainerListMarkerIncludingIgnored() const {
  AXObject* ancestor = ParentObject();
  while (ancestor && (!ancestor->GetLayoutObject() ||
                      !ancestor->GetLayoutObject()->IsListMarker())) {
    ancestor = ancestor->ParentObject();
  }

  return ancestor;
}

// Determine which traversal approach is used to get children of an object.
bool AXObject::ShouldUseLayoutObjectTraversalForChildren() const {
  // There are two types of traversal used to find AXObjects:
  // 1. LayoutTreeBuilderTraversal, which takes FlatTreeTraversal and adds
  // pseudo-elements on top of that. This is the usual case. However, while this
  // can add pseudo-elements it cannot add important content descendants such as
  // text and images. For this, LayoutObject traversal (#2) is required.
  // 2. LayoutObject traversal, which just uses the children of a LayoutObject.

  // Therefore, if the object is a pseudo-element or pseudo-element descendant,
  // use LayoutObject traversal (#2) to find the children.
  if (GetNode() && GetNode()->IsPseudoElement())
    return true;

  // If no node, this is an anonymous layout object. The only way this can be
  // reached is inside a pseudo-element subtree.
  if (!GetNode() && GetLayoutObject()) {
    DCHECK(GetLayoutObject()->IsAnonymous());
    DCHECK(AXObjectCacheImpl::IsRelevantPseudoElementDescendant(
        *GetLayoutObject()));
    return true;
  }

  return false;
}

void AXObject::UpdateChildrenIfNecessary() {
#if DCHECK_IS_ON()
  DCHECK(GetDocument()) << this;
  DCHECK(GetDocument()->IsActive());
  DCHECK(!GetDocument()->IsDetached());
  DCHECK(GetDocument()->GetPage());
  DCHECK(GetDocument()->View());
  DCHECK(!AXObjectCache().HasBeenDisposed());
#endif

  if (!NeedsToUpdateChildren()) {
    CHECK(!child_cached_values_need_update_)
        << "This should only be set when also setting children_dirty_ to true: "
        << this;
    return;
  }

  if (AXObjectCache().IsFrozen()) {
    // TODO(crbug.com/500793607): Investigate and convert to CHECK.
    DCHECK(!AXObjectCache().IsFrozen())
        << "Object should have already had its children updated in "
           "AXObjectCacheImpl::FinalizeTree(): "
        << this;
    return;
  }

  if (!CanHaveChildren()) {
    // Clear any children in case the node previously allowed children.
    ClearChildren();
    SetNeedsToUpdateChildren(false);
    child_cached_values_need_update_ = false;
    return;
  }

  UpdateCachedAttributeValuesIfNeeded();

  // The cached-value update can remove |this|.
  if (IsDetached()) {
    return;
  }

  ClearChildren();
  // Clearing the children can remove |this|.
  if (IsDetached()) {
    return;
  }
  AddChildren();
  CHECK(!children_dirty_);
  CHECK(!child_cached_values_need_update_);
}

bool AXObject::NeedsToUpdateChildren() const {
  return children_dirty_;
}

void AXObject::SetNeedsToUpdateChildren(bool update) {
  CHECK(AXObjectCache().lifecycle().StateAllowsAXObjectsToBeDirtied())
      << AXObjectCache();

  if (!update) {
    children_dirty_ = false;
    child_cached_values_need_update_ = false;
    return;
  }

#if AX_FAIL_FAST_BUILD()
  SANITIZER_CHECK(!is_adding_children_)
      << "Should not invalidate children while adding them: " << this;
#endif

  if (children_dirty_) {
    return;
  }

  children_dirty_ = true;
  SetAncestorsHaveDirtyDescendants();
}

// static
bool AXObject::CanSafelyUseFlatTreeTraversalNow(Document& document) {
  return !document.GetSlotAssignmentEngine().HasPendingSlotAssignmentRecalc();
}

bool AXObject::ShouldDestroyWhenDetachingFromParent() const {
  // Do not interfere with the destruction loop in AXObjectCacheImpl::Dispose().
  if (IsDetached() || AXObjectCache().IsDisposing() ||
      AXObjectCache().IsDisposing()) {
    return false;
  }

  // Destroy all pseudo-elements that can't compute their parents, because we
  // are only able to re-attach them via top-down tree walk. See
  // GetParentNodeForComputeParent for more commentary.
  auto* layout_object = GetLayoutObject();
  if (layout_object) {
    Node* closest_node =
        AXObjectCacheImpl::GetClosestNodeForLayoutObject(layout_object);
    if (closest_node && closest_node->IsPseudoElement()) {
      return true;
    }
  }

  // Inline textbox children are dependent on their parent's ignored state.
  if (IsAXInlineTextBox()) {
    return true;
  }

  // Image map children are entirely dependent on the parent image, so they are
  // destroyed when detached from it. They are kept when they are aria-owned,
  // because their owner adopts them, or when the image is still their natural
  // parent, so that they can be re-added to it when its children are rebuilt.
  // Use ParentObjectIfPresent() because during detachment the parent may
  // already be detached, and we should not destroy the child in that case
  // since the parent's destruction will handle cleanup.
  AXObject* parent = ParentObjectIfPresent();
  if (parent && !parent->IsDetached() &&
      IsA<HTMLImageElement>(parent->GetNode()) &&
      !AXObjectCache().IsAriaOwned(this, /*checks=*/false) &&
      ComputeNonARIAParent(AXObjectCache(), GetNode()) != parent) {
    return true;
  }

  // ::scroll-markers are added via their group in a special walk, so they
  // should be destroyed if detached.
  if (GetNode() && GetNode()->IsScrollMarkerGroupPseudoElement()) {
    return true;
  }

  return false;
}

void AXObject::DetachFromParentNoNotify() {
  if (IsDetached()) {
    return;
  }

  CHECK(!AXObjectCache().IsFrozen())
      << "Do not detach parent while tree is frozen: " << this;
  if (ShouldDestroyWhenDetachingFromParent()) {
    if (Node* node = GetNode()) {
      // Check if a node is connected, as removing a disconnected subtree
      // caused crashes (crrev.com/c/4614327)
      if (node->isConnected()) {
        AXObjectCache().RemoveSubtree(node, /*remove_root=*/true,
                                      /*notify_parent=*/false);
      }
    } else {
      // This is rare, but technically a pseudo-element descendant can have a
      // subtree, and they do not have nodes.
      AXObjectCache().RemoveIncludedSubtree(this, /* remove_root */ true);
    }
  }
  parent_ = nullptr;
}

void AXObject::SetChildTree(const ui::AXTreeID& child_tree_id) {
  CHECK(!IsDetached());
  CHECK_GE(GetDocument()->Lifecycle().GetState(),
           DocumentLifecycle::kLayoutClean)
      << "Stitching a child tree is an action, and all actions should be "
         "performed when the layout is clean.";
  const auto current_child_tree_id =
      AXObjectCache().GetAXObjectChildAXTreeID(AXObjectID());
  if (child_tree_id == ui::AXTreeIDUnknown() ||
      current_child_tree_id == child_tree_id) {
    return;
  }
  AXObjectCache().SetAXObjectChildTreeID(AXObjectID(), child_tree_id);
  // A node with a child tree is automatically considered a leaf, and
  // CanHaveChildren() will return false for it.
  AXObjectCache().MarkAXObjectDirtyWithCleanLayout(this);
  AXObjectCache().RemoveSubtree(GetNode(), /*remove_root*/ false);
  AXObjectCache().UpdateAXForAllDocuments();
}

void AXObject::ClearChildren() {
  CHECK(!IsDetached());
  CHECK(!AXObjectCache().IsFrozen())
      << "Do not clear children while tree is frozen: " << this;

  // Detach all weak pointers from immediate children to their parents.
  // First check to make sure the child's parent wasn't already reassigned.
  // In addition, the immediate children are different from children_, and are
  // the objects where the parent_ points to this. For example:
  // Parent (this)
  //   Child not included in tree  (immediate child)
  //     Child included in tree (an item in |children_|)
  // These situations only occur for children that were backed by a DOM node.
  // Therefore, in addition to looping through |children_|, we must also loop
  // through any unincluded children associated with any DOM children;
  // TODO(accessibility) Try to remove ugly second loop when we transition to
  // AccessibilityExposeIgnoredNodes().

  // Loop through AXObject children.

#if AX_FAIL_FAST_BUILD()
  SANITIZER_CHECK(!is_adding_children_)
      << "Should not attempt to simultaneously add and clear children on: "
      << this;
  SANITIZER_CHECK(!is_computing_text_from_descendants_)
      << "Should not attempt to simultaneously compute text from descendants "
         "and clear children on: "
      << this;
#endif

  // Detach included children from their parent (this).
  AXObjectVector children;
  children.swap(children_);
  for (const auto& child : children) {
    // Check parent first, as the child might be several levels down if there
    // are unincluded nodes in between, in which case the cached parent will
    // also be a descendant (unlike children_, parent_ does not skip levels).
    // Another case where the parent is not the same is when the child has been
    // reparented using aria-owns.
    if (child->ParentObjectIfPresent() == this) {
      child->DetachFromParentNoNotify();
    }
  }

  // Detaching the children can remove |this|.
  if (IsDetached()) {
    return;
  }

  Node* node = GetNode();
  if (!node) {
    may_have_attached_children_ = false;
    return;
  }

  // On clearing of children, ensure that our plugin serializer, if it exists,
  // is properly reset.
  if (IsA<HTMLEmbedElement>(node)) {
    AXObjectCache().ResetPluginTreeSerializer();
  }

  // If no child AXObject has set its `parent_` to this object since the last
  // `ClearChildren()` call, no DOM child can point to `this` as its parent, so
  // the DOM traversal below can be skipped.
  if (!may_have_attached_children_) {
    return;
  }
  may_have_attached_children_ = false;

  // Detach unincluded children from their parent (this).
  // These are children that were not cleared from first loop, as well as
  // children that will be included once the parent next updates its children.
  for (Node* child_node = NodeTraversal::FirstChild(*node); child_node;
       child_node = NodeTraversal::NextSibling(*child_node)) {
    // Get the child object that should be detached from this parent.
    // Do not invalidate from layout, because it may be unsafe to check layout
    // at this time. However, do allow invalidations if an object changes its
    // display locking (content-visibility: auto) status, as this may be the
    // only chance to do that, and it's safe to do now.
    AXObject* ax_child_from_node = AXObjectCache().Get(child_node);
    if (ax_child_from_node &&
        ax_child_from_node->ParentObjectIfPresent() == this) {
      ax_child_from_node->DetachFromParentNoNotify();
    }
  }
}

void AXObject::ChildrenChangedWithCleanLayout() {
  DCHECK(!IsDetached()) << "Don't call on detached node: " << this;

  // When children changed on a <map> that means we need to forward the
  // children changed to the <img> that parents the <area> elements.
  // TODO(accessibility) Consider treating <img usemap> as aria-owns so that
  // we get implementation "for free" vai relation cache, etc.
  if (HTMLMapElement* map_element = DynamicTo<HTMLMapElement>(GetNode())) {
    HTMLImageElement* image_element = map_element->ImageElement();
    if (image_element) {
      AXObject* ax_image = AXObjectCache().Get(image_element);
      if (ax_image) {
        ax_image->ChildrenChangedWithCleanLayout();
        return;
      }
    }
  }

  // Always invalidate |children_| even if it was invalidated before, because
  // now layout is clean.
  SetNeedsToUpdateChildren();

  // Between the time that AXObjectCacheImpl::ChildrenChanged() determines
  // which included parent to use and now, it's possible that the parent will
  // no longer be ignored. This is rare, but is covered by this test:
  // external/wpt/accessibility/crashtests/delayed-ignored-change.html/
  // In this case, first ancestor that's still included in the tree will used.
  if (!IsIncludedInTree()) {
    if (AXObject* ax_parent = ParentObject()) {
      ax_parent->ChildrenChangedWithCleanLayout();
      return;
    }
  }

  DCHECK(!IsDetached()) << "None of the above should be able to detach |this|: "
                        << this;

  AXObjectCache().MarkAXObjectDirtyWithCleanLayout(this);
  AXObjectCache().AriaRadioGroupChildrenChanged(this);
}

LayoutObject* AXObject::GetLayoutObject() const {
  return nullptr;
}

Element* AXObject::GetElement() const {
  return DynamicTo<Element>(GetNode());
}

AXObject* AXObject::RootScroller() const {
  Node* global_root_scroller = GetDocument()
                                   ->GetPage()
                                   ->GlobalRootScrollerController()
                                   .GlobalRootScroller();
  if (!global_root_scroller)
    return nullptr;

  // Only return the root scroller if it's part of the same document.
  if (global_root_scroller->GetDocument() != GetDocument())
    return nullptr;

  return AXObjectCache().Get(global_root_scroller);
}

LocalFrameView* AXObject::DocumentFrameView() const {
  if (Document* document = GetDocument())
    return document->View();
  return nullptr;
}

AtomicString AXObject::Language() const {
  if (GetElement()) {
    const AtomicString& lang =
        GetElement()->FastGetAttribute(html_names::kLangAttr);
    if (!lang.empty()) {
      return lang;
    }
  }

  // Return early for non-root nodes. The root node's language can't be set by
  // the author so we need to determine its language below.
  if (!IsWebArea()) {
    return g_null_atom;
  }

  // Return the language of the <html> element if present.
  const Document* document = GetDocument();
  DCHECK(document);
  if (Element* html_element = document->documentElement()) {
    if (const AtomicString& html_lang =
            html_element->getAttribute(html_names::kLangAttr)) {
      return html_lang;
    }
  }

  // Fall back to the content language specified in the meta tag.
  // This is not part of what the HTML5 Standard suggests but it still
  // appears to be necessary.
  if (const String languages = document->ContentLanguage()) {
    String first_language = languages.substr(0, languages.find(','));
    if (!first_language.empty()) {
      return AtomicString(first_language.StripWhiteSpace());
    }
  }

  // Use the first accept language preference if present.
  if (Page* page = document->GetPage()) {
    const String languages = page->GetSettings().GetAcceptLanguages();
    String first_language = languages.substr(0, languages.find(','));
    if (!first_language.empty()) {
      return AtomicString(first_language.StripWhiteSpace());
    }
  }

  // As a last resort, return the default language of the browser's UI.
  AtomicString default_language = DefaultLanguage();
  return default_language;
}

//
// Scrollable containers.
//

bool AXObject::IsScrollableContainer() const {
  return !!GetScrollableAreaIfScrollable();
}

bool AXObject::IsUserScrollable() const {
  Node* node = GetNode();
  if (!node) {
    return false;
  }

  // The element that scrolls the document is not the document itself.
  if (node->IsDocumentNode()) {
    Document& document = node->GetDocument();
    return document.GetLayoutView()->IsUserScrollable();
  }

  LayoutBox* layout_box = DynamicTo<LayoutBox>(node->GetLayoutObject());
  if (!layout_box) {
    return false;
  }

  return layout_box->IsUserScrollable();
}

gfx::Point AXObject::GetScrollOffset() const {
  ScrollableArea* area = GetScrollableAreaIfScrollable();
  if (!area)
    return gfx::Point();
  // TODO(crbug.com/1274078): Should this be converted to scroll position, or
  // should the result type be gfx::Vector2d?
  return gfx::PointAtOffsetFromOrigin(area->PixelSnappedScrollOffset());
}

gfx::Point AXObject::MinimumScrollOffset() const {
  ScrollableArea* area = GetScrollableAreaIfScrollable();
  if (!area)
    return gfx::Point();
  // TODO(crbug.com/1274078): Should this be converted to scroll position, or
  // should the result type be gfx::Vector2d?
  return gfx::PointAtOffsetFromOrigin(area->MinimumScrollOffsetInt());
}

gfx::Point AXObject::MaximumScrollOffset() const {
  ScrollableArea* area = GetScrollableAreaIfScrollable();
  if (!area)
    return gfx::Point();
  // TODO(crbug.com/1274078): Should this be converted to scroll position, or
  // should the result type be gfx::Vector2d?
  return gfx::PointAtOffsetFromOrigin(area->MaximumScrollOffsetInt());
}

void AXObject::SetScrollOffset(const gfx::Point& offset,
                               cc::ScrollSourceType source_type) const {
  ScrollableArea* area = GetScrollableAreaIfScrollable();
  if (!area)
    return;

  // TODO(bokan): This should potentially be a UserScroll.
  area->SetScrollOffset(ScrollOffset(offset.OffsetFromOrigin()),
                        mojom::blink::ScrollType::kProgrammatic, source_type);
}

void AXObject::Scroll(ax::mojom::blink::Action scroll_action,
                      cc::ScrollSourceType source_type) const {
  AXObject* offset_container = nullptr;
  gfx::RectF bounds;
  gfx::Transform container_transform;
  GetRelativeBounds(&offset_container, bounds, container_transform);
  if (bounds.IsEmpty())
    return;

  gfx::Point initial = GetScrollOffset();
  gfx::Point min = MinimumScrollOffset();
  gfx::Point max = MaximumScrollOffset();

  // TODO(anastasi): This 4/5ths came from the Android implementation, revisit
  // to find the appropriate modifier to keep enough context onscreen after
  // scrolling.
  int page_x = std::max(base::ClampRound<int>(bounds.width() * 4 / 5), 1);
  int page_y = std::max(base::ClampRound<int>(bounds.height() * 4 / 5), 1);

  // Forward/backward defaults to down/up unless it can only be scrolled
  // horizontally.
  if (scroll_action == ax::mojom::blink::Action::kScrollForward) {
    scroll_action = max.y() > min.y() ? ax::mojom::blink::Action::kScrollDown
                                      : ax::mojom::blink::Action::kScrollRight;
  } else if (scroll_action == ax::mojom::blink::Action::kScrollBackward) {
    scroll_action = max.y() > min.y() ? ax::mojom::blink::Action::kScrollUp
                                      : ax::mojom::blink::Action::kScrollLeft;
  }

  int x = initial.x();
  int y = initial.y();
  switch (scroll_action) {
    case ax::mojom::blink::Action::kScrollUp:
      if (initial.y() == min.y())
        return;
      y = std::max(initial.y() - page_y, min.y());
      break;
    case ax::mojom::blink::Action::kScrollDown:
      if (initial.y() == max.y())
        return;
      y = std::min(initial.y() + page_y, max.y());
      break;
    case ax::mojom::blink::Action::kScrollLeft:
      if (initial.x() == min.x())
        return;
      x = std::max(initial.x() - page_x, min.x());
      break;
    case ax::mojom::blink::Action::kScrollRight:
      if (initial.x() == max.x())
        return;
      x = std::min(initial.x() + page_x, max.x());
      break;
    default:
      NOTREACHED();
  }

  SetScrollOffset(gfx::Point(x, y), source_type);

  if (!RuntimeEnabledFeatures::
          SynthesizedKeyboardEventsForAccessibilityActionsEnabled())
    return;

  // There are no keys that produce scroll left/right, so we shouldn't
  // synthesize any keyboard events for these actions.
  if (scroll_action == ax::mojom::blink::Action::kScrollLeft ||
      scroll_action == ax::mojom::blink::Action::kScrollRight)
    return;

  LocalDOMWindow* local_dom_window = GetDocument()->domWindow();
  DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kRawKeyDown,
                        scroll_action);
  DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kKeyUp,
                        scroll_action);
}

bool AXObject::IsTableLikeRole() const {
  return ui::IsTableLike(RoleValue()) ||
         RoleValue() == ax::mojom::blink::Role::kLayoutTable;
}

bool AXObject::IsTableRowLikeRole() const {
  return ui::IsTableRow(RoleValue()) ||
         RoleValue() == ax::mojom::blink::Role::kLayoutTableRow;
}

bool AXObject::IsTableCellLikeRole() const {
  return ui::IsCellOrTableHeader(RoleValue()) ||
         RoleValue() == ax::mojom::blink::Role::kLayoutTableCell;
}

unsigned AXObject::ColumnCount() const {
  if (!IsTableLikeRole())
    return 0;

  unsigned max_column_count = 0;
  for (const auto& row : TableRowChildren()) {
    unsigned column_count = row->TableCellChildren().size();
    max_column_count = std::max(column_count, max_column_count);
  }

  return max_column_count;
}

unsigned AXObject::RowCount() const {
  if (!IsTableLikeRole())
    return 0;

  return TableRowChildren().size();
}

void AXObject::ColumnHeaders(AXObjectVector& headers) const {
  if (!IsTableLikeRole())
    return;

  for (const auto& row : TableRowChildren()) {
    for (const auto& cell : row->TableCellChildren()) {
      if (cell->RoleValue() == ax::mojom::blink::Role::kColumnHeader)
        headers.push_back(cell);
    }
  }
}

void AXObject::RowHeaders(AXObjectVector& headers) const {
  if (!IsTableLikeRole())
    return;

  for (const auto& row : TableRowChildren()) {
    for (const auto& cell : row->TableCellChildren()) {
      if (cell->RoleValue() == ax::mojom::blink::Role::kRowHeader)
        headers.push_back(cell);
    }
  }
}

AXObject* AXObject::CellForColumnAndRow(unsigned target_column_index,
                                        unsigned target_row_index) const {
  if (!IsTableLikeRole())
    return nullptr;

  // Note that this code is only triggered if this is not a LayoutTable,
  // i.e. it's an ARIA grid/table.
  //
  // TODO(dmazzoni): delete this code or rename it "for testing only"
  // since it's only needed for Blink web tests and not for production.
  unsigned row_index = 0;
  for (const auto& row : TableRowChildren()) {
    unsigned column_index = 0;
    for (const auto& cell : row->TableCellChildren()) {
      if (target_column_index == column_index && target_row_index == row_index)
        return cell.Get();
      column_index++;
    }
    row_index++;
  }

  return nullptr;
}

unsigned AXObject::ColumnIndex() const {
  return 0;
}

unsigned AXObject::RowIndex() const {
  return 0;
}

unsigned AXObject::ColumnSpan() const {
  return IsTableCellLikeRole() ? 1 : 0;
}

unsigned AXObject::RowSpan() const {
  return IsTableCellLikeRole() ? 1 : 0;
}

AXObject::AXObjectVector AXObject::TableRowChildren() const {
  AXObjectVector result;
  for (const auto& child : ChildrenIncludingIgnored()) {
    if (child->IsTableRowLikeRole())
      result.push_back(child);
    else if (child->RoleValue() == ax::mojom::blink::Role::kRowGroup)
      result.append_range(child->TableRowChildren());
  }
  return result;
}

AXObject::AXObjectVector AXObject::TableCellChildren() const {
  AXObjectVector result;
  for (const auto& child : ChildrenIncludingIgnored()) {
    if (child->IsTableCellLikeRole())
      result.push_back(child);
    else if (child->RoleValue() == ax::mojom::blink::Role::kGenericContainer)
      result.append_range(child->TableCellChildren());
  }
  return result;
}

// static
bool AXObject::IsNodeInCanvasSubtree(const Node* node) {
  if (!node) {
    return false;
  }
  if (const auto* element = DynamicTo<Element>(node)) {
    return element->HasInCanvasSubtreeStyle();
  }
  const Element* parent = FlatTreeTraversal::ParentElement(*node);
  const ComputedStyle* parent_style =
      parent ? parent->GetComputedStyle() : nullptr;
  return parent_style &&
         (parent_style->IsInCanvasSubtree() || IsA<HTMLCanvasElement>(parent));
}

// static
const Node* AXObject::GetParentNodeAcrossFrames(const Node* node) {
  if (!node) {
    return nullptr;
  }
  if (const Element* parent = FlatTreeTraversal::ParentElement(*node)) {
    return parent;
  }
  return node->GetDocument().LocalOwner();
}

// Elements under a <canvas content=drawable> should only have geometry/layout
// bounds in the accessibility tree if they or their nearest drawable ancestor
// has a set canvas element transform.
// TODO(crbug.com/532229486): This loop is iterating up the tree, and this
// should be optimized.
bool AXObject::IsInCanvasSubtreeWithoutCanvasTransform() const {
  const Node* node = GetNode();
  if (!IsNodeInCanvasSubtree(node)) {
    return false;
  }
  const Element* nearest_drawable = nullptr;
  const Node* curr = node;
  while (curr) {
    if (curr != node) {
      if (const auto* canvas = DynamicTo<HTMLCanvasElement>(curr)) {
        return canvas->IsContentDrawable() &&
               (!nearest_drawable || !nearest_drawable->GetCanvasTransform());
      }
    }
    if (const Element* curr_elem = DynamicTo<Element>(curr)) {
      if (!curr_elem->GetDocument().TopLayerElements().empty()) {
        if (const ComputedStyle* style = curr_elem->GetComputedStyle();
            style && style->IsRenderedInTopLayer(*curr_elem)) {
          // Top-layer elements escape any enclosing <canvas> in the same
          // document. Discard any drawable encountered inside the top-layer
          // subtree and jump to the enclosing frame owner (if any) so
          // top-layer elements inside an iframe under an outer <canvas> remain
          // governed by that outer <canvas>.
          nearest_drawable = nullptr;
          curr = curr_elem->GetDocument().LocalOwner();
          continue;
        }
      }
      if (!nearest_drawable && curr_elem->CanvasForDrawing()) {
        nearest_drawable = curr_elem;
      }
    }
    curr = GetParentNodeAcrossFrames(curr);
  }
  // Style can be stale (e.g., under a display-locked ancestor moved out of a
  // `<canvas>` subtree, or before style recalc), or the node escaped into the
  // top layer.
  return false;
}

void AXObject::GetRelativeBounds(AXObject** out_container,
                                 gfx::RectF& out_bounds_in_container,
                                 gfx::Transform& out_container_transform,
                                 bool* clips_children) const {
  *out_container = nullptr;
  out_bounds_in_container = gfx::RectF();
  out_container_transform.MakeIdentity();

  if (is_validation_message_) {
    // TODO(accessibility): Currently returns the bounds of the focused form
    // control. If this becomes an issue, return the bounds of the alert itself.
    if (clips_children) {
      *clips_children = false;
    }
    ListedElement* listed_element =
        RelatedValidationMessageFormControlIfVisible(AXObjectCache());
    if (!listed_element) {
      return;
    }
    HTMLElement& form_control = listed_element->ToHTMLElement();
    LayoutObject* layout_object = form_control.GetLayoutObject();
    if (!layout_object) {
      return;
    }
    *out_container = ParentObject();
    out_bounds_in_container =
        gfx::RectF(layout_object->AbsoluteBoundingBoxRect());
    return;
  }

  if (IsInCanvasSubtreeWithoutCanvasTransform()) {
    return;
  }

  // First check if it has explicit bounds, for example if this element is tied
  // to a canvas path. When explicit coordinates are provided, the ID of the
  // explicit container element that the coordinates are relative to must be
  // provided too.
  if (auto canvas_bounds =
          AXObjectCache().GetCanvasElementBounds(this->AXObjectID())) {
    *out_container = AXObjectCache().ObjectFromAXID(canvas_bounds->second);
    if (*out_container) {
      out_bounds_in_container = gfx::RectF(canvas_bounds->first);
      return;
    }
  }

  LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object)
    return;

  if (layout_object->IsFixedPositioned() ||
      layout_object->IsStickyPositioned()) {
    AXObjectCache().AddToFixedOrStickyNodeList(this);
  }

  if (clips_children) {
    if (IsA<Document>(GetNode())) {
      *clips_children = true;
    } else {
      *clips_children = layout_object->HasNonVisibleOverflow();
    }
  }

  if (IsA<Document>(GetNode())) {
    if (LocalFrameView* view = layout_object->GetFrame()->View()) {
      out_bounds_in_container.set_size(gfx::SizeF(view->Size()));

      // If it's a popup, account for the popup window's offset.
      auto& chrome_client = view->GetPage()->GetChromeClient();
      if (chrome_client.IsPopup()) {
        gfx::Rect frame_rect;
        LocalFrameView* reference_view =
            AXObjectCache().GetDocument().GetFrame()->View();
        Element* owner_element = chrome_client.GetPopupClientOwnerElement();
        LocalFrame* owner_frame = owner_element->GetDocument().GetFrame();
        gfx::Rect reference_frame_rect;
        if (RuntimeEnabledFeatures::AvoidEmbeddedContentViewLocationEnabled()) {
          frame_rect = view->FrameToScreen(gfx::Rect(view->Size()));
          if (owner_frame && owner_frame->View()) {
            reference_view = owner_frame->View();
          }
          reference_frame_rect =
              reference_view->FrameToScreen(gfx::Rect(reference_view->Size()));
        } else {
          frame_rect = view->FrameToScreen(view->DeprecatedFrameRect());
          reference_frame_rect = reference_view->FrameToScreen(
              reference_view->DeprecatedFrameRect());
          if (owner_frame) {
            gfx::Point origin(reference_frame_rect.origin());
            owner_frame->DeprecatedAdjustOffsetByAncestorFrames(&origin);
            reference_frame_rect.set_origin(origin);
          }
        }

        // Screen coordinates are in DIP without device scale factor applied.
        // Accessibility expects device scale factor applied here which is
        // unapplied at the destination AXTree.
        float scale_factor =
            view->GetPage()->GetChromeClient().WindowToViewportScalar(
                layout_object->GetFrame(), 1.0f);
        out_bounds_in_container.set_origin(gfx::PointF(
            scale_factor * (frame_rect.x() - reference_frame_rect.x()),
            scale_factor * (frame_rect.y() - reference_frame_rect.y())));
      }
    }
    return;
  }

  // First compute the container. The container must be an ancestor in the
  // accessibility tree, and its LayoutObject must be an ancestor in the layout
  // tree. Get the first such ancestor that's either scrollable or has a paint
  // layer.
  AXObject* container = ParentObjectUnignored();
  LayoutObject* container_layout_object = nullptr;
  if (layout_object->IsFixedPositioned()) {
    // If it's a fixed position element, the container should simply be the
    // root web area.
    container = AXObjectCache().Get(GetDocument());
  } else {
    while (container) {
      container_layout_object = container->GetLayoutObject();
      // If it's absolutely positioned, the container must be the nearest
      // positioned container, or the root.
      if (container_layout_object && container_layout_object->IsBox() &&
          (container_layout_object->HasLayer() ||
           container->IsScrollableContainer()) &&
          (!layout_object->IsAbsolutePositioned() ||
           IsA<LayoutView>(layout_object) ||
           container_layout_object->IsPositioned()) &&
          layout_object->IsDescendantOf(container_layout_object)) {
        break;
      }

      container = container->ParentObjectUnignored();
    }
  }

  if (!container)
    return;
  *out_container = container;
  out_bounds_in_container = LocalBoundingBoxRectForAccessibility();

  // Frames need to take their border and padding into account so the
  // child element's computed position will be correct.
  if (const auto* embedded_content =
          DynamicTo<LayoutEmbeddedContent>(layout_object)) {
    // ReplacedContentRect() can differ from the physical content box,
    // for example with object-fit and object-position.
    out_bounds_in_container =
        gfx::RectF(embedded_content->ReplacedContentRect());
  } else if (layout_object->IsBox() && layout_object->GetNode() &&
             layout_object->GetNode()->IsFrameOwnerElement()) {
    out_bounds_in_container =
        gfx::RectF(To<LayoutBox>(layout_object)->PhysicalContentBoxRect());
  }

  // If the container has a scroll offset, subtract that out because we want our
  // bounds to be relative to the *unscrolled* position of the container object.
  if (auto* scrollable_area = container->GetScrollableAreaIfScrollable())
    out_bounds_in_container.Offset(scrollable_area->GetScrollOffset());

  // Compute the transform between the container's coordinate space and this
  // object.
  gfx::Transform transform = layout_object->LocalToAncestorTransform(
      To<LayoutBoxModelObject>(container_layout_object));

  // If the transform is just a simple translation, apply that to the
  // bounding box, but if it's a non-trivial transformation like a rotation,
  // scaling, etc. then return the full matrix instead.
  if (transform.IsIdentityOr2dTranslation()) {
    out_bounds_in_container.Offset(transform.To2dTranslation());
  } else {
    out_container_transform = transform;
  }
}

gfx::RectF AXObject::LocalBoundingBoxRectForAccessibility() const {
  LayoutObject* layout_object = GetLayoutObject();
  if (!layout_object) {
    return gfx::RectF();
  }
  if (layout_object->IsText()) {
    if (!is_cached_local_bounding_box_valid_) {
      cached_local_bounding_box_ =
          layout_object->LocalBoundingBoxRectForAccessibility();
      is_cached_local_bounding_box_valid_ = true;
    }
    return cached_local_bounding_box_;
  }
  return layout_object->LocalBoundingBoxRectForAccessibility();
}

PhysicalRect AXObject::GetBoundsInFrameCoordinates() const {
  AXObject* container = nullptr;
  gfx::RectF bounds;
  gfx::Transform transform;
  GetRelativeBounds(&container, bounds, transform);
  gfx::RectF computed_bounds(0, 0, bounds.width(), bounds.height());
  while (container && container != this) {
    computed_bounds.Offset(bounds.x(), bounds.y());
    if (!container->IsWebArea()) {
      computed_bounds.Offset(-container->GetScrollOffset().x(),
                             -container->GetScrollOffset().y());
    }
    computed_bounds = transform.MapRect(computed_bounds);
    container->GetRelativeBounds(&container, bounds, transform);
  }
  return PhysicalRect::FastAndLossyFromRectF(computed_bounds);
}

void AXObject::UpdateStyleAndLayoutTreeForNode(Node& node) {
  // In most cases, UpdateAllLifecyclePhasesExceptPaint() is enough, but if
  // the action is part of a display locked node, that will not update the node
  // because it's not part of the layout update cycle yet. In that case, calling
  // UpdateStyleAndLayoutTreeForElement() is also necessary.
  if (const Element* element =
          FlatTreeTraversal::InclusiveParentElement(node)) {
    element->GetDocument().UpdateStyleAndLayoutTreeForElement(
        element, DocumentUpdateReason::kAccessibility);
  }
}

//
// Modify or take an action on an object.
//

bool AXObject::PerformAction(const ui::AXActionData& action_data) {
  Document* document = GetDocument();
  if (!document || !document->View()) {
    return false;
  }
  AXObjectCacheImpl& cache = AXObjectCache();
  Node* node = GetNode();
  if (!node) {
    node = GetClosestElement();
    if (!node) {
      return false;
    }
  }

  if (!::features::IsAccessibilityAsyncActionsEnabled() ||
      !AXPostLayoutCallbackQueue::IsFrameTreeLayoutClean(cache) ||
      document->NeedsLayoutTreeUpdateForNodeIncludingDisplayLocked(*node) ||
      cache.IsDirty()) {
    UpdateStyleAndLayoutTreeForNode(*node);
    cache.UpdateAXForAllDocuments();
  }

  // Updating style and layout for the node can cause it to gain layout,
  // detaching the original AXNodeObject to make room for a new one with layout.
  if (IsDetached()) {
    AXObject* new_object = cache.Get(node);
    return new_object ? new_object->PerformAction(action_data) : false;
  }

  switch (action_data.action) {
    case ax::mojom::blink::Action::kBlur:
      return OnNativeBlurAction();
    case ax::mojom::blink::Action::kClearAccessibilityFocus:
      return InternalClearAccessibilityFocusAction();
    case ax::mojom::blink::Action::kCollapse:
      return RequestCollapseAction();
    case ax::mojom::blink::Action::kDecrement:
      return RequestDecrementAction();
    case ax::mojom::blink::Action::kDoDefault:
      return RequestClickAction();
    case ax::mojom::blink::Action::kExpand:
      return RequestExpandAction();
    case ax::mojom::blink::Action::kFocus:
      return RequestFocusAction();
    case ax::mojom::blink::Action::kIncrement:
      return RequestIncrementAction();
    case ax::mojom::blink::Action::kLoadInlineTextBoxes: {
      const AXID ax_id = AXObjectID();
      LoadInlineTextBoxes();
      if (cache.CanProcessPostLayoutCallbacks()) {
        if (AXObject* obj = cache.ObjectFromAXID(ax_id);
            obj && obj->IsIncludedInTree()) {
          cache.AddEventToSerializationQueue(
              ui::AXEvent(ax_id, ax::mojom::blink::Event::kTreeChanged,
                          ax::mojom::blink::EventFrom::kAction,
                          ax::mojom::blink::Action::kLoadInlineTextBoxes),
              /*immediate_serialization=*/true);
        }
      }
      return true;
    }
    case ax::mojom::blink::Action::kReplaceRanges:
      return RequestReplaceRangesAction(action_data);
    case ax::mojom::blink::Action::kScrollToPoint:
      return RequestScrollToGlobalPointAction(action_data.target_point);
    case ax::mojom::blink::Action::kSetAccessibilityFocus:
      return InternalSetAccessibilityFocusAction();
    case ax::mojom::blink::Action::kSetScrollOffset:
      // TODO(crbug.com/414556050): Figure out if this can be called for
      // relative scrolls.
      SetScrollOffset(action_data.target_point,
                      cc::ScrollSourceType::kAbsoluteScroll);
      return true;
    case ax::mojom::blink::Action::kSetSequentialFocusNavigationStartingPoint:
      return RequestSetSequentialFocusNavigationStartingPointAction();
    case ax::mojom::blink::Action::kSetValue:
      return RequestSetValueAction(String::FromUtf8(action_data.value));
    case ax::mojom::blink::Action::kShowContextMenu:
      return RequestShowContextMenuAction();
    case ax::mojom::blink::Action::kScrollToMakeVisible: {
      mojom::blink::ScrollAlignment horizontal_scroll_alignment =
          ToBlinkScrollAlignment(action_data.horizontal_scroll_alignment,
                                 action_data.scroll_behavior);
      mojom::blink::ScrollAlignment vertical_scroll_alignment =
          ToBlinkScrollAlignment(action_data.vertical_scroll_alignment,
                                 action_data.scroll_behavior);
      if (action_data.target_rect) {
        return RequestScrollToMakeVisibleWithSubFocusAction(
            *action_data.target_rect, horizontal_scroll_alignment,
            vertical_scroll_alignment);
      }
      return RequestScrollToMakeVisibleAction(horizontal_scroll_alignment,
                                              vertical_scroll_alignment);
    }
    case ax::mojom::blink::Action::kScrollBackward:
    case ax::mojom::blink::Action::kScrollDown:
    case ax::mojom::blink::Action::kScrollForward:
    case ax::mojom::blink::Action::kScrollLeft:
    case ax::mojom::blink::Action::kScrollRight:
    case ax::mojom::blink::Action::kScrollUp:
      Scroll(action_data.action, cc::ScrollSourceType::kRelativeScroll);
      return true;
    case ax::mojom::blink::Action::kStitchChildTree:
      if (action_data.child_tree_id == ui::AXTreeIDUnknown()) {
        return false;  // No child tree ID provided.;
      }
      // This action can only be performed on elements, since only elements can
      // be parents of child trees. The closest example in HTML is an iframe,
      // but this action extends the same functionality to all HTML elements.
      if (!GetElement()) {
        return false;
      }
      SetChildTree(action_data.child_tree_id);
      return true;
    case ax::mojom::blink::Action::kShowTooltip:
      return RequestShowTooltipAction();
    case ax::mojom::blink::Action::kHideTooltip:
      return RequestHideTooltipAction();
    case ax::mojom::blink::Action::kAnnotatePageImages:
    case ax::mojom::blink::Action::kCopy:
    case ax::mojom::blink::Action::kCustomAction:
    case ax::mojom::blink::Action::kCut:
    case ax::mojom::blink::Action::kGetImageData:
    case ax::mojom::blink::Action::kGetTextLocation:
    case ax::mojom::blink::Action::kHitTest:
    case ax::mojom::blink::Action::kImeEnter:
    case ax::mojom::blink::Action::kInternalInvalidateTree:
    case ax::mojom::blink::Action::kNone:
    case ax::mojom::blink::Action::kPaste:
    case ax::mojom::blink::Action::kReplaceSelectedText:
    case ax::mojom::blink::Action::kSetSelection:
    case ax::mojom::blink::Action::kSignalEndOfTest:
    case ax::mojom::blink::Action::kResumeMedia:
    case ax::mojom::blink::Action::kStartDuckingMedia:
    case ax::mojom::blink::Action::kStopDuckingMedia:
    case ax::mojom::blink::Action::kSuspendMedia:
    case ax::mojom::blink::Action::kLongClick:
    case ax::mojom::blink::Action::kScrollToPositionAtRowColumn:
      return false;  // Handled in `RenderAccessibilityImpl`.
    case ax::mojom::blink::Action::kRequestLayoutBasedAction:
      use_layout_based_action_ = true;
      AXObjectCache().MarkAXObjectDirtyWithCleanLayout(this);
      return true;
  }
}

// TODO(crbug.com/369945541): remove these unnecessary methods.
bool AXObject::RequestDecrementAction() {
  return OnNativeDecrementAction();
}

bool AXObject::RequestClickAction() {
  return OnNativeClickAction();
}

bool AXObject::OnNativeClickAction() {
  Document* document = GetDocument();
  if (!document)
    return false;

  LocalFrame::NotifyUserActivation(
      document->GetFrame(),
      mojom::blink::UserActivationNotificationType::kInteraction);

  // Text elements activate IME on focus
  if (IsTextField()) {
    OnNativeFocusAction();
  }

  Element* element = GetClosestElement();

  if (element) {
    // Always set the sequential focus navigation starting point.
    // Even if this element isn't focusable, if you press "Tab" it will
    // start the search from this element.
    GetDocument()->SetSequentialFocusNavigationStartingPoint(element);

    // Explicitly focus the element if it's focusable but not currently
    // the focused element, to be consistent with
    // EventHandler::HandleMousePressEvent.
    if (element->IsFocusable(Element::UpdateBehavior::kNoneForAccessibility) &&
        !element->IsFocusedElementInDocument()) {
      Page* const page = GetDocument()->GetPage();
      if (page) {
        page->GetFocusController().SetFocusedElement(
            element, GetDocument()->GetFrame(),
            FocusParams(SelectionBehaviorOnFocus::kNone,
                        mojom::blink::FocusType::kMouse, nullptr));
      }
    }

    // For most elements, `AccessKeyAction()` triggers sending a simulated
    // click, including simulating the mousedown, mouseup, and click events.
    // For some elements (e.g. <option> inside <select>), `AccessKeyAction()`
    // has special handling that needs to be available to assistive tools.
    element->AccessKeyAction(SimulatedClickCreationScope::kFromAccessibility);
    return true;
  }

  if (CanSetFocusAttribute())
    return OnNativeFocusAction();

  return false;
}

bool AXObject::RequestFocusAction() {
  return OnNativeFocusAction();
}

bool AXObject::RequestIncrementAction() {
  return OnNativeIncrementAction();
}

bool AXObject::RequestScrollToGlobalPointAction(const gfx::Point& point) {
  return OnNativeScrollToGlobalPointAction(point);
}

AXObject* AXObject::GetTargetForScrollAction() {
  Document* document = GetDocument();
  if (!document) {
    return nullptr;
  }
  AXObjectCacheImpl& cache = AXObjectCache();
  Node* node = GetNode();
  if (!node) {
    node = GetClosestElement();
    if (!node) {
      return nullptr;
    }
  }

  UpdateStyleAndLayoutTreeForNode(*node);

  document->View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kAccessibility);

  // Updating style and layout for the node can cause it to gain layout,
  // detaching the original AXNodeObject to make room for a new one with layout.
  return IsDetached() ? cache.Get(node) : this;
}

bool AXObject::RequestScrollToMakeVisibleAction(
    mojom::blink::ScrollAlignment horizontal_scroll_alignment,
    mojom::blink::ScrollAlignment vertical_scroll_alignment) {
  AXObject* target = GetTargetForScrollAction();
  return target ? target->OnNativeScrollToMakeVisibleAction(
                      horizontal_scroll_alignment, vertical_scroll_alignment)
                : false;
}

bool AXObject::RequestScrollToMakeVisibleWithSubFocusAction(
    const gfx::Rect& target_rect,
    mojom::blink::ScrollAlignment horizontal_scroll_alignment,
    mojom::blink::ScrollAlignment vertical_scroll_alignment) {
  AXObject* target = GetTargetForScrollAction();
  return target ? target->OnNativeScrollToMakeVisibleWithSubFocusAction(
                      target_rect, horizontal_scroll_alignment,
                      vertical_scroll_alignment)
                : false;
}

bool AXObject::RequestSetSequentialFocusNavigationStartingPointAction() {
  return OnNativeSetSequentialFocusNavigationStartingPointAction();
}

bool AXObject::RequestSetValueAction(const String& value) {
  return OnNativeSetValueAction(value);
}

bool AXObject::RequestShowContextMenuAction() {
  return OnNativeShowContextMenuAction();
}

bool AXObject::RequestExpandAction() {
  if (ui::SupportsArrowKeysForExpandCollapse(RoleValue())) {
    return OnNativeKeyboardAction(ax::mojom::blink::Action::kExpand);
  }
  return RequestClickAction();
}

bool AXObject::RequestCollapseAction() {
  if (ui::SupportsArrowKeysForExpandCollapse(RoleValue())) {
    return OnNativeKeyboardAction(ax::mojom::blink::Action::kCollapse);
  }
  return RequestClickAction();
}

struct ReplaceRangeParams {
  DOMNodeId scope_node_id;
  CharacterRange character_range;
  std::string replacement_string;
};

bool AXObject::RequestReplaceRangesAction(const ui::AXActionData& action_data) {
  Document* document = GetDocument();
  if (!document) {
    return false;
  }

  if (!action_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kTextOperationStartAnchorIds) ||
      !action_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kTextOperationStartOffsets) ||
      !action_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kTextOperationEndAnchorIds) ||
      !action_data.HasIntListAttribute(
          ax::mojom::blink::IntListAttribute::kTextOperationEndOffsets) ||
      !action_data.HasStringListAttribute(
          ax::mojom::blink::StringListAttribute::
              kTextOperationReplacementStrings)) {
    return false;
  }

  base::span<const int32_t> start_anchor_ids = action_data.GetIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationStartAnchorIds);
  base::span<const int32_t> start_offsets = action_data.GetIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationStartOffsets);
  base::span<const int32_t> end_anchor_ids = action_data.GetIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationEndAnchorIds);
  base::span<const int32_t> end_offsets = action_data.GetIntListAttribute(
      ax::mojom::blink::IntListAttribute::kTextOperationEndOffsets);
  base::span<const std::string> replacement_strings =
      action_data.GetStringListAttribute(ax::mojom::blink::StringListAttribute::
                                             kTextOperationReplacementStrings);

  size_t size = replacement_strings.size();
  if (start_anchor_ids.size() != size || end_anchor_ids.size() != size ||
      start_offsets.size() != size || end_offsets.size() != size) {
    return false;
  }

  // Convert all the AXPosition-based replacement ranges into character ranges
  // relative to the first position within their editable container. This
  // enables a more reliable batch of replacements since the node referenced in
  // the AXPosition may be orphaned after we perform a replacement.
  Vector<ReplaceRangeParams> replace_ranges_params;
  for (size_t i = 0; i < size; ++i) {
    AXObject* start_anchor =
        AXObjectCache().ObjectFromAXID(start_anchor_ids[i]);
    AXObject* end_anchor = AXObjectCache().ObjectFromAXID(end_anchor_ids[i]);

    if (!start_anchor || !end_anchor) {
      continue;
    }

    AXObject* text_field_ancestor = start_anchor->GetTextFieldAncestor();
    AXObject* end_text_field_ancestor = end_anchor->GetTextFieldAncestor();

    // Ensuring that the range is contained in same editable field.
    if (!text_field_ancestor ||
        text_field_ancestor != end_text_field_ancestor) {
      continue;
    }

    Node* scope_node = text_field_ancestor->GetNode();
    if (!scope_node) {
      continue;
    }

    if (auto* text_control = DynamicTo<TextControlElement>(scope_node)) {
      // Use the inner editor element as the scope for <input> and <textarea>.
      scope_node = text_control->InnerEditorElement();
      if (!scope_node) {
        continue;
      }
    }

    AXPosition start_position =
        AXPosition::CreatePositionInTextObject(*start_anchor, start_offsets[i]);
    AXPosition end_position =
        AXPosition::CreatePositionInTextObject(*end_anchor, end_offsets[i]);

    if (!start_position.IsValid() || !end_position.IsValid()) {
      continue;
    }

    if (end_position < start_position) {
      std::swap(start_position, end_position);
    }

    const EphemeralRange scope = EphemeralRange::RangeOfContents(*scope_node);
    const EphemeralRange replacement_range = EphemeralRange(
        start_position.ToPosition(AXPositionAdjustmentBehavior::kMoveRight),
        end_position.ToPosition(AXPositionAdjustmentBehavior::kMoveLeft));

    CharacterRange char_range =
        CharacterRangeMapper::CreateCharacterRange(scope, replacement_range);

    replace_ranges_params.push_back(ReplaceRangeParams{
        scope_node->GetDomNodeId(),
        char_range,
        replacement_strings[i],
    });
  }

  // Use the characters ranges constructed above along with their editable
  // container node to reconstruct the appropriate Positions for selecting
  // the replacement range.
  for (auto& params : replace_ranges_params) {
    Node* scope_node = Node::FromDomNodeId(params.scope_node_id);
    if (!scope_node) {
      continue;
    }

    const EphemeralRange scope = EphemeralRange::RangeOfContents(*scope_node);
    const EphemeralRange replacement_range =
        CharacterRangeMapper::ResolveCharacterRange(scope,
                                                    params.character_range);

    const Position start_position = replacement_range.StartPosition();
    const Position end_position = replacement_range.EndPosition();
    if (!start_position || !end_position) {
      continue;
    }

    LocalFrame* frame = document->GetFrame();
    if (!frame) {
      return false;
    }

    const SelectionInDomTree selection = SelectionInDomTree::Builder()
                                             .Collapse(start_position)
                                             .Extend(end_position)
                                             .Build();

    const SetSelectionOptions options =
        SetSelectionOptions::Builder()
            .SetIsDirectional(true)
            .SetShouldCloseTyping(true)
            .SetShouldClearTypingStyle(true)
            .SetSetSelectionBy(SetSelectionBy::kUser)
            .Build();

    FrameSelection& frame_selection = frame->Selection();
    frame_selection.SetSelectionForAccessibility(selection, options);
    InsertTextAndSendInputEventsOfTypeInsertReplacementText(
        *frame, String::FromUtf8(params.replacement_string));
  }

  return true;
}

bool AXObject::RequestShowTooltipAction() {
  Element* element = GetElement();
  if (!element) {
    return false;
  }

  Document* document = GetDocument();
  if (!document || !document->GetFrame() || !document->GetPage()) {
    return false;
  }

  // Fetch the tooltip text matching Blink's standard fallback order.
  String tooltip_text = element->title();
  if (tooltip_text.IsNull()) {
    tooltip_text = element->DefaultToolTip();
  }

  if (tooltip_text.empty()) {
    return false;
  }

  LayoutObject* layout_object = element->GetLayoutObject();
  if (!layout_object) {
    return false;
  }

  // Trigger the tooltip via ChromeClient, anchoring it to the element's bounds.
  TextDirection tooltip_direction = layout_object->Style().Direction();
  document->GetPage()->GetChromeClient().UpdateTooltipFromKeyboard(
      *document->GetFrame(), tooltip_text, tooltip_direction,
      element->BoundsInWidget());
  return true;
}

bool AXObject::RequestHideTooltipAction() {
  Document* document = GetDocument();
  if (!document || !document->GetFrame() || !document->GetPage()) {
    return false;
  }

  document->GetPage()->GetChromeClient().ClearKeyboardTriggeredTooltip(
      *document->GetFrame());
  return true;
}

bool AXObject::OnNativeKeyboardAction(const ax::mojom::Action action) {
  LocalDOMWindow* local_dom_window = GetDocument()->domWindow();

  DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kRawKeyDown,
                        action);
  DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kKeyUp, action);

  return true;
}

bool AXObject::InternalSetAccessibilityFocusAction() {
  AXObjectCacheImpl& cache = AXObjectCache();
  cache.UpdateAccessibilityFocus(AXObjectID());
  return false;
}

bool AXObject::InternalClearAccessibilityFocusAction() {
  AXObjectCacheImpl& cache = AXObjectCache();
  cache.UpdateAccessibilityFocus(ui::AXNodeData::kInvalidAXID);
  return false;
}

LayoutObject* AXObject::GetLayoutObjectForNativeScrollAction() const {
  Node* node = GetNode();
  if (!node || !node->isConnected()) {
    return nullptr;
  }

  // Node might not have a LayoutObject due to the fact that it is in a locked
  // subtree. Force the update to create the LayoutObject (and update position
  // information) for this node.
  GetDocument()->UpdateStyleAndLayoutForNode(
      node, DocumentUpdateReason::kDisplayLock);
  return node->GetLayoutObject();
}

void AXObject::DispatchKeyboardEvent(LocalDOMWindow* local_dom_window,
                                     WebInputEvent::Type type,
                                     ax::mojom::blink::Action action) const {
  blink::WebKeyboardEvent key(type,
                              blink::WebInputEvent::Modifiers::kNoModifiers,
                              base::TimeTicks::Now());
  switch (action) {
    case ax::mojom::blink::Action::kExpand:
      DCHECK(ui::SupportsArrowKeysForExpandCollapse(RoleValue()));
      key.dom_key = ui::DomKey::ARROW_RIGHT;
      key.dom_code = static_cast<int>(ui::DomCode::ARROW_RIGHT);
      key.native_key_code = key.windows_key_code = blink::VKEY_RIGHT;
      break;
    case ax::mojom::blink::Action::kCollapse:
      DCHECK(ui::SupportsArrowKeysForExpandCollapse(RoleValue()));
      key.dom_key = ui::DomKey::ARROW_LEFT;
      key.dom_code = static_cast<int>(ui::DomCode::ARROW_LEFT);
      key.native_key_code = key.windows_key_code = blink::VKEY_LEFT;
      break;
    case ax::mojom::blink::Action::kShowContextMenu:
      key.dom_key = ui::DomKey::CONTEXT_MENU;
      key.dom_code = static_cast<int>(ui::DomCode::CONTEXT_MENU);
      key.native_key_code = key.windows_key_code = blink::VKEY_APPS;
      break;
    case ax::mojom::blink::Action::kScrollUp:
      key.dom_key = ui::DomKey::PAGE_UP;
      key.dom_code = static_cast<int>(ui::DomCode::PAGE_UP);
      key.native_key_code = key.windows_key_code = blink::VKEY_PRIOR;
      break;
    case ax::mojom::blink::Action::kScrollDown:
      key.dom_key = ui::DomKey::PAGE_DOWN;
      key.dom_code = static_cast<int>(ui::DomCode::PAGE_DOWN);
      key.native_key_code = key.windows_key_code = blink::VKEY_NEXT;
      break;
    default:
      NOTREACHED();
  }
  GetNode()->DispatchEvent(
      *blink::KeyboardEvent::Create(key, local_dom_window, true));
}

void AXObject::ScrollLayoutObjectRectToVisible(
    const LayoutObject& target_layout_object,
    const PhysicalRect& absolute_target_rect,
    mojom::blink::ScrollAlignment horizontal_scroll_alignment,
    mojom::blink::ScrollAlignment vertical_scroll_alignment) const {
  const LayoutObject* layout_object = &target_layout_object;
  // To scroll an element into view, we don't scroll the element itself
  // unless it is the document scrolling element.
  // TODO(crbug.com/401443093): Consider moving this logic further down
  // affecting focus and scrollIntoView calls as well.
  if (const LayoutObject* container = layout_object->Container()) {
    layout_object = container;
  }
  scroll_into_view_util::ScrollRectToVisible(
      *layout_object, absolute_target_rect,
      scroll_into_view_util::CreateScrollIntoViewParams(
          horizontal_scroll_alignment, vertical_scroll_alignment,
          mojom::blink::ScrollType::kProgrammatic,
          false /* make_visible_in_visual_viewport */,
          mojom::blink::ScrollBehavior::kAuto));
  AXObjectCache().PostNotification(GetDocument(),
                                   ax::mojom::blink::Event::kLocationChanged);
}

bool AXObject::OnNativeScrollToMakeVisibleAction(
    mojom::blink::ScrollAlignment horizontal_scroll_alignment,
    mojom::blink::ScrollAlignment vertical_scroll_alignment) const {
  const LayoutObject* layout_object = GetLayoutObjectForNativeScrollAction();
  if (!layout_object) {
    return false;
  }
  ScrollLayoutObjectRectToVisible(
      *layout_object, PhysicalRect(layout_object->AbsoluteBoundingBoxRect()),
      horizontal_scroll_alignment, vertical_scroll_alignment);
  return true;
}

bool AXObject::OnNativeScrollToMakeVisibleWithSubFocusAction(
    const gfx::Rect& target_rect,
    mojom::blink::ScrollAlignment horizontal_scroll_alignment,
    mojom::blink::ScrollAlignment vertical_scroll_alignment) const {
  const LayoutObject* layout_object = GetLayoutObjectForNativeScrollAction();
  if (!layout_object) {
    return false;
  }

  PhysicalRect local_target_rect(target_rect);
  local_target_rect.offset += PhysicalOffset::FromPointFRound(
      layout_object->LocalBoundingBoxRectForAccessibility().origin());
  ScrollLayoutObjectRectToVisible(
      *layout_object, layout_object->LocalToAbsoluteRect(local_target_rect),
      horizontal_scroll_alignment, vertical_scroll_alignment);
  return true;
}

bool AXObject::OnNativeScrollToGlobalPointAction(
    const gfx::Point& global_point) const {
  LayoutObject* layout_object = GetLayoutObjectForNativeScrollAction();
  if (!layout_object)
    return false;

  PhysicalRect target_rect(layout_object->AbsoluteBoundingBoxRect());
  target_rect.Move(-PhysicalOffset(global_point));
  scroll_into_view_util::ScrollRectToVisible(
      *layout_object, target_rect,
      scroll_into_view_util::CreateScrollIntoViewParams(
          ScrollAlignment::LeftAlways(), ScrollAlignment::TopAlways(),
          mojom::blink::ScrollType::kProgrammatic, false,
          mojom::blink::ScrollBehavior::kAuto));
  AXObjectCache().PostNotification(GetDocument(),
                                   ax::mojom::blink::Event::kLocationChanged);
  return true;
}

bool AXObject::OnNativeSetSequentialFocusNavigationStartingPointAction() {
  // Call it on the nearest ancestor that overrides this with a specific
  // implementation.
  if (ParentObject()) {
    return ParentObject()
        ->OnNativeSetSequentialFocusNavigationStartingPointAction();
  }
  return false;
}

bool AXObject::OnNativeDecrementAction() {
  return false;
}

bool AXObject::OnNativeBlurAction() {
  return false;
}

bool AXObject::OnNativeFocusAction() {
  return false;
}

bool AXObject::OnNativeIncrementAction() {
  return false;
}

bool AXObject::OnNativeSetValueAction(const String&) {
  return false;
}

bool AXObject::OnNativeShowContextMenuAction() {
  Element* element = GetElement();
  if (!element)
    element = ParentObject() ? ParentObject()->GetElement() : nullptr;
  if (!element)
    return false;

  Document* document = GetDocument();
  if (!document || !document->GetFrame())
    return false;

  LocalDOMWindow* local_dom_window = GetDocument()->domWindow();
  if (RuntimeEnabledFeatures::
          SynthesizedKeyboardEventsForAccessibilityActionsEnabled()) {
    // To make less evident that the events are synthesized, we have to emit
    // them in this order: 1) keydown. 2) contextmenu. 3) keyup.
    DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kRawKeyDown,
                          ax::mojom::blink::Action::kShowContextMenu);
  }

  ContextMenuAllowedScope scope;
  WebInputEventResult result =
      document->GetFrame()->GetEventHandler().ShowNonLocatedContextMenu(
          element, ui::mojom::blink::MenuSourceType::kKeyboard);

  // The node may have ceased to exist due to the event handler actions, so we
  // check its detached state. We also check the result of the contextMenu
  // event: if it was consumed by the system, executing the default action, we
  // don't synthesize the keyup event because it would not be produced normally;
  // the system context menu captures it and never reaches the DOM.
  if (!IsDetached() && result != WebInputEventResult::kHandledSystem &&
      RuntimeEnabledFeatures::
          SynthesizedKeyboardEventsForAccessibilityActionsEnabled()) {
    DispatchKeyboardEvent(local_dom_window, WebInputEvent::Type::kKeyUp,
                          ax::mojom::blink::Action::kShowContextMenu);
  }

  return true;
}

// static
bool AXObject::IsFrame(const Node* node) {
  auto* frame_owner = DynamicTo<HTMLFrameOwnerElement>(node);
  if (!frame_owner)
    return false;
  switch (frame_owner->OwnerType()) {
    case FrameOwnerElementType::kIframe:
    case FrameOwnerElementType::kFrame:
    case FrameOwnerElementType::kFencedframe:
    case FrameOwnerElementType::kPersistentwidget:
      return true;
    case FrameOwnerElementType::kObject:
    case FrameOwnerElementType::kEmbed:
    case FrameOwnerElementType::kNone:
      return false;
  }
}

// static
bool AXObject::HasARIAOwns(Element* element) {
  if (!element)
    return false;

  // A LayoutObject is not required: this must also return true for invisible
  // elements so that they are included in the tree and their aria-owns
  // bookkeeping can be set up and torn down. Note that an owner that is hidden
  // from all users does not actually get to own anything, per
  // AXRelationCache::IsValidOwner().

  const AtomicString& aria_owns =
      AriaAttribute(*element, html_names::kAriaOwnsAttr);

  // TODO(accessibility): do we need to check !AriaOwnsElements.empty() ? Is
  // that fundamentally different from HasExplicitlySetAttrAssociatedElements()?
  return !aria_owns.empty() || element->HasExplicitlySetAttrAssociatedElements(
                                   html_names::kAriaOwnsAttr);
}

// static
ax::mojom::blink::Role AXObject::FirstValidRoleInRoleString(
    const String& value,
    bool ignore_form_and_region) {
  DCHECK(!value.empty());

  Vector<String> role_vector =
      value.SimplifyWhiteSpace().SplitSkippingEmpty(' ');
  for (const auto& child : role_vector) {
    ax::mojom::blink::Role role =
        AriaRoleToInternalRole(AtomicString(child.ToAsciiLower()));
    if (role == ax::mojom::blink::Role::kUnknown ||
        (ignore_form_and_region && (role == ax::mojom::blink::Role::kForm ||
                                    role == ax::mojom::blink::Role::kRegion))) {
      continue;
    }
    return role;
  }

  return ax::mojom::blink::Role::kUnknown;
}

bool AXObject::SupportsNameFromContents(bool recursive,
                                        bool consider_focus) const {
  // ARIA 1.1, section 5.2.7.5.

  // Handle special cases that need custom logic before checking the spec
  switch (RoleValue()) {
    // ARIA spec says to compute "name from content" on role="row" at
    // https://w3c.github.io/aria/#row.
    // However, for performance reasons we only do it if the row is the
    // descendant of a grid/treegrid.
    case ax::mojom::blink::Role::kRow: {
      if (GetDocument() == AXObjectCache().GetPopupDocumentIfShowing()) {
        // role="row" is used in date pickers, but rows are not focusable
        // there and don't need a name. If we do decide to use focusable
        // rows in built-in HTML the name should be set manually, e.g. via
        // aria-label, as the name-from-contents algorithm often leads to
        // overly verbose names for rows.
        return false;
      }
      // Check for relevant ancestor.
      AXObject* ancestor = ParentObjectUnignored();
      while (ancestor) {
        // If in a grid/treegrid that's after a combobox textfield using
        // aria-activedescendant, then consider the row focusable.
        if (ancestor->RoleValue() == ax::mojom::blink::Role::kGrid ||
            ancestor->RoleValue() == ax::mojom::blink::Role::kTreeGrid) {
          return true;
        }
        if (ancestor->RoleValue() !=
                ax::mojom::blink::Role::kGenericContainer &&
            ancestor->RoleValue() != ax::mojom::blink::Role::kNone &&
            ancestor->RoleValue() != ax::mojom::blink::Role::kGroup &&
            ancestor->RoleValue() != ax::mojom::blink::Role::kRowGroup) {
          // Any other role other than those that are neutral in a [tree]grid,
          // indicate that we are not in a [tree]grid.
          return false;
        }
        ancestor = ancestor->ParentObjectUnignored();
      }
      return false;
    }
    default:
      break;
  }

  // TODO(crbug.com/350528330): The ARIA spec says name from: prohibited on the
  // term role, but that breaks DumpAccessibilityTreeTest.AccessibilityAriaTerm.
  // When removing this, also remove the paired kTerm kContents bypass in
  // SimplifyName().
  if (RoleValue() == ax::mojom::blink::Role::kTerm) {
    return true;
  }

  // TODO(accessibility): The ARIA spec says name from: author on the math
  // role, but that breaks DumpAccessibilityTreeTest.AccessibilityAriaMath.
  if (RoleValue() == ax::mojom::blink::Role::kMath) {
    return true;
  }

  // MenuListOption elements with one text child use
  // HTMLOptionElement::DisplayLabel() in NativeTextAlternative(), which already
  // adds a "contents" name source. Return false here to prevent adding a
  // duplicate "contents" name source later.
  if (RoleValue() == ax::mojom::blink::Role::kMenuListOption) {
    return !GetElement()->HasOneTextChild();
  }

  if (RoleValue() == ax::mojom::blink::Role::kComment) {
    // TODO(https://crbug.com/599486986): The spec says name from: contents.
#if BUILDFLAG(IS_ANDROID)
    if (::features::
            IsAccessibilityMapToNewEditorialAnnotationsClassNamesEnabled()) {
      return true;
    }
#endif
  }

  // Check if the ARIA role supports name from contents according to the spec.
  if (RoleSupportsNameFromContents(RoleValue())) {
    return true;
  }

  // Handle non-ARIA Blink-specific roles that support name from contents
  switch (RoleValue()) {
    case ax::mojom::blink::Role::kDisclosureTriangle:
    case ax::mojom::blink::Role::kDisclosureTriangleGrouped:
    case ax::mojom::blink::Role::kLayoutTableCell:
    case ax::mojom::blink::Role::kLineBreak:
    case ax::mojom::blink::Role::kListMarker:
    case ax::mojom::blink::Role::kStaticText:
      return true;

    // ----- Non-ARIA Blink-specific roles without name from contents -------
    case ax::mojom::blink::Role::kAudio:
    case ax::mojom::blink::Role::kColorWell:
    case ax::mojom::blink::Role::kDate:
    case ax::mojom::blink::Role::kDateTime:
    case ax::mojom::blink::Role::kEmbeddedObject:
    case ax::mojom::blink::Role::kIframePresentational:
    case ax::mojom::blink::Role::kIframe:
    case ax::mojom::blink::Role::kInputTime:
    case ax::mojom::blink::Role::kMathMLFraction:
    case ax::mojom::blink::Role::kMathMLIdentifier:
    case ax::mojom::blink::Role::kMathMLMath:
    case ax::mojom::blink::Role::kMathMLMultiscripts:
    case ax::mojom::blink::Role::kMathMLNoneScript:
    case ax::mojom::blink::Role::kMathMLNumber:
    case ax::mojom::blink::Role::kMathMLOperator:
    case ax::mojom::blink::Role::kMathMLOver:
    case ax::mojom::blink::Role::kMathMLPrescriptDelimiter:
    case ax::mojom::blink::Role::kMathMLRoot:
    case ax::mojom::blink::Role::kMathMLRow:
    case ax::mojom::blink::Role::kMathMLSquareRoot:
    case ax::mojom::blink::Role::kMathMLStringLiteral:
    case ax::mojom::blink::Role::kMathMLSub:
    case ax::mojom::blink::Role::kMathMLSubSup:
    case ax::mojom::blink::Role::kMathMLSup:
    case ax::mojom::blink::Role::kMathMLTable:
    case ax::mojom::blink::Role::kMathMLTableCell:
    case ax::mojom::blink::Role::kMathMLTableRow:
    case ax::mojom::blink::Role::kMathMLText:
    case ax::mojom::blink::Role::kMathMLUnder:
    case ax::mojom::blink::Role::kMathMLUnderOver:
    case ax::mojom::blink::Role::kMenuListPopup:
    case ax::mojom::blink::Role::kPluginObject:
    case ax::mojom::blink::Role::kRootWebArea:
    case ax::mojom::blink::Role::kScrollView:
    case ax::mojom::blink::Role::kVideo:
      return false;

    case ax::mojom::blink::Role::kDescriptionList:
      // Description lists are name-from-author, but their contents can
      // contribute to an ancestor's name.
      return recursive;

    // Lists are name-from-author. Their contents may contribute when computing
    // an ancestor's name, but focusing a list must not promote all descendant
    // text to the list's own name.
    case ax::mojom::blink::Role::kList:
      return recursive;

    // ----- Conditional: contribute to ancestor only, unless focusable -------
    // Some objects can contribute their contents to ancestor names, but
    // only have their own name if they are focusable
    case ax::mojom::blink::Role::kGroup:
      // When kAXObjectSupportsNameFromAddressContents is enabled, address tags
      // are allowed to contribute to their ancestors' accessible names
      // (https://www.w3.org/TR/html-aria/#docconformance). All other Group
      // objects should return false for now.
      // TODO(crbug.com/443106926): investigate whether other Group objects
      // should be eligible in the future.
      if (GetNode()) {
        if (!GetNode()->HasTagName(html_names::kAddressTag) &&
            !IsA<SVGForeignObjectElement>(GetNode()) &&
            !GetNode()->IsSVGElement()) {
          return false;
        }
      } else if (!GetLayoutObject() ||
                 !GetLayoutObject()->IsSVGForeignObject()) {
        return false;
      }
      [[fallthrough]];
    case ax::mojom::blink::Role::kGenericContainer:
      if (IsA<HTMLBodyElement>(GetNode()) ||
          GetNode() == GetDocument()->documentElement()) {
        return false;
      }
      [[fallthrough]];
    case ax::mojom::blink::Role::kAbbr:
    case ax::mojom::blink::Role::kCanvas:
    case ax::mojom::blink::Role::kCaption:
    case ax::mojom::blink::Role::kCode:
    case ax::mojom::blink::Role::kContentDeletion:
    case ax::mojom::blink::Role::kContentInsertion:
    case ax::mojom::blink::Role::kDefinition:
    case ax::mojom::blink::Role::kDetails:
    case ax::mojom::blink::Role::kEmphasis:
    case ax::mojom::blink::Role::kFigcaption:
    case ax::mojom::blink::Role::kFooter:
    case ax::mojom::blink::Role::kInlineTextBox:
    case ax::mojom::blink::Role::kLabelText:
    case ax::mojom::blink::Role::kLayoutTable:
    case ax::mojom::blink::Role::kLayoutTableRow:
    case ax::mojom::blink::Role::kLegend:
    case ax::mojom::blink::Role::kListItem:
    case ax::mojom::blink::Role::kMark:
    case ax::mojom::blink::Role::kNone:
    case ax::mojom::blink::Role::kParagraph:
    case ax::mojom::blink::Role::kRegion:
    case ax::mojom::blink::Role::kRuby:
    case ax::mojom::blink::Role::kSection:
    case ax::mojom::blink::Role::kSectionWithoutName:
    case ax::mojom::blink::Role::kStrong:
    case ax::mojom::blink::Role::kSubscript:
    case ax::mojom::blink::Role::kSuperscript:
    case ax::mojom::blink::Role::kSvgRoot:
    case ax::mojom::blink::Role::kTime: {
      // Usually these items don't have a name, but Blink provides one if they
      // are tabbable, as a repair, so that if a user navigates to one, screen
      // reader users have enough context to understand where they landed.
      if (recursive) {
        // Use contents if part of a recursive name computation. This doesn't
        // affect the final serialized name for this object, but it allows it
        // to contribute to an ancestor name.
        return true;
      }
      if (!GetElement() || GetElement()->IsInUserAgentShadowRoot()) {
        // Built-in UI must have correct accessibility without needing repairs.
        return false;
      }
      if (IsEditable() ||
          ElementFromAttributeOrInternals(
              GetElement(), html_names::kAriaActivedescendantAttr)) {
        // Handle exceptions:
        // 1.Elements with contenteditable, where using the contents as a name
        //   would cause them to be double-announced.
        // 2.Containers with aria-activedescendant, where the focus is being
        //   forwarded somewhere else.
        return false;
      }
      // Don't repair name from contents to focusable elements unless
      // focused, because providing a repaired accessible name
      // often leads to redundant verbalizations.
      bool result = consider_focus && IsFocused();
#if DCHECK_IS_ON()
      // TODO(crbug.com/350528330): Add this check and address focusable
      // UI elements that are missing a role, or using an improper role.
      // DCHECK(!result || !AXObjectCache().IsInternalUICheckerOn(*this))
      //     << "A focusable node lacked proper accessibility markup, "
      //        "causing a repair situation:"
      //     << "\n* Is name prohibited: " << IsNameProhibited()
      //     << "\n* Role: " << RoleValue()
      //     << "\n* URL: " << GetDocument()->Url()
      //     << "\n* Outer html: " << GetElement()->outerHTML()
      //     << "\n* AXObject ancestry:\n"
      //     << ParentChainToStringHelper(this);
#endif
      return result;
    }

    case ax::mojom::blink::Role::kRubyAnnotation:
      // Ruby annotations are removed from accessible names and instead used
      // as a description of the parent Role::kRuby object. The benefit is that
      // announcement of the description can be toggled on/off per user choice.
      // In this way, ruby annotations are treated like other annotations, e.g.
      // <mark aria-description="annotation">base text</mark>.
      // In order to achieve the above:
      // * When recursive is true:
      //   Return false, so that the ruby annotation text does not contribute to
      //   the name of the parent Role::kRuby, since it will also be in the
      //   description of that object.
      // * When recursive is false:
      //   Return true, so that text is generated for the object. This text will
      //   be assigned as the description of he parent Role::kRuby object.
      return !recursive;

    case ax::mojom::blink::Role::kCaret:
    case ax::mojom::blink::Role::kClient:
    case ax::mojom::blink::Role::kColumn:
    case ax::mojom::blink::Role::kDescriptionListTermDeprecated:
    case ax::mojom::blink::Role::kDesktop:
    case ax::mojom::blink::Role::kDescriptionListDetailDeprecated:
    case ax::mojom::blink::Role::kDirectoryDeprecated:
    case ax::mojom::blink::Role::kKeyboard:
    case ax::mojom::blink::Role::kImeCandidate:
    case ax::mojom::blink::Role::kMenuItemSeparator:
    case ax::mojom::blink::Role::kListGrid:
    case ax::mojom::blink::Role::kPane:
    case ax::mojom::blink::Role::kPdfActionableHighlight:
    case ax::mojom::blink::Role::kPdfRoot:
    case ax::mojom::blink::Role::kPreDeprecated:
    case ax::mojom::blink::Role::kPortalDeprecated:
    case ax::mojom::blink::Role::kTableHeaderContainer:
    case ax::mojom::blink::Role::kTitleBar:
    case ax::mojom::blink::Role::kUnknown:
    case ax::mojom::blink::Role::kWebView:
    case ax::mojom::blink::Role::kWindow:
      NOTREACHED() << "Role shouldn't occur in Blink: " << this;

    default:
      // All other roles are handled by RoleSupportsNameFromContents() above
      return false;
  }
}

bool AXObject::SupportsARIAReadOnly() const {
  // Ignore the readonly state if the element is set to contenteditable and
  // aria-readonly="true" according to the HTML-AAM specification.
  if (HasContentEditableAttributeSet()) {
    return false;
  }

  if (ui::IsReadOnlySupported(RoleValue()))
    return true;

  if (ui::IsCellOrTableHeader(RoleValue())) {
    // For cells and row/column headers, readonly is supported within a grid.
    AncestorsIterator ancestor =
        std::ranges::find_if(UnignoredAncestorsBegin(), UnignoredAncestorsEnd(),
                             &AXObject::IsTableLikeRole);
    return ancestor.current_ &&
           (ancestor.current_->RoleValue() == ax::mojom::blink::Role::kGrid ||
            ancestor.current_->RoleValue() ==
                ax::mojom::blink::Role::kTreeGrid);
  }

  return false;
}

bool AXObject::SupportsARIARequired() const {
  if (RoleSupportsAriaAttribute(RoleValue(), html_names::kAriaRequiredAttr)) {
    return true;
  }

  // TODO(accessibility): The ARIA spec says `aria-required` is supported on
  // radiogroup, not individual radio buttons. However, the
  // `aria-required-changed.html` test uses `aria-required` directly on a radio
  // button and expects it to be supported.
  // See https://github.com/w3c/aria/issues/2669.
  return RoleValue() == ax::mojom::blink::Role::kRadioButton;
}

bool AXObject::SupportsRequired() const {
  if (auto* form_control = DynamicTo<HTMLFormControlElement>(GetNode());
      form_control && form_control->SupportsRequired()) {
    return true;
  }

  return SupportsARIARequired();
}

ax::mojom::blink::Role AXObject::ButtonRoleType() const {
  // If aria-pressed is present, then it should be exposed as a toggle button.
  // http://www.w3.org/TR/wai-aria/states_and_properties#aria-pressed
  if (AriaTokenAttribute(html_names::kAriaPressedAttr)) {
    return ax::mojom::blink::Role::kToggleButton;
  }

  // If aria-haspopup is present and is not "dialog", expose as a popup button,
  // which is exposed in MSAA/IA2 with a role of button menu. Note that this is
  // not done for dialog because screen readers use the button menu role as a
  // tip to turn off the virtual buffer mode.
  // Here is the GitHub issue -- ARIA WG is working to update the spec to match.
  if (HasPopup() != ax::mojom::blink::HasPopup::kFalse &&
      HasPopup() != ax::mojom::blink::HasPopup::kDialog) {
    return ax::mojom::blink::Role::kPopUpButton;
  }

  return ax::mojom::blink::Role::kButton;
}

// static
const AtomicString& AXObject::AriaRoleName(ax::mojom::blink::Role role) {
  return InternalRoleToAriaRole(role);
}

const String AXObject::InternalRoleName(ax::mojom::blink::Role role) {
  std::ostringstream role_name;
  role_name << role;
  // Convert from std::ostringstream to std::string, while removing "k" prefix.
  // For example, kStaticText becomes StaticText.
  // Many conversions, but this isn't used in performance-sensitive code.
  std::string role_name_std = role_name.str().substr(1, std::string::npos);
  return String(role_name_std);
}

// static
const String AXObject::RoleName(ax::mojom::blink::Role role,
                                bool* is_internal) {
  if (is_internal)
    *is_internal = false;
  const auto& role_name = AriaRoleName(role);
  if (!role_name.empty()) {
    return role_name.GetString();
  }

  if (is_internal)
    *is_internal = true;

  return InternalRoleName(role);
}

// static
const AXObject* AXObject::LowestCommonAncestor(const AXObject& first,
                                               const AXObject& second,
                                               int* index_in_ancestor1,
                                               int* index_in_ancestor2) {
  *index_in_ancestor1 = -1;
  *index_in_ancestor2 = -1;

  if (first.IsDetached() || second.IsDetached())
    return nullptr;

  if (first == second)
    return &first;

  HeapVector<Member<const AXObject>> ancestors1;
  ancestors1.push_back(&first);
  while (ancestors1.back())
    ancestors1.push_back(ancestors1.back()->ParentObjectIncludedInTree());

  HeapVector<Member<const AXObject>> ancestors2;
  ancestors2.push_back(&second);
  while (ancestors2.back())
    ancestors2.push_back(ancestors2.back()->ParentObjectIncludedInTree());

  const AXObject* common_ancestor = nullptr;
  while (!ancestors1.empty() && !ancestors2.empty() &&
         ancestors1.back() == ancestors2.back()) {
    common_ancestor = ancestors1.back();
    ancestors1.pop_back();
    ancestors2.pop_back();
  }

  if (common_ancestor) {
    if (!ancestors1.empty())
      *index_in_ancestor1 = ancestors1.back()->IndexInParent();
    if (!ancestors2.empty())
      *index_in_ancestor2 = ancestors2.back()->IndexInParent();
  }

  return common_ancestor;
}

// Extra checks that only occur during serialization.
void AXObject::PreSerializationConsistencyCheck() const {
  CHECK(!IsDetached()) << "Do not serialize detached nodes: " << this;
  CHECK(AXObjectCache().IsFrozen());
  if (NeedsToUpdateCachedValues()) [[unlikely]] {
    int reason_val = has_cached_values_dirty_reason_
                         ? static_cast<int>(cached_values_dirty_reason_)
                         : -1;
    SCOPED_CRASH_KEY_NUMBER("AXObject", "DirtyReason", reason_val);
    NOTREACHED() << "Stale values on: " << this;
  }
  CHECK(!IsMissingParent());
  if (!IsIncludedInTree()) {
    AXObject* included_parent = ParentObjectIncludedInTree();
    // TODO(accessibility): Return to CHECK once it has been resolved,
    // so that the message does not bloat stable releases.
    DUMP_WILL_BE_NOTREACHED() << "Do not serialize unincluded nodes: " << this
                              << "\nIncluded parent: " << included_parent;
  }
#if AX_FAIL_FAST_BUILD()
  // A bit more expensive, so only check in builds used for testing.
  CHECK_EQ(IsAriaHidden(), !!FindAncestorWithAriaHidden(this))
      << "IsAriaHidden() doesn't match existence of an aria-hidden ancestor: "
      << this;
#endif
}

// static
String AXObject::GetNodeString(Node* node) {
  if (node->IsTextNode()) {
    return StrCat({"\"", node->nodeValue(), "\""});
  }

  Element* element = DynamicTo<Element>(node);
  if (!element) {
    return To<Document>(node)->IsLoadCompleted() ? "#document"
                                                 : "#document (loading)";
  }

  StringBuilder string_builder;
  string_builder << "<" << element->tagName().ToAsciiLower();
  // Cannot safely get @class from SVG elements.
  if (!element->IsSVGElement() &&
      element->FastHasAttribute(html_names::kClassAttr)) {
    string_builder << "." << element->FastGetAttribute(html_names::kClassAttr);
  }
  if (element->FastHasAttribute(html_names::kIdAttr)) {
    string_builder << "#" << element->FastGetAttribute(html_names::kIdAttr);
  }
  if (element->FastHasAttribute(html_names::kSlotAttr)) {
    string_builder << " slot="
                   << element->FastGetAttribute(html_names::kSlotAttr);
  }
  string_builder << ">";
  return string_builder.ReleaseString();
}

String AXObject::ToString(bool verbose) const {
  // Build a friendly name for debugging the object.
  // If verbose, build a longer name name in the form of:
  // CheckBox axid#28 <input.someClass#cbox1> name="checkbox"
  if (role_ == ax::mojom::blink::Role::kUnknown &&
      id_ == ui::AXNodeData::kInvalidAXID) {
    return "Uninitialized object";
  }

#if !defined(NDEBUG)
  if (IsDetached() && verbose) {
    return StrCat({"(detached) ", detached_object_debug_info_});
  }
#endif

  String role = InternalRoleName(RoleValue()).EncodeForDebugging();

  if (IsDetached()) {
    return StrCat({role, " (detached)"});
  }

  bool cached_values_only = !AXObjectCache().IsFrozen();

  if (AXObjectCache().HasBeenDisposed() || AXObjectCache().IsDisposing()) {
    return Format("{} (doc shutdown) #{}", role, AXObjectID());
  }

  StringBuilder string_builder;
  string_builder << role;
  if (verbose) {
    string_builder << " axid#" << AXObjectID();
    // The following can be useful for debugging locally when determining if
    // two objects with the same AXID were the same instance.
    // std::ostringstream pointer_str;
    // pointer_str << " hex:" << std::hex << reinterpret_cast<uintptr_t>(this);
    // string_builder << String(pointer_str.str());

    // Add useful HTML element info, like <div.myClass#myId>.
    if (GetNode()) {
      string_builder << " " << GetNodeString(GetNode());
      if (IsRoot()) {
        string_builder << " isRoot";
      }
      if (GetDocument()) {
        if (GetDocument()->GetFrame() &&
            GetDocument()->GetFrame()->PagePopupOwner()) {
          string_builder << " inPopup";
        }
      } else {
        string_builder << " missingDocument";
      }

      if (!GetNode()->isConnected()) {
        // TODO(accessibility) Do we have a handy helper for determining whether
        // a node is still in the flat tree? That would be useful to log.
        string_builder << " nodeDisconnected";
      }
    }

    if (NeedsToUpdateCachedValues()) {
      string_builder << " needsToUpdateCachedValues";
      if (AXObjectCache().IsFrozen()) {
        cached_values_only = true;
        string_builder << "/disallowed";
      }
    }
    if (child_cached_values_need_update_) {
      string_builder << " childCachedValuesNeedUpdate";
    }
    if (!GetDocument()) {
      string_builder << " missingDocument";
    } else if (!GetDocument()->GetFrame()) {
      string_builder << " closedDocument";
    }

    // Add properties of interest that often contribute to errors:
    if (HasARIAOwns(GetElement())) {
      string_builder << " aria-owns="
                     << GetElement()->FastGetAttribute(
                            html_names::kAriaOwnsAttr);
    }

    if (Element* active_descendant = ElementFromAttributeOrInternals(
            GetElement(), html_names::kAriaActivedescendantAttr)) {
      string_builder << " aria-activedescendant="
                     << GetNodeString(active_descendant);
    }
    if (IsFocused())
      string_builder << " focused";
    if (cached_values_only ? cached_can_set_focus_attribute_
                           : CanSetFocusAttribute()) {
      string_builder << " focusable";
    }
    if (!IsDetached() && AXObjectCache().IsAriaOwned(this, /*checks*/ false)) {
      string_builder << " isAriaOwned";
    }
    if (IsIgnored()) {
      string_builder << " isIgnored";
#if AX_FAIL_FAST_BUILD()
      // TODO(accessibility) Move this out of AX_FAIL_FAST_BUILD by having a new
      // ax_enum, and a ToString() in ax_enum_utils, as well as move out of
      // String IgnoredReasonName(AXIgnoredReason reason) in
      // inspector_type_builder_helper.cc.
      if (!cached_values_only && !IsDetached()) {
        AXObject::IgnoredReasons reasons;
        ComputeIsIgnored(&reasons);
        string_builder << GetIgnoredReasonsDebugString(reasons);
      }
#endif
      if (!IsIncludedInTree()) {
        string_builder << " isRemovedFromTree";
      }
    }
    if (GetNode()) {
      if (GetNode()->OwnerShadowHost()) {
        string_builder << (GetNode()->IsInUserAgentShadowRoot()
                               ? " inUserAgentShadowRoot:"
                               : " inShadowRoot:");
        string_builder << GetNodeString(GetNode()->OwnerShadowHost());
      }
      if (GetNode()->GetShadowRoot()) {
        string_builder << " hasShadowRoot";
      }

      if (GetDocument() && CanSafelyUseFlatTreeTraversalNow(*GetDocument()) &&
          DisplayLockUtilities::ShouldIgnoreNodeDueToDisplayLock(
              *GetNode(), DisplayLockActivationReason::kAccessibility)) {
        string_builder << " isDisplayLocked";
      }
    }
    if (cached_values_only ? !!cached_live_region_root_ : !!LiveRegionRoot()) {
      string_builder << " inLiveRegion";
    }

    if (cached_values_only ? cached_is_in_menu_list_subtree_
                           : IsInMenuListSubtree()) {
      string_builder << " inMenuList";
    }

    if (cached_values_only) {
      if (cached_is_aria_hidden_)
        string_builder << " ariaHidden";
    } else if (IsAriaHidden()) {
      const AXObject* aria_hidden_root = AriaHiddenRoot();
      if (aria_hidden_root) {
        string_builder << " ariaHiddenRoot";
        if (aria_hidden_root != this) {
          string_builder << GetNodeString(aria_hidden_root->GetNode());
        }
      } else {
        string_builder << " ariaHiddenRootMissing";
      }
    } else if (AriaHiddenRoot()) {
      string_builder << " ariaHiddenRootExtra";
    }
    if (cached_values_only ? cached_is_hidden_via_style_ : IsHiddenViaStyle()) {
      string_builder << " isHiddenViaCSS";
    }
    if (cached_values_only ? cached_is_inert_ : IsInert())
      string_builder << " isInert";
    if (children_dirty_) {
      string_builder << " needsToUpdateChildren";
    }
    if (!children_.empty()) {
      string_builder << " #children=" << children_.size();
    }
    if (HasDirtyDescendants()) {
      string_builder << " hasDirtyDescendants";
    }
    const AXObject* included_parent = parent_;
    while (included_parent &&
           !included_parent->IsIncludedInTree()) {
      included_parent = included_parent->ParentObjectIfPresent();
    }
    if (included_parent) {
      if (!included_parent->HasDirtyDescendants() && children_dirty_) {
        string_builder << " includedParentMissingHasDirtyDescendants";
      }
      if (IsIncludedInTree()) {
        // All cached children must be included.
        const HeapVector<Member<AXObject>>& siblings =
            included_parent->CachedChildrenIncludingIgnored();
        if (!siblings.Contains(this)) {
          string_builder << " missingFromParentsChildren";
        }
      }
    } else if (!IsRoot()) {
      if (!parent_) {
        string_builder << " isMissingParent";
      } else if (parent_->IsDetached()) {
        string_builder << " detachedParent";
      }
    }
    if (!cached_values_only && !CanHaveChildren()) {
      string_builder << " cannotHaveChildren";
    }
    if (!GetLayoutObject() && !IsAXInlineTextBox()) {
      string_builder << " missingLayout";
    }

    if (cached_values_only ? cached_is_used_for_label_or_description_
                           : IsUsedForLabelOrDescription()) {
      string_builder << " inLabelOrDesc";
    }

    if (!cached_values_only) {
      ax::mojom::blink::NameFrom name_from;
      String name = ComputedName(&name_from);
      ax::mojom::blink::DescriptionFrom desc_from;
      AXObjectVector desc_objects;
      String desc = Description(name_from, desc_from, &desc_objects);
      if (!desc.empty()) {
        std::ostringstream desc_from_str;
        desc_from_str << desc_from;
        string_builder << " descFrom=" << String(desc_from_str.str())
                       << " desc=" << desc;
      }
      std::ostringstream name_from_str;
      name_from_str << name_from;
      if (!name.empty()) {
        string_builder << " nameFrom=" << String(name_from_str.str())
                       << " name=" << name;
      }
      return string_builder.ReleaseString();
    }
  } else {
    string_builder << ": ";
  }

  // Append name last, in case it is long.
  if (!cached_values_only || !verbose)
    string_builder << ComputedName().EncodeForDebugging();

  return string_builder.ReleaseString();
}

bool operator==(const AXObject& first, const AXObject& second) {
  if (first.IsDetached() || second.IsDetached())
    return false;
  if (&first == &second) {
    DCHECK_EQ(first.AXObjectID(), second.AXObjectID());
    return true;
  }
  return false;
}

std::ostream& operator<<(std::ostream& stream, const AXObject* obj) {
  if (obj)
    return stream << obj->ToString().Utf8();
  else
    return stream << "<AXObject nullptr>";
}

std::ostream& operator<<(std::ostream& stream, const AXObject& obj) {
  return stream << obj.ToString().Utf8();
}

void AXObject::Trace(Visitor* visitor) const {
  visitor->Trace(children_);
  visitor->Trace(parent_);
  visitor->Trace(cached_live_region_root_);
  visitor->Trace(ax_object_cache_);
}

}  // namespace blink
