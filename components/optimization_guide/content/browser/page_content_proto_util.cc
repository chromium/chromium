// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/content/browser/page_content_proto_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/feature_list.h"
#include "base/i18n/char_iterator.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "components/optimization_guide/content/browser/autofill_annotations_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/core/page_content_proto_serializer.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "third_party/blink/public/mojom/forms/form_control_type.mojom-shared.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "url/gurl.h"

namespace optimization_guide {

namespace features {
// Killswitch to adding autofill information to form controls.
BASE_FEATURE(kAnnotatedPageContentWithAutofillAnnotations,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether or not Autofill-suggested payment redactions are applied to
// the page content.
BASE_FEATURE(kAnnotatedPageContentAutofillCreditCardRedactions,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether or not Autofill-suggested one-time code (OTP) redactions
// are applied to the page content.
BASE_FEATURE(kAnnotatedPageContentAutofillOtpRedactions,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether sensitive fields in OOPIFs that are omitted from the APC
// tree are still redacted. This acts as a killswitch for that security fix.
BASE_FEATURE(kAnnotatedPageContentRedactOrphanFrames,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether we verify and clamp renderer-reported popup bounds
// against trusted browser-side widget bounds.
BASE_FEATURE(kAnnotatedPageContentVerifyPopupBounds,
             base::FEATURE_ENABLED_BY_DEFAULT);
}  // namespace features

namespace {

// Represents the results of browser-side verification for extracted popups.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(PageContentPopupValidationStatus)
enum class PageContentPopupValidationStatus {
  kValid = 0,
  kAlreadyHasPopup = 1,
  kNoActivePopup = 2,
  kEmptyBounds = 3,
  kMismatchedBounds = 4,
  kMaxValue = kMismatchedBounds,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PageContentPopupValidationStatus)

void RecordPopupValidationStatus(PageContentPopupValidationStatus status) {
  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.PopupValidationStatus", status);
}

// If a corresponding iOS APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(ConvertAIPageContent)

// This is the same as `kInvalidDOMNodeId` defined in blink.
constexpr int kInvalidDOMNodeId = 0;

gfx::Rect GetTrustedPopupBoundsInBlinkSpace(
    const RenderFrameInfo& opener_frame_info) {
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromFrameToken(
      opener_frame_info.global_frame_token);
  if (!rfh) {
    return gfx::Rect();
  }

  content::RenderWidgetHostView* rwhv = rfh->GetView();
  if (!rwhv) {
    return gfx::Rect();
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents) {
    return gfx::Rect();
  }

  content::RenderWidgetHostView* main_rwhv =
      web_contents->GetPrimaryMainFrame()->GetView();
  if (!main_rwhv) {
    return gfx::Rect();
  }

  gfx::Rect main_frame_view_rect_dips = main_rwhv->GetViewBounds();
  float device_scale_factor = rwhv->GetDeviceScaleFactor();

  gfx::Rect trusted_relative_dips = opener_frame_info.popup_bounds_in_dips;
  trusted_relative_dips.Offset(-main_frame_view_rect_dips.OffsetFromOrigin());

  return gfx::ScaleToEnclosingRect(trusted_relative_dips, device_scale_factor);
}

bool AreBoundsWithinTolerance(const gfx::Rect& rect1,
                              const gfx::Rect& rect2,
                              int tolerance) {
  return std::abs(rect1.x() - rect2.x()) <= tolerance &&
         std::abs(rect1.y() - rect2.y()) <= tolerance &&
         std::abs(rect1.width() - rect2.width()) <= tolerance &&
         std::abs(rect1.height() - rect2.height()) <= tolerance;
}

std::optional<AutofillFieldMetadata> GetAutofillFieldData(
    std::optional<content::GlobalRenderFrameHostToken> source_frame_token,
    ConvertAIPageContentToProtoSession& session,
    const optimization_guide::proto::ContentAttributes& proto_attributes) {
  if (source_frame_token.has_value() &&
      base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentWithAutofillAnnotations)) {
    content::RenderFrameHost* render_frame_host =
        content::RenderFrameHost::FromFrameToken(*source_frame_token);
    content::WebContents* web_contents =
        content::WebContents::FromRenderFrameHost(render_frame_host);
    if (auto* autofill_annotations_provider =
            AutofillAnnotationsProvider::GetFor(web_contents)) {
      return autofill_annotations_provider->GetAutofillFieldData(
          *render_frame_host, proto_attributes.common_ancestor_dom_node_id(),
          session);
    }
  }

  return std::nullopt;
}

proto::RedactionDecision ConvertAutofillFieldRedactionReason(
    const optimization_guide::proto::FormControlData& form_control_data,
    AutofillFieldRedactionReason redaction_reason) {
  switch (redaction_reason) {
    case AutofillFieldRedactionReason::kNoRedactionNeeded:
      return proto::REDACTION_DECISION_NO_REDACTION_NECESSARY;
    case AutofillFieldRedactionReason::kShouldRedactForPayments:
      // Payments have a dedicated empty-field enum. OTPs do not.
      return form_control_data.field_value().empty()
                 ? proto::REDACTION_DECISION_UNREDACTED_EMPTY_PAYMENT_FIELD
                 : proto::
                       REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD;
    case AutofillFieldRedactionReason::kShouldRedactForOtp:
      return form_control_data.field_value().empty()
                 ? proto::REDACTION_DECISION_UNREDACTED_EMPTY_OTP_FIELD
                 : proto::REDACTION_DECISION_REDACTED_IS_OTP;
  }
}

}  // namespace

bool IsAutofillRedactionReasonEnabled(
    AutofillFieldRedactionReason redaction_reason) {
  switch (redaction_reason) {
    case AutofillFieldRedactionReason::kNoRedactionNeeded:
      return false;
    case AutofillFieldRedactionReason::kShouldRedactForPayments:
      return base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentAutofillCreditCardRedactions);
    case AutofillFieldRedactionReason::kShouldRedactForOtp:
      return base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentAutofillOtpRedactions);
  }
}

namespace {

bool ShouldRedactContent(proto::RedactionDecision redaction_decision) {
  switch (redaction_decision) {
    case proto::REDACTION_DECISION_NO_REDACTION_NECESSARY:
    case proto::REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD:
    case proto::REDACTION_DECISION_UNREDACTED_EMPTY_PAYMENT_FIELD:
    case proto::REDACTION_DECISION_UNREDACTED_EMPTY_OTP_FIELD:
      return false;

    case proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD:
      return true;

    case proto::REDACTION_DECISION_REDACTED_IS_OTP:
      return base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentAutofillOtpRedactions);

    case proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD:
      // This proto enum is only for payment redaction.
      return base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentAutofillCreditCardRedactions);

    default:
      // We cannot exhaustively switch nor static_assert on the proto values, as
      // otherwise automatic syncing of new enum values will break compilation.
      // Instead, we default to not redacting and just best-effort log.
      LOG(ERROR) << "Missing case statement in ShouldRedactContent";
      return false;
  }
}

optimization_guide::proto::ClickabilityReason ConvertClickabilityReason(
    blink::mojom::AIPageContentClickabilityReason reason) {
  switch (reason) {
    case blink::mojom::AIPageContentClickabilityReason::kClickableControl:
      return optimization_guide::proto::CLICKABILITY_REASON_CLICKABLE_CONTROL;
    case blink::mojom::AIPageContentClickabilityReason::kClickEvents:
      return optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER;
    case blink::mojom::AIPageContentClickabilityReason::kKeyEvents:
      return optimization_guide::proto::CLICKABILITY_REASON_KEY_EVENTS;
    case blink::mojom::AIPageContentClickabilityReason::kEditable:
      return optimization_guide::proto::CLICKABILITY_REASON_EDITABLE;
    case blink::mojom::AIPageContentClickabilityReason::kCursorPointer:
      return optimization_guide::proto::CLICKABILITY_REASON_CURSOR_POINTER;
    case blink::mojom::AIPageContentClickabilityReason::kAriaRole:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_ROLE;
    case blink::mojom::AIPageContentClickabilityReason::kAriaHasPopup:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP;
    case blink::mojom::AIPageContentClickabilityReason::kAriaExpandedTrue:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_TRUE;
    case blink::mojom::AIPageContentClickabilityReason::kAriaExpandedFalse:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_FALSE;
    case blink::mojom::AIPageContentClickabilityReason::kTabIndex:
      return optimization_guide::proto::CLICKABILITY_REASON_TAB_INDEX;
    case blink::mojom::AIPageContentClickabilityReason::kAutocomplete:
      return optimization_guide::proto::CLICKABILITY_REASON_AUTOCOMPLETE;
    case blink::mojom::AIPageContentClickabilityReason::kMouseClick:
      return optimization_guide::proto::CLICKABILITY_REASON_MOUSE_CLICK;
    case blink::mojom::AIPageContentClickabilityReason::kMouseEnter:
      return optimization_guide::proto::CLICKABILITY_REASON_MOUSE_ENTER;
    case blink::mojom::AIPageContentClickabilityReason::kMouseOver:
      return optimization_guide::proto::CLICKABILITY_REASON_MOUSE_OVER;
    case blink::mojom::AIPageContentClickabilityReason::kHoverPseudoClass:
      return optimization_guide::proto::CLICKABILITY_REASON_HOVER_PSEUDO_CLASS;
    case blink::mojom::AIPageContentClickabilityReason::kAriaToggle:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_TOGGLE;
    case blink::mojom::AIPageContentClickabilityReason::kAriaSelectable:
      return optimization_guide::proto::CLICKABILITY_REASON_ARIA_SELECTABLE;
  }
  NOTREACHED();
}

optimization_guide::proto::InteractionDisabledReason
ConvertInteractionDisabledReason(
    blink::mojom::AIPageContentInteractionDisabledReason reason) {
  switch (reason) {
    case blink::mojom::AIPageContentInteractionDisabledReason::kDisabled:
      return optimization_guide::proto::INTERACTION_DISABLED_REASON_DISABLED;
    case blink::mojom::AIPageContentInteractionDisabledReason::kAriaDisabled:
      return optimization_guide::proto::
          INTERACTION_DISABLED_REASON_ARIA_DISABLED;
    case blink::mojom::AIPageContentInteractionDisabledReason::
        kCursorNotAllowed:
      return optimization_guide::proto::
          INTERACTION_DISABLED_REASON_CURSOR_NOT_ALLOWED;
    case blink::mojom::AIPageContentInteractionDisabledReason::kAriaHidden:
      return optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_HIDDEN;
    case blink::mojom::AIPageContentInteractionDisabledReason::
        kAriaRolePresentational:
      return optimization_guide::proto::
          INTERACTION_DISABLED_REASON_ARIA_ROLE_PRESENTATIONAL;
    case blink::mojom::AIPageContentInteractionDisabledReason::
        kPointerEventsNone:
      return optimization_guide::proto::
          INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE;
    case blink::mojom::AIPageContentInteractionDisabledReason::
        kVisuallyUnreachable:
      return optimization_guide::proto::
          INTERACTION_DISABLED_REASON_VISUALLY_UNREACHABLE;
  }
  NOTREACHED();
}

optimization_guide::proto::ContentAttributeType ConvertAttributeType(
    blink::mojom::AIPageContentAttributeType type) {
  switch (type) {
    case blink::mojom::AIPageContentAttributeType::kRoot:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT;
    case blink::mojom::AIPageContentAttributeType::kIframe:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME;
    case blink::mojom::AIPageContentAttributeType::kContainer:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER;
    case blink::mojom::AIPageContentAttributeType::kText:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT;
    case blink::mojom::AIPageContentAttributeType::kAnchor:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR;
    case blink::mojom::AIPageContentAttributeType::kImage:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE;
    case blink::mojom::AIPageContentAttributeType::kSvgRoot:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_SVG_ROOT;
    case blink::mojom::AIPageContentAttributeType::kCanvas:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_CANVAS;
    case blink::mojom::AIPageContentAttributeType::kVideo:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_VIDEO;
    case blink::mojom::AIPageContentAttributeType::kForm:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_FORM;
    case blink::mojom::AIPageContentAttributeType::kFormControl:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL;
    case blink::mojom::AIPageContentAttributeType::kTable:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE;
    case blink::mojom::AIPageContentAttributeType::kTableRow:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW;
    case blink::mojom::AIPageContentAttributeType::kParagraph:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH;
    case blink::mojom::AIPageContentAttributeType::kHeading:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_HEADING;
    case blink::mojom::AIPageContentAttributeType::kOrderedList:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_ORDERED_LIST;
    case blink::mojom::AIPageContentAttributeType::kUnorderedList:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_UNORDERED_LIST;
    case blink::mojom::AIPageContentAttributeType::kTableCell:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_CELL;
    case blink::mojom::AIPageContentAttributeType::kListItem:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_LIST_ITEM;
    case blink::mojom::AIPageContentAttributeType::kDialogModal:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODAL;
    case blink::mojom::AIPageContentAttributeType::kDialogModeless:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_DIALOG_MODELESS;
    case blink::mojom::AIPageContentAttributeType::kMath:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_MATH;
    case blink::mojom::AIPageContentAttributeType::kLabel:
      return optimization_guide::proto::CONTENT_ATTRIBUTE_LABEL;
  }
  NOTREACHED();
}

optimization_guide::proto::AnnotatedRole ConvertAnnotatedRole(
    blink::mojom::AIPageContentAnnotatedRole role) {
  switch (role) {
    case blink::mojom::AIPageContentAnnotatedRole::kHeader:
      return optimization_guide::proto::ANNOTATED_ROLE_HEADER;
    case blink::mojom::AIPageContentAnnotatedRole::kNav:
      return optimization_guide::proto::ANNOTATED_ROLE_NAV;
    case blink::mojom::AIPageContentAnnotatedRole::kSearch:
      return optimization_guide::proto::ANNOTATED_ROLE_SEARCH;
    case blink::mojom::AIPageContentAnnotatedRole::kMain:
      return optimization_guide::proto::ANNOTATED_ROLE_MAIN;
    case blink::mojom::AIPageContentAnnotatedRole::kArticle:
      return optimization_guide::proto::ANNOTATED_ROLE_ARTICLE;
    case blink::mojom::AIPageContentAnnotatedRole::kSection:
      return optimization_guide::proto::ANNOTATED_ROLE_SECTION;
    case blink::mojom::AIPageContentAnnotatedRole::kAside:
      return optimization_guide::proto::ANNOTATED_ROLE_ASIDE;
    case blink::mojom::AIPageContentAnnotatedRole::kFooter:
      return optimization_guide::proto::ANNOTATED_ROLE_FOOTER;
    case blink::mojom::AIPageContentAnnotatedRole::kContentHidden:
      return optimization_guide::proto::ANNOTATED_ROLE_CONTENT_HIDDEN;
    case blink::mojom::AIPageContentAnnotatedRole::kPaidContent:
      return optimization_guide::proto::ANNOTATED_ROLE_PAID_CONTENT;
  }
  NOTREACHED();
}

void AddDocumentIdentifier(content::GlobalRenderFrameHostToken frame_token,
                           FrameTokenSet& frame_token_set,
                           std::string serialized_server_token,
                           optimization_guide::proto::FrameData* frame_data) {
  frame_token_set.insert(frame_token);
  frame_data->mutable_document_identifier()->set_serialized_token(
      serialized_server_token);
}

void ConvertSize(const gfx::Size& mojom_size,
                 optimization_guide::proto::BoundingSize* proto_size) {
  proto_size->set_width(mojom_size.width());
  proto_size->set_height(mojom_size.height());
}

// Returns true when all four coordinates are 0.
bool IsZeroRect(const gfx::Rect& rect) {
  return rect == gfx::Rect();
}

void ConvertRect(const gfx::Rect& mojom_rect,
                 optimization_guide::proto::BoundingRect* proto_rect) {
  if (!IsZeroRect(mojom_rect)) {
    proto_rect->set_x(mojom_rect.x());
    proto_rect->set_y(mojom_rect.y());
    proto_rect->set_width(mojom_rect.width());
    proto_rect->set_height(mojom_rect.height());
  }
}

optimization_guide::proto::CssPosition ConvertCssPosition(
    blink::mojom::AIPageContentCssPosition mojom_css_position) {
  switch (mojom_css_position) {
    case blink::mojom::AIPageContentCssPosition::kStatic:
      return optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT;
    case blink::mojom::AIPageContentCssPosition::kRelative:
      return optimization_guide::proto::CSS_POSITION_RELATIVE;
    case blink::mojom::AIPageContentCssPosition::kAbsolute:
      return optimization_guide::proto::CSS_POSITION_ABSOLUTE;
    case blink::mojom::AIPageContentCssPosition::kFixed:
      return optimization_guide::proto::CSS_POSITION_FIXED;
    case blink::mojom::AIPageContentCssPosition::kSticky:
      return optimization_guide::proto::CSS_POSITION_STICKY;
  }
  NOTREACHED();
}

void ConvertGeometry(const blink::mojom::AIPageContentGeometry& mojom_geometry,
                     optimization_guide::proto::Geometry* proto_geometry) {
  if (!IsZeroRect(mojom_geometry.outer_bounding_box)) {
    ConvertRect(mojom_geometry.outer_bounding_box,
                proto_geometry->mutable_outer_bounding_box());
  }
  if (!IsZeroRect(mojom_geometry.visible_bounding_box)) {
    ConvertRect(mojom_geometry.visible_bounding_box,
                proto_geometry->mutable_visible_bounding_box());
  }
  for (const gfx::Rect& rect : mojom_geometry.fragment_visible_bounding_boxes) {
    if (!IsZeroRect(rect)) {
      ConvertRect(rect, proto_geometry->add_fragment_visible_bounding_boxes());
    }
  }
  if (const auto css_position = ConvertCssPosition(mojom_geometry.css_position);
      css_position != optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT) {
    proto_geometry->set_css_position(css_position);
  }
}

void ConvertScrollerInfo(
    const blink::mojom::AIPageContentScrollerInfo& mojom_scroller_info,
    optimization_guide::proto::ScrollerInfo* proto_scroller_info) {
  ConvertSize(mojom_scroller_info.scrolling_bounds,
              proto_scroller_info->mutable_scrolling_bounds());
  ConvertRect(mojom_scroller_info.visible_area,
              proto_scroller_info->mutable_visible_area());
  proto_scroller_info->set_user_scrollable_horizontal(
      mojom_scroller_info.user_scrollable_horizontal);
  proto_scroller_info->set_user_scrollable_vertical(
      mojom_scroller_info.user_scrollable_vertical);
}

void ConvertNodeInteractionInfo(
    const blink::mojom::AIPageContentNodeInteractionInfo&
        mojom_node_interaction_info,
    optimization_guide::proto::InteractionInfo* proto_interaction_info) {
  if (mojom_node_interaction_info.scroller_info) {
    ConvertScrollerInfo(*mojom_node_interaction_info.scroller_info,
                        proto_interaction_info->mutable_scroller_info());
  }
  if (mojom_node_interaction_info.is_focusable) {
    proto_interaction_info->set_is_focusable(true);
  }
  if (mojom_node_interaction_info.is_tabbable) {
    proto_interaction_info->set_is_tabbable(true);
  }
  if (mojom_node_interaction_info.has_aria_activedescendant) {
    proto_interaction_info->set_has_aria_activedescendant(true);
  }
  for (int32_t dom_node_id :
       mojom_node_interaction_info.aria_action_target_node_ids) {
    proto_interaction_info->add_aria_action_target_node_ids(dom_node_id);
  }

  if (mojom_node_interaction_info.document_scoped_z_order) {
    proto_interaction_info->set_document_scoped_z_order(
        *mojom_node_interaction_info.document_scoped_z_order);
  }

  for (const auto& reason : mojom_node_interaction_info.clickability_reasons) {
    proto_interaction_info->add_clickability_reasons(
        ConvertClickabilityReason(reason));
  }

  for (const auto& reason :
       mojom_node_interaction_info.interaction_disabled_reasons) {
    proto_interaction_info->add_interaction_disabled_reasons(
        ConvertInteractionDisabledReason(reason));
  }

  if (mojom_node_interaction_info.is_disabled) {
    proto_interaction_info->set_is_disabled(true);
  }
}

void ConvertPoint(const gfx::Point& mojom_point,
                  optimization_guide::proto::Point* proto_point) {
  proto_point->set_x(mojom_point.x());
  proto_point->set_y(mojom_point.y());
}

void ConvertSelection(
    const blink::mojom::AIPageContentSelection& mojom_selection,
    optimization_guide::proto::Selection* proto_selection) {
  proto_selection->set_selected_text(mojom_selection.selected_text);
  proto_selection->set_start_node_id(mojom_selection.start_dom_node_id);
  proto_selection->set_end_node_id(mojom_selection.end_dom_node_id);
  proto_selection->set_start_offset(mojom_selection.start_offset);
  proto_selection->set_end_offset(mojom_selection.end_offset);
}

void ConvertFrameInteractionInfo(
    const blink::mojom::AIPageContentFrameInteractionInfo&
        mojom_frame_interaction_info,
    optimization_guide::proto::FrameInteractionInfo*
        proto_frame_interaction_info) {
  if (mojom_frame_interaction_info.selection) {
    ConvertSelection(*mojom_frame_interaction_info.selection,
                     proto_frame_interaction_info->mutable_selection());
  }
  if (mojom_frame_interaction_info.focused_dom_node_id) {
    proto_frame_interaction_info->set_focused_node_id(
        *mojom_frame_interaction_info.focused_dom_node_id);
  }
  if (mojom_frame_interaction_info.accessibility_focused_dom_node_id) {
    proto_frame_interaction_info->set_accessibility_focused_node_id(
        *mojom_frame_interaction_info.accessibility_focused_dom_node_id);
  }
}

void ConvertPageInteractionInfo(
    const blink::mojom::AIPageContentPageInteractionInfo&
        mojom_page_interaction_info,
    optimization_guide::proto::PageInteractionInfo*
        proto_page_interaction_info) {
  if (mojom_page_interaction_info.focused_dom_node_id) {
    proto_page_interaction_info->set_focused_node_id(
        *mojom_page_interaction_info.focused_dom_node_id);
  }
  if (mojom_page_interaction_info.accessibility_focused_dom_node_id) {
    proto_page_interaction_info->set_accessibility_focused_node_id(
        *mojom_page_interaction_info.accessibility_focused_dom_node_id);
  }
  if (mojom_page_interaction_info.mouse_position) {
    ConvertPoint(*mojom_page_interaction_info.mouse_position,
                 proto_page_interaction_info->mutable_mouse_position());
  }
}

optimization_guide::proto::TextSize ConvertTextSize(
    blink::mojom::AIPageContentTextSize text_size) {
  switch (text_size) {
    case blink::mojom::AIPageContentTextSize::kXS:
      return optimization_guide::proto::TextSize::TEXT_SIZE_XS;
    case blink::mojom::AIPageContentTextSize::kS:
      return optimization_guide::proto::TextSize::TEXT_SIZE_S;
    case blink::mojom::AIPageContentTextSize::kM:
      return optimization_guide::proto::TextSize::TEXT_SIZE_M_DEFAULT;
    case blink::mojom::AIPageContentTextSize::kL:
      return optimization_guide::proto::TextSize::TEXT_SIZE_L;
    case blink::mojom::AIPageContentTextSize::kXL:
      return optimization_guide::proto::TextSize::TEXT_SIZE_XL;
  }
  NOTREACHED();
}

void ConvertTextInfo(const blink::mojom::AIPageContentTextInfo& mojom_text_info,
                     optimization_guide::proto::TextInfo* proto_text_info) {
  proto_text_info->set_text_content(mojom_text_info.text_content);

  auto* text_style = proto_text_info->mutable_text_style();
  if (const auto text_size =
          ConvertTextSize(mojom_text_info.text_style->text_size);
      text_size != optimization_guide::proto::TextSize::TEXT_SIZE_M_DEFAULT) {
    text_style->set_text_size(text_size);
  }
  if (mojom_text_info.text_style->has_emphasis) {
    text_style->set_has_emphasis(true);
  }
  text_style->set_color(mojom_text_info.text_style->color);
  if (mojom_text_info.text_style->preserves_whitespace) {
    text_style->set_preserves_whitespace(true);
  }
}

void ConvertImageInfo(
    const blink::mojom::AIPageContentImageInfo& mojom_image_info,
    optimization_guide::proto::ImageInfo* proto_image_info) {
  if (mojom_image_info.image_caption) {
    proto_image_info->set_image_caption(*mojom_image_info.image_caption);
  }
  if (mojom_image_info.source_origin) {
    SecurityOriginSerializer::Serialize(
        *mojom_image_info.source_origin,
        proto_image_info->mutable_security_origin());
  }
  proto_image_info->set_url(mojom_image_info.url.spec());
  if (mojom_image_info.has_c2pa_manifest.has_value()) {
    proto_image_info->set_has_c2pa_manifest(
        *mojom_image_info.has_c2pa_manifest);
  }
}

void ConvertSvgRootData(
    const blink::mojom::AIPageContentSvgRootData& mojom_svg_root_data,
    optimization_guide::proto::SVGRootData* proto_svg_root_data) {
  if (mojom_svg_root_data.inner_text) {
    proto_svg_root_data->set_inner_text(*mojom_svg_root_data.inner_text);
  }
}

void ConvertCanvasData(
    const blink::mojom::AIPageContentCanvasData& mojom_canvas_data,
    optimization_guide::proto::CanvasData* proto_canvas_data) {
  proto_canvas_data->set_layout_width(mojom_canvas_data.layout_size.width());
  proto_canvas_data->set_layout_height(mojom_canvas_data.layout_size.height());
}

void ConvertVideoData(
    const blink::mojom::AIPageContentVideoData& mojom_video_data,
    optimization_guide::proto::VideoData* proto_video_data) {
  proto_video_data->set_url(mojom_video_data.url.spec());
  if (mojom_video_data.source_origin) {
    SecurityOriginSerializer::Serialize(
        *mojom_video_data.source_origin,
        proto_video_data->mutable_security_origin());
  }
}

optimization_guide::proto::AnchorRel ConvertAnchorRel(
    blink::mojom::AIPageContentAnchorRel rel) {
  switch (rel) {
    case blink::mojom::AIPageContentAnchorRel::kRelationUnknown:
      return optimization_guide::proto::ANCHOR_REL_UNKNOWN;
    case blink::mojom::AIPageContentAnchorRel::kRelationNoReferrer:
      return optimization_guide::proto::ANCHOR_REL_NO_REFERRER;
    case blink::mojom::AIPageContentAnchorRel::kRelationNoOpener:
      return optimization_guide::proto::ANCHOR_REL_NO_OPENER;
    case blink::mojom::AIPageContentAnchorRel::kRelationOpener:
      return optimization_guide::proto::ANCHOR_REL_OPENER;
    case blink::mojom::AIPageContentAnchorRel::kRelationPrivacyPolicy:
      return optimization_guide::proto::ANCHOR_REL_PRIVACY_POLICY;
    case blink::mojom::AIPageContentAnchorRel::kRelationTermsOfService:
      return optimization_guide::proto::ANCHOR_REL_TERMS_OF_SERVICE;
  }
  NOTREACHED();
}

void ConvertAnchorData(
    const blink::mojom::AIPageContentAnchorData& mojom_anchor_data,
    optimization_guide::proto::AnchorData* proto_anchor_data) {
  proto_anchor_data->set_url(mojom_anchor_data.url.spec());
  for (const auto& rel : mojom_anchor_data.rel) {
    proto_anchor_data->add_rel(ConvertAnchorRel(rel));
  }
}

void ConvertFormData(const blink::mojom::AIPageContentFormData& mojom_form_data,
                     optimization_guide::proto::FormInfo* proto_form_data) {
  if (mojom_form_data.form_name) {
    proto_form_data->set_form_name(*mojom_form_data.form_name);
  }
  if (mojom_form_data.action_url) {
    // The Blink agent passes a fully resolved action URL so downstream
    // consumers can understand the destination of a form submission.
    proto_form_data->set_action_url(mojom_form_data.action_url->spec());
  }
}

optimization_guide::proto::FormControlType ConvertFormControlType(
    blink::mojom::FormControlType form_control_type) {
  switch (form_control_type) {
    case blink::mojom::FormControlType::kButtonButton:
      return optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_BUTTON;
    case blink::mojom::FormControlType::kButtonSubmit:
      return optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_SUBMIT;
    case blink::mojom::FormControlType::kButtonReset:
      return optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_RESET;
    case blink::mojom::FormControlType::kButtonPopover:
      return optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_POPOVER;
    case blink::mojom::FormControlType::kFieldset:
      return optimization_guide::proto::FORM_CONTROL_TYPE_FIELDSET;
    case blink::mojom::FormControlType::kRangeGroup:
      // The dedicated proto value will be added with rangegroup APC
      // integration.
      return optimization_guide::proto::FORM_CONTROL_TYPE_UNSPECIFIED;
    case blink::mojom::FormControlType::kInputButton:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_BUTTON;
    case blink::mojom::FormControlType::kInputCheckbox:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_CHECKBOX;
    case blink::mojom::FormControlType::kInputColor:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_COLOR;
    case blink::mojom::FormControlType::kInputDate:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_DATE;
    case blink::mojom::FormControlType::kInputDatetimeLocal:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_DATETIME_LOCAL;
    case blink::mojom::FormControlType::kInputEmail:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_EMAIL;
    case blink::mojom::FormControlType::kInputFile:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_FILE;
    case blink::mojom::FormControlType::kInputHidden:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_HIDDEN;
    case blink::mojom::FormControlType::kInputImage:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_IMAGE;
    case blink::mojom::FormControlType::kInputMonth:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_MONTH;
    case blink::mojom::FormControlType::kInputNumber:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_NUMBER;
    case blink::mojom::FormControlType::kInputPassword:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD;
    case blink::mojom::FormControlType::kInputRadio:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RADIO;
    case blink::mojom::FormControlType::kInputRange:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RANGE;
    case blink::mojom::FormControlType::kInputReset:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_RESET;
    case blink::mojom::FormControlType::kInputSearch:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH;
    case blink::mojom::FormControlType::kInputSubmit:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SUBMIT;
    case blink::mojom::FormControlType::kInputTelephone:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TELEPHONE;
    case blink::mojom::FormControlType::kInputText:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT;
    case blink::mojom::FormControlType::kInputTime:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TIME;
    case blink::mojom::FormControlType::kInputUrl:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_URL;
    case blink::mojom::FormControlType::kInputWeek:
      return optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_WEEK;
    case blink::mojom::FormControlType::kOutput:
      return optimization_guide::proto::FORM_CONTROL_TYPE_OUTPUT;
    case blink::mojom::FormControlType::kSelectOne:
      return optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_ONE;
    case blink::mojom::FormControlType::kSelectMultiple:
      return optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_MULTIPLE;
    case blink::mojom::FormControlType::kTextArea:
      return optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA;
  }
  NOTREACHED();
}

optimization_guide::proto::RedactionDecision ConvertRedactionDecision(
    blink::mojom::AIPageContentRedactionDecision redaction_decision) {
  switch (redaction_decision) {
    case blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary:
      return optimization_guide::proto::
          REDACTION_DECISION_NO_REDACTION_NECESSARY;
    case blink::mojom::AIPageContentRedactionDecision::
        kUnredacted_EmptyPassword:
      return optimization_guide::proto::
          REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD;
    case blink::mojom::AIPageContentRedactionDecision::
        kUnredacted_EmptyCustomPassword:
      // TODO(crbug.com/480135178): Extend
      // optimization_guide::proto::RedactionDecision with dedicated values for
      // custom password fields (CSS/JS masked) so downstream can distinguish
      // them from native password inputs.
      return optimization_guide::proto::
          REDACTION_DECISION_UNREDACTED_EMPTY_PASSWORD;
    case blink::mojom::AIPageContentRedactionDecision::
        kRedacted_HasBeenPassword:
    case blink::mojom::AIPageContentRedactionDecision::
        kRedacted_CustomPassword_CSS:
    case blink::mojom::AIPageContentRedactionDecision::
        kRedacted_CustomPassword_JS:
    // TODO(crbug.com/597728139): Add a generic
    // REDACTION_DECISION_REDACTED_SENSITIVE_VALUE_FILLED enum in google3
    // common_data.proto and map kRedacted_SensitiveValueFilled to it instead
    // of falling back to REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD.
    case blink::mojom::AIPageContentRedactionDecision::
        kRedacted_SensitiveValueFilled:
      return optimization_guide::proto::
          REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD;
  }
  NOTREACHED();
}

optimization_guide::proto::AriaAutocomplete ConvertAriaAutocomplete(
    blink::mojom::AIPageContentAriaAutocomplete aria_autocomplete) {
  switch (aria_autocomplete) {
    case blink::mojom::AIPageContentAriaAutocomplete::kNone:
      return optimization_guide::proto::ARIA_AUTOCOMPLETE_NONE;
    case blink::mojom::AIPageContentAriaAutocomplete::kInline:
      return optimization_guide::proto::ARIA_AUTOCOMPLETE_INLINE;
    case blink::mojom::AIPageContentAriaAutocomplete::kList:
      return optimization_guide::proto::ARIA_AUTOCOMPLETE_LIST;
    case blink::mojom::AIPageContentAriaAutocomplete::kBoth:
      return optimization_guide::proto::ARIA_AUTOCOMPLETE_BOTH;
  }
  NOTREACHED();
}

void ConvertFormControlData(
    const blink::mojom::AIPageContentFormControlData& mojom_form_control_data,
    blink::mojom::AIPageContentRedactionDecision mojom_redaction_decision,
    const std::optional<AutofillFieldMetadata>& autofill_metadata,
    optimization_guide::proto::ContentAttributes* proto_attributes) {
  optimization_guide::proto::FormControlData* proto_form_control_data =
      proto_attributes->mutable_form_control_data();
  proto_form_control_data->set_form_control_type(
      ConvertFormControlType(mojom_form_control_data.form_control_type));
  proto_form_control_data->set_is_checked(mojom_form_control_data.is_checked);
  proto_form_control_data->set_is_required(mojom_form_control_data.is_required);
  proto_form_control_data->set_is_readonly(mojom_form_control_data.is_readonly);
  proto_form_control_data->set_has_datalist(
      mojom_form_control_data.has_datalist);
  if (mojom_form_control_data.aria_autocomplete) {
    proto_form_control_data->set_aria_autocomplete(
        ConvertAriaAutocomplete(*mojom_form_control_data.aria_autocomplete));
  }
  if (mojom_form_control_data.field_name) {
    proto_form_control_data->set_field_name(
        *mojom_form_control_data.field_name);
  }
  if (mojom_form_control_data.field_value) {
    proto_form_control_data->set_field_value(
        *mojom_form_control_data.field_value);
  }
  if (mojom_form_control_data.placeholder) {
    proto_form_control_data->set_placeholder(
        *mojom_form_control_data.placeholder);
  }
  for (const auto& select_option : mojom_form_control_data.select_options) {
    auto* proto_select_option = proto_form_control_data->add_select_options();
    if (select_option->value) {
      proto_select_option->set_value(*select_option->value);
    }
    if (select_option->text) {
      proto_select_option->set_text(*select_option->text);
    }
    proto_select_option->set_is_selected(select_option->is_selected);
    proto_select_option->set_is_disabled(select_option->disabled);
  }

  // Incorporate any information received from Autofill.
  if (autofill_metadata) {
    proto_form_control_data->set_autofill_section_id(
        autofill_metadata->section_id);
    proto_form_control_data->add_coarse_autofill_field_type(
        autofill_metadata->coarse_field_type);

    // If the renderer already redacted a non-empty sensitive fill
    // (`kRedacted_SensitiveValueFilled`), refine the proto decision with
    // Autofill's payment/OTP classification when its feature gate is enabled so
    // downstream consumers (e.g., MarkdownBuilder and screenshot redaction box
    // collection) do not mislabel filled payment/OTP fields as passwords. When
    // those Autofill feature gates are disabled, this intentionally leaves the
    // decision at the `REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD` fallback
    // so `ShouldRedactContent()` remains true until either those flags launch
    // or a dedicated `REDACTION_DECISION_REDACTED_SENSITIVE_VALUE_FILLED` enum
    // is added.
    if (mojom_redaction_decision ==
        blink::mojom::AIPageContentRedactionDecision::
            kRedacted_SensitiveValueFilled) {
      if (IsAutofillRedactionReasonEnabled(
              autofill_metadata->redaction_reason)) {
        switch (autofill_metadata->redaction_reason) {
          case AutofillFieldRedactionReason::kNoRedactionNeeded:
            break;
          case AutofillFieldRedactionReason::kShouldRedactForPayments:
            proto_attributes->set_redaction_decision(
                proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
            break;
          case AutofillFieldRedactionReason::kShouldRedactForOtp:
            proto_attributes->set_redaction_decision(
                proto::REDACTION_DECISION_REDACTED_IS_OTP);
            break;
        }
      }
    } else if (proto_attributes->redaction_decision() ==
                   proto::REDACTION_DECISION_NO_REDACTION_NECESSARY &&
               IsAutofillRedactionReasonEnabled(
                   autofill_metadata->redaction_reason)) {
      // If we do not currently have a redaction decision and Autofill provides
      // one, use the Autofill decision when its feature gate is enabled.
      //
      // TODO(b/454611037): Handle <select> related data as well.
      proto::RedactionDecision autofill_redaction_decision =
          ConvertAutofillFieldRedactionReason(
              *proto_form_control_data, autofill_metadata->redaction_reason);
      if (autofill_redaction_decision !=
          proto::REDACTION_DECISION_NO_REDACTION_NECESSARY) {
        proto_attributes->set_redaction_decision(autofill_redaction_decision);

        if (ShouldRedactContent(proto_attributes->redaction_decision())) {
          proto_form_control_data->clear_field_value();
        }
      }
    }
  }

  // Set the deprecated proto field for compatibility. The canonical redaction
  // decision now lives on `ContentAttributes.redaction_decision`.
  // TODO(crbug.com/480135178): Remove when consumers are migrated.
  proto_form_control_data->set_redaction_decision(
      proto_attributes->redaction_decision());
}

void ConvertRangeData(
    const blink::mojom::AIPageContentRangeData& mojom_range_data,
    optimization_guide::proto::ContentAttributes* proto_attributes) {
  if (!IsValidRangeData(mojom_range_data)) {
    return;
  }
  auto* proto_range_data = proto_attributes->mutable_range_data();
  if (mojom_range_data.min_value.has_value()) {
    proto_range_data->set_min_value(*mojom_range_data.min_value);
  }
  if (mojom_range_data.max_value.has_value()) {
    proto_range_data->set_max_value(*mojom_range_data.max_value);
  }
  if (proto_attributes->redaction_decision() ==
          optimization_guide::proto::
              REDACTION_DECISION_NO_REDACTION_NECESSARY &&
      mojom_range_data.current_value.has_value()) {
    proto_range_data->set_current_value(*mojom_range_data.current_value);
  }
  if (mojom_range_data.step.has_value()) {
    proto_range_data->set_step(*mojom_range_data.step);
  }
  // Clear empty `range_data` if redaction stripped the only populated field.
  if (!proto_range_data->has_min_value() &&
      !proto_range_data->has_max_value() &&
      !proto_range_data->has_current_value() && !proto_range_data->has_step()) {
    proto_attributes->clear_range_data();
  }
}

void ConvertTableData(
    const blink::mojom::AIPageContentTableData& mojom_table_data,
    optimization_guide::proto::TableData* proto_table_data) {
  if (mojom_table_data.table_name) {
    proto_table_data->set_table_name(*mojom_table_data.table_name);
  }
}

void ConvertTableRowData(
    const blink::mojom::AIPageContentTableRowData mojom_table_row_data,
    optimization_guide::proto::TableRowData* proto_table_row_data) {
  switch (mojom_table_row_data.row_type) {
    case blink::mojom::AIPageContentTableRowType::kHeader:
      proto_table_row_data->set_type(
          optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_HEADER);
      break;
    case blink::mojom::AIPageContentTableRowType::kBody:
      proto_table_row_data->set_type(
          optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_BODY);
      break;
    case blink::mojom::AIPageContentTableRowType::kFooter:
      proto_table_row_data->set_type(
          optimization_guide::proto::TableRowType::TABLE_ROW_TYPE_FOOTER);
      break;
  }
}

void ConvertMathData(const blink::mojom::AIPageContentMathData& mojom_math_data,
                     optimization_guide::proto::MathData* proto_math_data) {
  if (mojom_math_data.stripped_mathml) {
    proto_math_data->set_stripped_mathml(*mojom_math_data.stripped_mathml);
  }
  proto_math_data->set_is_block(mojom_math_data.is_block);
}

// `source_frame_token` is std::nullopt for documents inside popup windows since
// they're not associated with a `RenderFrameHost`.
base::expected<void, AIPageContentError> ConvertAttributes(
    std::optional<content::GlobalRenderFrameHostToken> source_frame_token,
    ConvertAIPageContentToProtoSession& session,
    const blink::mojom::AIPageContentAttributes& mojom_attributes,
    bool should_populate_geometry,
    optimization_guide::proto::ContentAttributes* proto_attributes) {
  if (mojom_attributes.dom_node_id.has_value()) {
    proto_attributes->set_common_ancestor_dom_node_id(
        mojom_attributes.dom_node_id.value());
  }

  proto_attributes->set_attribute_type(
      ConvertAttributeType(mojom_attributes.attribute_type));
  // Keep `redaction_decision` explicit on form controls because downstream
  // readers check `has_redaction_decision()` before falling back to password
  // redaction.
  if (mojom_attributes.redaction_decision !=
          blink::mojom::AIPageContentRedactionDecision::kNoRedactionNecessary ||
      mojom_attributes.attribute_type ==
          blink::mojom::AIPageContentAttributeType::kFormControl) {
    proto_attributes->set_redaction_decision(
        ConvertRedactionDecision(mojom_attributes.redaction_decision));
  }

  // When sensitive payment or OTP redaction is enabled, we populate
  // `mojom_attributes.geometry` for form controls that may contain those
  // values so the browser can redact screenshots client-side, but still omit
  // it from the proto here.
  if (mojom_attributes.geometry && should_populate_geometry) {
    ConvertGeometry(*mojom_attributes.geometry,
                    proto_attributes->mutable_geometry());
  }

  if (mojom_attributes.node_interaction_info) {
    ConvertNodeInteractionInfo(*mojom_attributes.node_interaction_info,
                               proto_attributes->mutable_interaction_info());
  }

  if (mojom_attributes.text_info) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kText) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "text_info present, but node isn't kText"});
    }
    ConvertTextInfo(*mojom_attributes.text_info,
                    proto_attributes->mutable_text_data());
  } else if (mojom_attributes.image_info) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kImage) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "image_info present, but node isn't kImage"});
    }
    ConvertImageInfo(*mojom_attributes.image_info,
                     proto_attributes->mutable_image_data());
  } else if (mojom_attributes.svg_root_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kSvgRoot) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "svg_root_data present, but node isn't kSvgRoot"});
    }
    ConvertSvgRootData(*mojom_attributes.svg_root_data,
                       proto_attributes->mutable_svg_root_data());
  } else if (mojom_attributes.canvas_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kCanvas) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "canvas_data present, but node isn't kCanvas"});
    }
    ConvertCanvasData(*mojom_attributes.canvas_data,
                      proto_attributes->mutable_canvas_data());
  } else if (mojom_attributes.video_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kVideo) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "video_data present, but node isn't kVideo"});
    }
    ConvertVideoData(*mojom_attributes.video_data,
                     proto_attributes->mutable_video_data());
  } else if (mojom_attributes.anchor_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kAnchor) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "anchor_data present, but node isn't kAnchor"});
    }
    ConvertAnchorData(*mojom_attributes.anchor_data,
                      proto_attributes->mutable_anchor_data());
  } else if (mojom_attributes.form_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kForm) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "form_data present, but node isn't kForm"});
    }
    ConvertFormData(*mojom_attributes.form_data,
                    proto_attributes->mutable_form_data());
  } else if (mojom_attributes.form_control_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kFormControl) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "form_control_data present, but node isn't kFormControl"});
    }
    ConvertFormControlData(
        *mojom_attributes.form_control_data,
        mojom_attributes.redaction_decision,
        GetAutofillFieldData(source_frame_token, session, *proto_attributes),
        proto_attributes);
  } else if (mojom_attributes.table_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kTable) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "table_data present, but node isn't kTable"});
    }
    ConvertTableData(*mojom_attributes.table_data,
                     proto_attributes->mutable_table_data());
  } else if (mojom_attributes.table_row_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kTableRow) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "table_row_data present, but node isn't kTableRow"});
    }
    ConvertTableRowData(*mojom_attributes.table_row_data,
                        proto_attributes->mutable_table_row_data());
  } else if (mojom_attributes.math_data) {
    if (mojom_attributes.attribute_type !=
        blink::mojom::AIPageContentAttributeType::kMath) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kAttributeTypeMismatch,
          "math_data present, but node isn't kMath"});
    }
    ConvertMathData(*mojom_attributes.math_data,
                    proto_attributes->mutable_math_data());
  }
  if (mojom_attributes.label && !mojom_attributes.label->empty()) {
    proto_attributes->set_label(*mojom_attributes.label);
  }

  for (const auto& annotated_role : mojom_attributes.annotated_roles) {
    proto_attributes->add_annotated_roles(ConvertAnnotatedRole(annotated_role));
  }

  if (mojom_attributes.aria_role) {
    proto_attributes->set_aria_role(AXRoleToProto(*mojom_attributes.aria_role));
  }

  if (mojom_attributes.label_for_dom_node_id) {
    proto_attributes->set_label_for_dom_node_id(
        *mojom_attributes.label_for_dom_node_id);
  }

  if (mojom_attributes.is_ad_related) {
    proto_attributes->set_is_ad_related(true);
  }

  if (mojom_attributes.range_data) {
    ConvertRangeData(*mojom_attributes.range_data, proto_attributes);
  }

  return base::ok();
}

void ConvertFrameMetadata(
    GURL url,
    const blink::mojom::AIPageContentFrameData& mojom_frame_data,
    blink::mojom::PageMetadata& metadata) {
  auto frame_metadata = blink::mojom::FrameMetadata::New();
  frame_metadata->url = url;

  for (const auto& mojom_meta_tag : mojom_frame_data.meta_data) {
    auto meta_tag = blink::mojom::MetaTag::New();
    meta_tag->name = mojom_meta_tag->name;
    meta_tag->content = mojom_meta_tag->content;
    frame_metadata->meta_tags.push_back(std::move(meta_tag));
  }
  metadata.frame_metadata.push_back(std::move(frame_metadata));
}

void ConvertScriptTool(
    const blink::mojom::ScriptTool& tool,
    optimization_guide::proto::ScriptTool* proto_script_tool) {
  proto_script_tool->set_name(tool.name);
  const blink::mojom::NaturalLanguageProperties* natural_language_properties =
      tool.natural_language_properties.get();
  if (!natural_language_properties) {
    return;
  }

  proto_script_tool->set_description(natural_language_properties->description);

  if (natural_language_properties->input_schema) {
    proto_script_tool->set_input_schema(
        *natural_language_properties->input_schema);
  }

  if (natural_language_properties->output_schema) {
    proto_script_tool->set_output_schema(
        *natural_language_properties->output_schema);
  }

  if (natural_language_properties->annotations) {
    proto_script_tool->mutable_annotations()->set_read_only(
        natural_language_properties->annotations->read_only);
  }
}

int GetAccessibilityFocusedNodeId(
    const blink::mojom::AIPageContentFrameData& frame_data) {
  if (!frame_data.frame_interaction_info) {
    return kInvalidDOMNodeId;
  }

  return frame_data.frame_interaction_info->accessibility_focused_dom_node_id
      .value_or(kInvalidDOMNodeId);
}

void ConvertFrameData(
    const RenderFrameInfo& render_frame_info,
    const blink::mojom::AIPageContentFrameData& mojom_frame_data,
    optimization_guide::proto::FrameData* proto_frame_data,
    blink::mojom::PageMetadata& metadata,
    FrameTokenSet& frame_token_set,
    optimization_guide::proto::PageInteractionInfo* proto_page_interaction_info,
    DocumentIdentifierToScriptTools& script_tool_ids) {
  ConvertFrameMetadata(GetURLForFrameMetadata(render_frame_info.url,
                                              render_frame_info.source_origin),
                       mojom_frame_data, metadata);
  SecurityOriginSerializer::Serialize(
      render_frame_info.source_origin,
      proto_frame_data->mutable_security_origin());
  ConvertFrameInteractionInfo(
      *mojom_frame_data.frame_interaction_info,
      proto_frame_data->mutable_frame_interaction_info());
  if (render_frame_info.url.SchemeIs(url::kDataScheme)) {
    // For data URLs the information is already in the content.
    proto_frame_data->set_url("data:");
  } else {
    proto_frame_data->set_url(render_frame_info.url.spec());
  }
  if (mojom_frame_data.title) {
    proto_frame_data->set_title(mojom_frame_data.title.value());
  }
  AddDocumentIdentifier(render_frame_info.global_frame_token, frame_token_set,
                        render_frame_info.serialized_server_token,
                        proto_frame_data);

  // The renderer always initializes this from the frame's used line height.
  // Mojo uses uint32 because negative line heights are not valid.
  proto_frame_data->set_default_line_height_px(
      mojom_frame_data.default_line_height_px);

  if (mojom_frame_data.contains_paid_content) {
    auto* paid_content_metadata =
        proto_frame_data->mutable_paid_content_metadata();
    paid_content_metadata->set_contains_paid_content(
        mojom_frame_data.contains_paid_content.value());
  }

  if (render_frame_info.media_data) {
    *proto_frame_data->mutable_media_data() = *render_frame_info.media_data;
    if (!render_frame_info.media_data->transcripts().empty()) {
      auto meta_tag = blink::mojom::MetaTag::New();
      meta_tag->name = kHasMediaTranscripts;
      meta_tag->content = "true";
      metadata.frame_metadata.back()->meta_tags.push_back(std::move(meta_tag));
      metadata.frame_metadata.back()->has_media_transcripts = true;
    }
  }
  // Silently drop `script_tools` rather than killing the renderer if
  // `!render_frame_info.script_tools_are_allowed` and
  // `!mojom_frame_data.script_tools.empty()`. `GetAIPageContent` is requested
  // over an unassociated `blink.mojom.AIPageContentAgent` pipe and
  // `GetRenderFrameInfo()` is evaluated asynchronously on the `RenderFrameHost`
  // only after all subframes have responded. If a frame legitimately sends
  // `script_tools` from a document where `Permissions-Policy: tools` is
  // enabled, and later commits a navigation that reuses the same
  // `RenderFrameHost` to a document with `Permissions-Policy: tools=()` while
  // the browser is still waiting on other subframes, `script_tools_are_allowed`
  // will be false by the time conversion runs. `RenderFrameHost` reuse happens
  // when RenderDocument is disabled, *and* also independently when navigating
  // away from the initial empty document.
  if (render_frame_info.script_tools_are_allowed) {
    for (const auto& tool : mojom_frame_data.script_tools) {
      ConvertScriptTool(*tool, proto_frame_data->add_script_tools());
      // TODO(https://crbug.com/536063275): Drop the check once `tool_id` is
      // required.
      if (tool->tool_id) {
        script_tool_ids[render_frame_info.serialized_server_token][tool->name] =
            *tool->tool_id;
      }
    }
  }

  // Accessibility focus is tracked globally in the browser, so it should be set
  // in only one frame. In edge cases, e.g. race condition between updating
  // accessibility focus and page content extraction in the renderer, we
  // prioritize the main frame or the first traversed iframe.
  optimization_guide::proto::DocumentIdentifier*
      proto_accessibility_focused_frame =
          proto_page_interaction_info->mutable_accessibility_focused_frame();
  if (proto_accessibility_focused_frame->serialized_token().empty() &&
      GetAccessibilityFocusedNodeId(mojom_frame_data) != kInvalidDOMNodeId) {
    *proto_accessibility_focused_frame =
        proto_frame_data->document_identifier();
  }
}

void ConvertRedactionReason(
    const blink::mojom::RedactedFrameMetadata_Reason& mojom_reason,
    optimization_guide::proto::IframeData::RedactedFrameMetadata*
        proto_redacted_frame_metadata) {
  switch (mojom_reason) {
    case blink::mojom::RedactedFrameMetadata_Reason::kCrossSite:
      proto_redacted_frame_metadata->set_reason(
          optimization_guide::proto::IframeData::RedactedFrameMetadata::Reason::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
      break;
    case blink::mojom::RedactedFrameMetadata_Reason::kCrossOrigin:
      proto_redacted_frame_metadata->set_reason(
          optimization_guide::proto::IframeData::RedactedFrameMetadata::Reason::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_ORIGIN);
      break;
  };
}

void ConvertRedactedIframeData(
    const RenderFrameInfo& render_frame_info,
    const blink::mojom::AIPageContentIframeData& mojom_iframe_data,
    const blink::mojom::RedactedFrameMetadata& mojom_redacted_frame_metadata,
    optimization_guide::proto::IframeData* proto_iframe_data) {
  ConvertRedactionReason(mojom_redacted_frame_metadata.reason,
                         proto_iframe_data->mutable_redacted_frame_metadata());
}

// Contains the information that remains the same throughout the tree
// recursion for ConvertAIPageContentToProto.
class Converter {
 public:
  Converter(blink::mojom::AIPageContentOptionsPtr options,
            const AIPageContentMap& page_content_map,
            const GetRenderFrameInfo get_render_frame_info,
            FrameTokenSet& frame_token_set,
            AIPageContentResult& page_content_result)
      : options_(std::move(options)),
        page_content_map_(page_content_map),
        get_render_frame_info_(get_render_frame_info),
        frame_token_set_(frame_token_set),
        page_content_result_(page_content_result) {}
  ~Converter() = default;

  base::expected<void, AIPageContentError> ConvertNode(
      content::GlobalRenderFrameHostToken source_frame_token,
      const blink::mojom::AIPageContentNode& mojom_node,
      int accessibility_focused_node_id,
      optimization_guide::proto::ContentNode* proto_node) {
    const auto& mojom_attributes = *mojom_node.content_attributes;
    RETURN_IF_ERROR(ConvertAttributes(
        source_frame_token, session_, mojom_attributes,
        ShouldPopulateGeometry(mojom_attributes, accessibility_focused_node_id),
        proto_node->mutable_content_attributes()));
    MaybeAddSensitivePaymentOrOtpData(mojom_attributes,
                                      proto_node->content_attributes());

    int accessibility_focused_node_id_for_children =
        accessibility_focused_node_id;

    std::optional<RenderFrameInfo> render_frame_info;
    if (mojom_attributes.attribute_type ==
        blink::mojom::AIPageContentAttributeType::kIframe) {
      if (!mojom_attributes.iframe_data) {
        return base::unexpected(AIPageContentError{
            AIPageContentExtractionStatus::kMissingIframeData,
            "iframe missing iframe_data"});
      }

      const auto& iframe_data = *mojom_attributes.iframe_data;
      const auto frame_token = iframe_data.frame_token;

      // The frame may have been torn down or crashed before we got a response.
      render_frame_info =
          get_render_frame_info_.Run(source_frame_token.child_id, frame_token);
      if (!render_frame_info) {
        if (base::FeatureList::IsEnabled(
                blink::features::kAIPageContentMissingSubframesFailSilently)) {
          // If the frame was removed ignore its subtree but don't fail APC
          // generation for the whole tree.
          return base::ok();
        }
        return base::unexpected(AIPageContentError{
            AIPageContentExtractionStatus::kSubframeTornDown,
            "could not find render_frame_info for iframe"});
      }

      // Security check: Verify that the child frame is a child of the current
      // frame.
      content::RenderFrameHost* child_rfh =
          content::RenderFrameHost::FromFrameToken(
              render_frame_info->global_frame_token);
      content::RenderFrameHost* parent_rfh =
          content::RenderFrameHost::FromFrameToken(source_frame_token);
      if (child_rfh && parent_rfh &&
          child_rfh->GetParentOrOuterDocument() != parent_rfh) {
        return base::unexpected(AIPageContentError{
            AIPageContentExtractionStatus::kIframeNotChildOfCurrentFrame,
            "compromised renderer: iframe is not a child of the current "
            "frame"});
      }

      optimization_guide::proto::PageInteractionInfo*
          proto_page_interaction_info =
              page_content_proto().mutable_page_interaction_info();

      auto* proto_iframe_data =
          proto_node->mutable_content_attributes()->mutable_iframe_data();
      if (frame_token.Is<blink::RemoteFrameToken>()) {
        // RemoteFrame should have no child nodes since the content is out of
        // process.
        if (!mojom_node.children_nodes.empty()) {
          return base::unexpected(AIPageContentError{
              AIPageContentExtractionStatus::kRemoteFrameHasChildNodes,
              "remote frame contains child nodes"});
        }

        // The embedder shouldn't be providing LocalFrameData for remote frames.
        if (iframe_data.content) {
          return base::unexpected(AIPageContentError{
              AIPageContentExtractionStatus::kRemoteFrameHasInlineContent,
              "embedder incorrectly provided content for this iframe"});
        }

        auto it =
            page_content_map_->find(render_frame_info->global_frame_token);
        if (it == page_content_map_->end()) {
          // This may happen either because the remote renderer responsible for
          // this frame was destroyed before we were able to query it, because
          // the renderer did not return before a timeout, or because the
          // supplied frame token was manipulated by a compromised renderer.
          return base::ok();
        }

        return std::visit(
            absl::Overload{
                [&](const blink::mojom::AIPageContentPtr& page_content) mutable
                    -> base::expected<void, AIPageContentError> {
                  AddRendererPasswordRedactionBoxes(*page_content);
                  auto* proto_child_frame_node =
                      proto_node->add_children_nodes();

                  if (page_content->frame_data &&
                      page_content->frame_data->popup) {
                    RETURN_IF_ERROR(ConvertPopup(
                        *page_content->frame_data->popup, *render_frame_info));
                  }

                  ConvertIframeData(*render_frame_info, iframe_data,
                                    /*mojom_local_frame_data=*/
                                    *page_content->frame_data.get(),
                                    proto_iframe_data,
                                    proto_page_interaction_info);

                  RETURN_IF_ERROR(ConvertNode(
                      render_frame_info->global_frame_token,
                      *page_content->root_node,
                      GetAccessibilityFocusedNodeId(*page_content->frame_data),
                      proto_child_frame_node));

                  return base::ok();
                },
                [&](const blink::mojom::RedactedFrameMetadataPtr& r) mutable
                    -> base::expected<void, AIPageContentError> {
                  ConvertRedactedIframeData(
                      *render_frame_info, iframe_data,
                      /*mojom_redacted_frame_metadata*/ *r.get(),
                      proto_iframe_data);
                  return base::ok();
                }},
            it->second);
      } else /* this is a local frame */ {
        if (!iframe_data.content) {
          return base::unexpected(AIPageContentError{
              AIPageContentExtractionStatus::kLocalFrameMissingContent,
              "local frame missing local_frame_data or "
              "redacted_frame_metadata"});
        }

        switch (iframe_data.content->which()) {
          case blink::mojom::AIPageContentIframeContent::Tag::kLocalFrameData:
            if (iframe_data.content->get_local_frame_data() &&
                iframe_data.content->get_local_frame_data()->popup) {
              RETURN_IF_ERROR(ConvertPopup(
                  *iframe_data.content->get_local_frame_data()->popup,
                  *render_frame_info));
            }
            ConvertIframeData(*render_frame_info, iframe_data,
                              /*mojom_local_frame_data=*/
                              *iframe_data.content->get_local_frame_data(),
                              proto_iframe_data, proto_page_interaction_info);
            accessibility_focused_node_id_for_children =
                GetAccessibilityFocusedNodeId(
                    *iframe_data.content->get_local_frame_data());
            // Breaking instead of returning so we get to copy the child nodes.
            break;
          case blink::mojom::AIPageContentIframeContent::Tag::
              kRedactedFrameMetadata:
            ConvertRedactedIframeData(
                *render_frame_info, iframe_data,
                *iframe_data.content->get_redacted_frame_metadata().get(),
                proto_iframe_data);
            return base::ok();
        }
      }
    }

    // If we have discovered new redaction reasons during this conversion (e.g.,
    // from Autofill provided data), then we should not include child nodes as
    // child nodes can include content from redacted fields.
    //
    // Note that this logic can come after the iframe code above, because
    // a single node can never be both an iframe and also be redacted due to
    // form control data.
    const optimization_guide::proto::ContentAttributes& proto_attributes =
        proto_node->content_attributes();
    if (ShouldRedactContent(proto_attributes.redaction_decision())) {
      return base::ok();
    }

    // We should only get here if this is either a non-redacted local frame or a
    // regular node.
    const auto source_frame_for_children =
        render_frame_info ? render_frame_info->global_frame_token
                          : source_frame_token;
    for (const auto& mojom_child : mojom_node.children_nodes) {
      auto* proto_child = proto_node->add_children_nodes();
      RETURN_IF_ERROR(ConvertNode(source_frame_for_children, *mojom_child,
                                  accessibility_focused_node_id_for_children,
                                  proto_child));
    }

    return base::ok();
  }

  // Popup windows (annoyingly) do not have an RFH and cannot contain iframes,
  // so their traversal can be greatly simplified.
  base::expected<void, AIPageContentError> ConvertPopupNode(
      const blink::mojom::AIPageContentNode& mojom_node,
      optimization_guide::proto::ContentNode* proto_node) {
    const auto& mojom_attributes = *mojom_node.content_attributes;
    if (mojom_attributes.attribute_type ==
        blink::mojom::AIPageContentAttributeType::kIframe) {
      return base::unexpected(AIPageContentError{
          AIPageContentExtractionStatus::kUnexpectedIframeInPopup,
          "iframe is unexpected in popup"});
    }

    RETURN_IF_ERROR(ConvertAttributes(
        std::nullopt, session_, mojom_attributes,
        ShouldPopulateGeometry(
            mojom_attributes,
            /*accessibility_focused_node_id=*/kInvalidDOMNodeId),
        proto_node->mutable_content_attributes()));
    MaybeAddSensitivePaymentOrOtpData(mojom_attributes,
                                      proto_node->content_attributes());

    for (const auto& mojom_child : mojom_node.children_nodes) {
      auto* proto_child = proto_node->add_children_nodes();
      RETURN_IF_ERROR(ConvertPopupNode(*mojom_child, proto_child));
    }

    return base::ok();
  }

  base::expected<void, AIPageContentError> ConvertPopup(
      const blink::mojom::AIPageContentPopup& mojom_popup,
      const RenderFrameInfo& opener_frame_info) {
    if (!base::FeatureList::IsEnabled(
            blink::features::kAIPageContentIncludePopupWindows)) {
      return base::ok();
    }

    if (page_content_proto().has_popup_window()) {
      RecordPopupValidationStatus(
          PageContentPopupValidationStatus::kAlreadyHasPopup);
      return base::ok();
    }

    if (!opener_frame_info.has_active_popup) {
      RecordPopupValidationStatus(
          PageContentPopupValidationStatus::kNoActivePopup);
      // This could be a race condition where the popup was closed between the
      // start of extraction and the renderer's response. We skip the popup
      // but continue with the rest of the page content.
      return base::ok();
    }

    const bool verify_bounds = base::FeatureList::IsEnabled(
        features::kAnnotatedPageContentVerifyPopupBounds);

    gfx::Rect validated_bounds = mojom_popup.visible_bounding_box;
    bool is_bounds_mismatched = false;
    if (verify_bounds) {
      gfx::Rect trusted_bounds =
          GetTrustedPopupBoundsInBlinkSpace(opener_frame_info);
      if (trusted_bounds.IsEmpty()) {
        RecordPopupValidationStatus(
            PageContentPopupValidationStatus::kEmptyBounds);
        // Skip extracting the popup entirely since it is empty/unverified.
        return base::ok();
      }
      validated_bounds = trusted_bounds;

      // Tolerance in pixels to permit minor renderer-browser coordinates
      // alignment variances.
      static constexpr int kPopupBoundsTolerancePixels = 3;

      if (!AreBoundsWithinTolerance(mojom_popup.visible_bounding_box,
                                    validated_bounds,
                                    kPopupBoundsTolerancePixels)) {
        is_bounds_mismatched = true;
        RecordPopupValidationStatus(
            PageContentPopupValidationStatus::kMismatchedBounds);
      } else {
        RecordPopupValidationStatus(PageContentPopupValidationStatus::kValid);
      }
    } else {
      RecordPopupValidationStatus(PageContentPopupValidationStatus::kValid);
    }

    optimization_guide::proto::PopupWindow* popup_window =
        page_content_proto().mutable_popup_window();

    if (is_bounds_mismatched) {
      // Outside tolerance limits: skip parsing/converting the untrusted popup
      // tree entirely for security, leaving only a secure empty root node.
      popup_window->mutable_root_node();
    } else {
      // Walk the popup's DOM tree to create proto::ContentNodes.
      RETURN_IF_ERROR(ConvertPopupNode(*mojom_popup.root_node,
                                       popup_window->mutable_root_node()));
    }

    // Set the document ID to the frame which opened the popup (might be wrong,
    // because we treat a main page and its same-site iframes as the same
    // document id). We verify that the the popup is owned by the iframe.
    popup_window->mutable_opener_document_id()->set_serialized_token(
        opener_frame_info.serialized_server_token);

    popup_window->set_opener_common_ancestor_dom_node_id(
        mojom_popup.opener_dom_node_id);

    ConvertRect(validated_bounds, popup_window->mutable_visible_bounding_box());

    return base::ok();
  }

  bool actionable_mode() const LIFETIME_BOUND {
    return options_->mode ==
           blink::mojom::AIPageContentMode::kActionableElements;
  }

  // Collects redaction boxes for a frame that was not visited during the main
  // frame's tree walk (an "orphan" frame).
  void CollectRedactionBoxesForOrphanFrame(
      const blink::mojom::AIPageContent& page_content,
      content::GlobalRenderFrameHostToken frame_token) {
    AddRendererPasswordRedactionBoxes(page_content);
    if (page_content.root_node) {
      CollectRedactionBoxesForOrphanNode(frame_token, *page_content.root_node);
    }
  }

  void AddRendererPasswordRedactionBoxes(
      const blink::mojom::AIPageContent& mojom_page_content) {
    // Password boxes are emitted by the renderer and feed the final
    // screenshot redaction vector directly.
    page_content_result_->visible_bounding_boxes_for_redaction.insert(
        page_content_result_->visible_bounding_boxes_for_redaction.end(),
        mojom_page_content.visible_bounding_boxes_for_password_redaction
            .begin(),
        mojom_page_content.visible_bounding_boxes_for_password_redaction.end());
  }

 private:
  // `mojom_iframe_data` holds information about the iframe provided by the
  // embedder. It comes from the iframe node in the ContentNode tree pulled from
  // the embedder's process.
  //
  // `mojom_local_frame_data` holds information about the embedded Document.
  // This is inlined into the ContentNode tree pulled from the embedder for
  // local frames as an optimization.
  void ConvertIframeData(
      const RenderFrameInfo& render_frame_info,
      const blink::mojom::AIPageContentIframeData& mojom_iframe_data,
      const blink::mojom::AIPageContentFrameData& mojom_local_frame_data,
      optimization_guide::proto::IframeData* proto_iframe_data,
      optimization_guide::proto::PageInteractionInfo*
          proto_page_interaction_info) {
    ConvertFrameData(render_frame_info, mojom_local_frame_data,
                     proto_iframe_data->mutable_frame_data(), page_metadata(),
                     *frame_token_set_, proto_page_interaction_info,
                     page_content_result_->script_tool_ids);
  }

  // Password boxes are handled by AddRendererPasswordRedactionBoxes(). This
  // helper only deals with browser-derived sensitive payment and OTP
  // decisions, and folds them into the same final screenshot redaction
  // vector.
  void MaybeAddSensitivePaymentOrOtpData(
      const blink::mojom::AIPageContentAttributes& mojom_attributes,
      const optimization_guide::proto::ContentAttributes& proto_attributes) {
    if (proto_attributes.has_form_control_data()) {
      const auto redaction_decision = proto_attributes.redaction_decision();
      const bool should_collect_sensitive_payment =
          options_->include_sensitive_payments_for_redaction &&
          redaction_decision ==
              proto::REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD;
      const bool should_collect_otp =
          options_->include_otps_for_redaction &&
          redaction_decision == proto::REDACTION_DECISION_REDACTED_IS_OTP;
      if (!should_collect_sensitive_payment && !should_collect_otp) {
        return;
      }

      if (!mojom_attributes.geometry) {
        LOG(ERROR) << "Missing geometry for the sensitive field";
        return;
      }

      const gfx::Rect& visible_box =
          mojom_attributes.geometry->visible_bounding_box;
      if (!std::ranges::contains(
              page_content_result_->visible_bounding_boxes_for_redaction,
              visible_box)) {
        page_content_result_->visible_bounding_boxes_for_redaction.push_back(
            visible_box);
      }
    }
  }

  // See `AIPageContentAgent::ContentBuilder::AddNodeGeometry()`. When in
  // non-actionable mode, we only want to add geometry for the accessibility
  // focused node.
  bool ShouldPopulateGeometry(
      const blink::mojom::AIPageContentAttributes& mojom_attributes,
      int accessibility_focused_node_id) const {
    return actionable_mode() ||
           mojom_attributes.dom_node_id == accessibility_focused_node_id;
  }

  blink::mojom::PageMetadata& page_metadata() {
    return *page_content_result_->metadata;
  }
  optimization_guide::proto::AnnotatedPageContent& page_content_proto() {
    return page_content_result_->proto;
  }

  // Recursively walks the nodes of an orphan frame to collect redaction boxes.
  void CollectRedactionBoxesForOrphanNode(
      content::GlobalRenderFrameHostToken frame_token,
      const blink::mojom::AIPageContentNode& mojom_node) {
    const auto& mojom_attributes = *mojom_node.content_attributes;
    // Password redaction boxes are reported at the frame level and are handled
    // by `CollectRedactionBoxesForOrphanFrame()`. This helper only deals with
    // browser-derived sensitive information redactions.
    if (mojom_attributes.form_control_data) {
      proto::ContentAttributes proto_attributes;
      // Create minimal attributes to check for browser-side redaction signals.
      // The dom_node_id is the primary identifier used to look up Autofill
      // metadata for the field.
      if (mojom_attributes.dom_node_id) {
        proto_attributes.set_common_ancestor_dom_node_id(
            *mojom_attributes.dom_node_id);
      }
      proto_attributes.set_redaction_decision(
          ConvertRedactionDecision(mojom_attributes.redaction_decision));
      ConvertFormControlData(
          *mojom_attributes.form_control_data,
          mojom_attributes.redaction_decision,
          GetAutofillFieldData(frame_token, session_, proto_attributes),
          &proto_attributes);
      MaybeAddSensitivePaymentOrOtpData(mojom_attributes, proto_attributes);

      // If the node is redacted, do not walk children. This is consistent with
      // the behavior in `ConvertNode()`.
      if (ShouldRedactContent(proto_attributes.redaction_decision())) {
        return;
      }
    }

    content::GlobalRenderFrameHostToken child_frame_token = frame_token;
    if (mojom_attributes.attribute_type ==
        blink::mojom::AIPageContentAttributeType::kIframe) {
      if (mojom_attributes.iframe_data) {
        if (auto render_frame_info = get_render_frame_info_.Run(
                frame_token.child_id,
                mojom_attributes.iframe_data->frame_token)) {
          child_frame_token = render_frame_info->global_frame_token;
        }
      }
    }

    // Recurse into children.
    for (const auto& child : mojom_node.children_nodes) {
      CollectRedactionBoxesForOrphanNode(child_frame_token, *child);
    }
  }

  blink::mojom::AIPageContentOptionsPtr options_;
  raw_ref<const AIPageContentMap> page_content_map_;
  GetRenderFrameInfo get_render_frame_info_;
  raw_ref<FrameTokenSet> frame_token_set_;
  raw_ref<AIPageContentResult> page_content_result_;
  ConvertAIPageContentToProtoSession session_;
};
// LINT.ThenChange(//ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.mm:ConvertAIPageContent)

// Private helper template to handle both mutable and const traversals for
// VisitContentNodes().
template <typename ContentNodeType, typename VisitorType>
  requires std::is_same_v<std::remove_const_t<ContentNodeType>,
                          optimization_guide::proto::ContentNode>
void VisitContentNodesImpl(ContentNodeType& node,
                           std::string_view document_identifier,
                           VisitorType visitor) {
  visitor(node, document_identifier);

  // In case of an iframe, replace the document_identifier for the traversal
  // of children.
  if (node.content_attributes().has_iframe_data()) {
    const optimization_guide::proto::IframeData& iframe_data =
        node.content_attributes().iframe_data();
    if (iframe_data.has_frame_data()) {
      const optimization_guide::proto::FrameData& frame_data =
          iframe_data.frame_data();
      document_identifier = frame_data.document_identifier().serialized_token();
    }
  }

  if constexpr (std::is_const_v<std::remove_reference_t<ContentNodeType>>) {
    for (const auto& child : node.children_nodes()) {
      VisitContentNodesImpl(child, document_identifier, visitor);
    }
  } else {
    for (auto& child : *node.mutable_children_nodes()) {
      VisitContentNodesImpl(child, document_identifier, visitor);
    }
  }
}

}  // namespace

ConvertAIPageContentToProtoSession::ConvertAIPageContentToProtoSession() =
    default;
ConvertAIPageContentToProtoSession::~ConvertAIPageContentToProtoSession() =
    default;

// If a corresponding iOS APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(ConvertAIPageContentToProto)
bool IsValidRangeData(const blink::mojom::AIPageContentRangeData& range_data) {
  if (range_data.min_value.has_value() &&
      !std::isfinite(*range_data.min_value)) {
    return false;
  }
  if (range_data.max_value.has_value() &&
      !std::isfinite(*range_data.max_value)) {
    return false;
  }
  if (range_data.current_value.has_value() &&
      !std::isfinite(*range_data.current_value)) {
    return false;
  }
  if (range_data.step.has_value() &&
      (!std::isfinite(*range_data.step) || *range_data.step <= 0.0)) {
    return false;
  }
  // `min_value == max_value` is valid per the HTML range spec when `max < min`
  // clamps `max` to `min`.
  if (range_data.min_value.has_value() && range_data.max_value.has_value() &&
      *range_data.max_value < *range_data.min_value) {
    return false;
  }
  return range_data.min_value.has_value() || range_data.max_value.has_value() ||
         range_data.current_value.has_value() || range_data.step.has_value();
}

base::expected<void, AIPageContentError> ConvertAIPageContentToProto(
    blink::mojom::AIPageContentOptionsPtr main_frame_options,
    content::GlobalRenderFrameHostToken main_frame_token,
    const AIPageContentMap& page_content_map,
    GetRenderFrameInfo get_render_frame_info,
    FrameTokenSet& frame_token_set,
    optimization_guide::AIPageContentResult& page_content_result) {
  auto it = page_content_map.find(main_frame_token);
  if (it == page_content_map.end()) {
    return base::unexpected(AIPageContentError{
        AIPageContentExtractionStatus::
            kMainFrameEmptyOrDisconnectedRendererResponse,
        "could not find AIPageContent or RedactedFrameMetadata for main "
        "frame"});
  }

  const blink::mojom::AIPageContent* main_frame_page_content = nullptr;
  std::visit(absl::Overload{
                 [&main_frame_page_content](
                     const blink::mojom::AIPageContentPtr& p) mutable {
                   main_frame_page_content = p.get();
                 },
                 [](const blink::mojom::RedactedFrameMetadataPtr& r) mutable {
                   return;
                 }},
             it->second);

  if (!main_frame_page_content) {
    return base::unexpected(AIPageContentError{
        AIPageContentExtractionStatus::kMainFrameRedacted,
        "Main content frame was redacted; this should not happen."});
  }

  auto render_frame_info = get_render_frame_info.Run(
      main_frame_token.child_id, main_frame_token.frame_token);
  // The frame may have been torn down or crashed before we got a response.
  if (!render_frame_info) {
    return base::unexpected(AIPageContentError{
        AIPageContentExtractionStatus::kMainFrameTornDown,
        "could not find RenderFrameInfo for main frame"});
  }

  optimization_guide::proto::PageInteractionInfo* proto_page_interaction_info =
      page_content_result.proto.mutable_page_interaction_info();

  // Explicitly set accessibility_focused_frame to an empty string as a
  // negative signal. The presence of this field (even if empty) tells the
  // server that we have already checked all frames for accessibility focus. If
  // it were omitted, the consumers might fall back to an inefficient lookup to
  // maintain backward compatibility.
  proto_page_interaction_info->mutable_accessibility_focused_frame()
      ->set_serialized_token("");

  ConvertFrameData(*render_frame_info, *main_frame_page_content->frame_data,
                   page_content_result.proto.mutable_main_frame_data(),
                   *page_content_result.metadata, frame_token_set,
                   proto_page_interaction_info,
                   page_content_result.script_tool_ids);

  Converter converter(std::move(main_frame_options), page_content_map,
                      get_render_frame_info, frame_token_set,
                      page_content_result);
  converter.AddRendererPasswordRedactionBoxes(*main_frame_page_content);

  // Claim the singleton popup before walking child frames so the main frame
  // wins if multiple verified frames report popup data.
  if (main_frame_page_content->frame_data->popup) {
    RETURN_IF_ERROR(converter.ConvertPopup(
        *main_frame_page_content->frame_data->popup, *render_frame_info));
  }

  RETURN_IF_ERROR(converter.ConvertNode(
      main_frame_token, *main_frame_page_content->root_node,
      GetAccessibilityFocusedNodeId(*main_frame_page_content->frame_data),
      page_content_result.proto.mutable_root_node()));

  if (main_frame_page_content->page_interaction_info) {
    ConvertPageInteractionInfo(*main_frame_page_content->page_interaction_info,
                               proto_page_interaction_info);
  }

  // Password redaction boxes are collected from all frames that returned a
  // result. Normally these are handled during the `ConvertNode()` tree walk.
  // However, a compromised renderer could omit an iframe from the tree to
  // bypass redaction.
  //
  // We do this after `ConvertNode()` so that `frame_token_set` is fully
  // populated, allowing us to identify and also redact sensitive fields from
  // "orphan" frames that were not reached during the main walk.
  if (base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentRedactOrphanFrames)) {
    for (const auto& [token, content_or_redacted] : page_content_map) {
      if (!frame_token_set.contains(token)) {
        if (const auto* content_ptr =
                std::get_if<blink::mojom::AIPageContentPtr>(
                    &content_or_redacted)) {
          converter.CollectRedactionBoxesForOrphanFrame(**content_ptr, token);
        }
      }
    }
  }

  auto mode = optimization_guide::proto::ANNOTATED_PAGE_CONTENT_MODE_DEFAULT;
  if (converter.actionable_mode()) {
    mode = optimization_guide::proto::
        ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS;
  }
  page_content_result.proto.set_version(kAnnotatedPageContentVersion);
  page_content_result.proto.set_mode(mode);
  if (main_frame_page_content->emits_rendered_whitespace) {
    page_content_result.proto.set_emits_rendered_whitespace(true);
  }

  return base::ok();
}
// LINT.ThenChange(//ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.mm:ConvertAIPageContentToProto)

bool IsCoordinateInNode(
    const gfx::Point& coordinate,
    const optimization_guide::proto::ContentAttributes& node_attributes) {
  // `coordinate` is expected to be in the same coordinate space as the APC
  // geometry in `node_attributes`. See FindNodeAtPoint() in the header for
  // the canonical coordinate space contract.
  if (!node_attributes.geometry().has_visible_bounding_box()) {
    return false;
  }
  const auto& bounds = node_attributes.geometry().visible_bounding_box();
  return coordinate.x() >= bounds.x() && coordinate.y() >= bounds.y() &&
         coordinate.x() < bounds.x() + bounds.width() &&
         coordinate.y() < bounds.y() + bounds.height();
}

// Recursive helper function to find the document identifier and the topmost
// node for a coordinate. Performs a depth first search on current root node
// and if the hit node is an iframe recurse into it.
std::optional<TargetNodeInfo> FindNodeAtPointRecursive(
    const optimization_guide::proto::DocumentIdentifier&
        current_document_identifier,
    const optimization_guide::proto::ContentNode* current_root_node,
    const gfx::Point& coordinate,
    std::optional<TargetNodeInfo> prev_target_node_info) {
  std::vector<const optimization_guide::proto::ContentNode*> nodes_for_walk;
  int highest_z_order = std::numeric_limits<int>::min();
  const optimization_guide::proto::ContentNode*
      highest_z_order_node_in_document = nullptr;

  nodes_for_walk.push_back(current_root_node);
  while (!nodes_for_walk.empty()) {
    const optimization_guide::proto::ContentNode* node = nodes_for_walk.back();
    nodes_for_walk.pop_back();

    if (IsCoordinateInNode(coordinate, node->content_attributes()) &&
        node->content_attributes()
            .interaction_info()
            .has_document_scoped_z_order() &&
        highest_z_order < node->content_attributes()
                              .interaction_info()
                              .document_scoped_z_order()) {
      // If current node's z-order is higher, it becomes the new candidate.
      highest_z_order = node->content_attributes()
                            .interaction_info()
                            .document_scoped_z_order();
      highest_z_order_node_in_document = node;
    }

    // APC proto includes iframe contents as nodes under the iframe node. We
    // will first complete search within current document before recursing into
    // child frames.
    if (node->content_attributes().has_iframe_data()) {
      continue;
    }

    for (const optimization_guide::proto::ContentNode& child :
         node->children_nodes()) {
      nodes_for_walk.push_back(&child);
    }
  }

  // If no node in the current document context matches, return the target found
  // in the last recursive step.
  if (!highest_z_order_node_in_document) {
    return prev_target_node_info;
  }

  // The highest z-order node is not an iframe, so it's the target within the
  // current document.
  if (!highest_z_order_node_in_document->content_attributes()
           .has_iframe_data()) {
    return {{current_document_identifier, highest_z_order_node_in_document}};
  }

  // An iframe content node should have exactly 1 child node, i.e. the iframe's
  // root node. Otherwise fail silently since the data is coming from an
  // untrusted renderer.
  if (highest_z_order_node_in_document->children_nodes_size() != 1) {
    return std::nullopt;
  }
  return FindNodeAtPointRecursive(
      highest_z_order_node_in_document->content_attributes()
          .iframe_data()
          .frame_data()
          .document_identifier(),
      // Pass the root of iframe's content.
      &highest_z_order_node_in_document->children_nodes(0), coordinate,
      // This is the iframe node target in case no nodes in the iframe matches
      // the coordinate.
      {{current_document_identifier, highest_z_order_node_in_document}});
}

std::optional<optimization_guide::TargetNodeInfo> FindNodeAtPoint(
    const optimization_guide::proto::AnnotatedPageContent&
        annotated_page_content,
    const gfx::Point& coordinate) {
  // If we have a popup, search it first. Popups are always on top.
  if (base::FeatureList::IsEnabled(
          blink::features::kAIPageContentIncludePopupWindows) &&
      annotated_page_content.has_popup_window()) {
    std::optional<optimization_guide::TargetNodeInfo> target_node =
        FindNodeAtPointRecursive(
            annotated_page_content.popup_window().opener_document_id(),
            &annotated_page_content.popup_window().root_node(), coordinate,
            std::nullopt);
    if (target_node.has_value()) {
      return target_node;
    }
  }
  return FindNodeAtPointRecursive(
      annotated_page_content.main_frame_data().document_identifier(),
      &annotated_page_content.root_node(), coordinate, std::nullopt);
}

// Recursively searches the tree for a node with target_node_id in a frame with
// matching document identifier. Since the node id is unique per document, the
// search stops and returns as soon as the node is found in that document.
std::optional<TargetNodeInfo> FindNodeWithIDRecursive(
    const proto::ContentNode& current_node,
    const proto::DocumentIdentifier& current_doc_id,
    const std::string_view target_document_identifier,
    const int target_node_id) {
  if (current_node.has_content_attributes() &&
      current_node.content_attributes().has_common_ancestor_dom_node_id() &&
      current_node.content_attributes().common_ancestor_dom_node_id() ==
          target_node_id &&
      current_doc_id.serialized_token() == target_document_identifier) {
    return TargetNodeInfo{current_doc_id, &current_node};
  }

  // If this node is an iframe, its children has the iframe's document
  // identifier.
  const proto::DocumentIdentifier* child_context_doc_id = &current_doc_id;
  if (current_node.has_content_attributes() &&
      current_node.content_attributes().has_iframe_data() &&
      current_node.content_attributes().iframe_data().has_frame_data() &&
      current_node.content_attributes()
          .iframe_data()
          .frame_data()
          .has_document_identifier()) {
    child_context_doc_id = &current_node.content_attributes()
                                .iframe_data()
                                .frame_data()
                                .document_identifier();
  }

  for (const auto& child_node : current_node.children_nodes()) {
    std::optional<TargetNodeInfo> result =
        FindNodeWithIDRecursive(child_node, *child_context_doc_id,
                                target_document_identifier, target_node_id);
    if (result) {
      return result;
    }
  }

  return std::nullopt;
}

std::optional<TargetNodeInfo> FindNodeWithID(
    const proto::AnnotatedPageContent& annotated_page_content,
    const std::string_view document_identifier,
    const int content_node_id) {
  // If we have a popup, check it first.
  if (base::FeatureList::IsEnabled(
          blink::features::kAIPageContentIncludePopupWindows) &&
      annotated_page_content.has_popup_window() &&
      annotated_page_content.popup_window().has_opener_document_id()) {
    std::optional<TargetNodeInfo> target = FindNodeWithIDRecursive(
        annotated_page_content.popup_window().root_node(),
        annotated_page_content.popup_window().opener_document_id(),
        annotated_page_content.popup_window()
            .opener_document_id()
            .serialized_token(),
        content_node_id);
    if (target) {
      return target;
    }
  }

  // Validate the apc first.
  if (!annotated_page_content.has_root_node() ||
      !annotated_page_content.has_main_frame_data() ||
      !annotated_page_content.main_frame_data().has_document_identifier()) {
    return std::nullopt;
  }

  const proto::DocumentIdentifier& main_frame_doc_id =
      annotated_page_content.main_frame_data().document_identifier();

  return FindNodeWithIDRecursive(annotated_page_content.root_node(),
                                 main_frame_doc_id, document_identifier,
                                 content_node_id);
}

content::RenderFrameHost* GetRenderFrameForDocumentIdentifier(
    content::WebContents& web_contents,
    std::string_view target_document_token) {
  content::RenderFrameHost* render_frame = nullptr;
  web_contents.ForEachRenderFrameHostWithAction(
      [&target_document_token, &render_frame](content::RenderFrameHost* rfh) {
        // Skip inactive frame and its children.
        if (!rfh->IsActive()) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        auto* user_data =
            DocumentIdentifierUserData::GetForCurrentDocument(rfh);
        if (user_data &&
            user_data->serialized_token() == target_document_token) {
          render_frame = rfh;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return render_frame;
}

content::RenderFrameHost* GetRenderFrameHostForToken(
    int renderer_process_id,
    blink::FrameToken frame_token) {
  if (frame_token.Is<blink::RemoteFrameToken>()) {
    return content::RenderFrameHost::FromPlaceholderToken(
        renderer_process_id, frame_token.GetAs<blink::RemoteFrameToken>());
  } else {
    return content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            renderer_process_id, frame_token.GetAs<blink::LocalFrameToken>()));
  }
}

RenderFrameInfo::RenderFrameInfo() = default;
RenderFrameInfo::RenderFrameInfo(const RenderFrameInfo& other) = default;
RenderFrameInfo::~RenderFrameInfo() = default;

GURL GetURLForFrameMetadata(const GURL& committed_url,
                            const url::Origin& committed_origin) {
  // We could always rely on the origin but the full path of the URL is
  // important if it's not an opaque origin.
  if (committed_origin.opaque()) {
    return committed_origin.GetTupleOrPrecursorTupleIfOpaque().GetURL();
  }
  return committed_url;
}

void VisitContentNodes(
    optimization_guide::proto::ContentNode& node,
    std::string_view document_identifier,
    base::FunctionRef<void(optimization_guide::proto::ContentNode& node,
                           std::string_view document_identifier)> visitor) {
  VisitContentNodesImpl(node, document_identifier, visitor);
}

void VisitContentNodes(
    const optimization_guide::proto::ContentNode& node,
    std::string_view document_identifier,
    base::FunctionRef<void(const optimization_guide::proto::ContentNode& node,
                           std::string_view document_identifier)> visitor) {
  VisitContentNodesImpl(node, document_identifier, visitor);
}

void ComputeContentNodeMetrics(
    const optimization_guide::proto::ContentNode& content_node,
    ContentNodeMetrics* metrics) {
  bool is_previous_char_whitespace = true;
  for (base::i18n::UTF8CharIterator iter(
           content_node.content_attributes().text_data().text_content());
       metrics->word_count < kMaxWordLimitForMetrics && !iter.end();
       iter.Advance()) {
    bool is_current_char_whitespace = base::IsUnicodeWhitespace(iter.get());
    if (is_previous_char_whitespace && !is_current_char_whitespace) {
      // Count the start of the word.
      ++metrics->word_count;
    }
    is_previous_char_whitespace = is_current_char_whitespace;
  }
  metrics->node_count += 1;

  for (const optimization_guide::proto::ContentNode& child :
       content_node.children_nodes()) {
    ComputeContentNodeMetrics(child, metrics);
    if (metrics->node_count >= kMaxNodeLimitForMetrics) {
      break;
    }
  }
}

}  // namespace optimization_guide
