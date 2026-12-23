// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.h"

#import <cmath>
#import <cstdint>
#import <string_view>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/string_number_conversions.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/payments/payments_autofill_client.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/optimization_guide/core/optimization_guide_features.h"
#import "components/optimization_guide/core/page_content_proto_serializer.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/frame_grafter.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_utils.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "net/base/schemeful_site.h"
#import "ui/gfx/geometry/rect.h"
#import "ui/gfx/geometry/vector2d.h"
#import "url/gurl.h"

// TODO(crbug.com/464473686): Measure interesting error cases.

namespace {

// If a corresponding Blink APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(ConvertAIPageContent)

// APC JSON Keys Used in Extraction.
constexpr char kAttributeTypeKey[] = "attributeType";
constexpr char kContentAttributesKey[] = "contentAttributes";
constexpr char kTextInfoKey[] = "textInfo";
constexpr char kTextContentKey[] = "textContent";
constexpr char kTextStyleKey[] = "textStyle";
constexpr char kHasEmphasisKey[] = "hasEmphasis";
constexpr char kTextSizeKey[] = "textSize";
constexpr char kColorKey[] = "color";
constexpr char kPreservesWhitespaceKey[] = "preservesWhitespace";
constexpr char kAnchorDataKey[] = "anchorData";
constexpr char kUrlKey[] = "url";
constexpr char kRelKey[] = "rel";
constexpr char kImageInfoKey[] = "imageInfo";
constexpr char kImageCaptionKey[] = "imageCaption";
constexpr char kAnnotatedRolesKey[] = "annotatedRoles";
constexpr char kIframeDataKey[] = "iframeData";
constexpr char kTableDataKey[] = "tableData";
constexpr char kTableNameKey[] = "tableName";
constexpr char kTableRowDataKey[] = "tableRowData";
constexpr char kRowTypeKey[] = "rowType";
constexpr char kCanvasDataKey[] = "canvasData";
constexpr char kVideoDataKey[] = "videoData";
constexpr char kAriaRoleKey[] = "ariaRole";
constexpr char kLayoutSizeKey[] = "layoutSize";
constexpr char kWidthKey[] = "width";
constexpr char kHeightKey[] = "height";
constexpr char kRemoteFrameTokenKey[] = "remoteFrameToken";
constexpr char kLocalFrameTokenKey[] = "localFrameToken";
constexpr char kTokenValueKey[] = "value";
constexpr char kContentKey[] = "content";
constexpr char kLocalFrameDataKey[] = "localFrameData";
constexpr char kRedactedFrameMetadataKey[] = "redactedFrameMetadata";
constexpr char kReasonKey[] = "reason";
constexpr char kSourceURLKey[] = "sourceUrl";
constexpr char kTitleKey[] = "title";
constexpr char kContainsPaidContentKey[] = "containsPaidContent";
constexpr char kChildrenNodesKey[] = "childrenNodes";
constexpr char kDomNodeIdKey[] = "domNodeId";
constexpr char kLabelForDomNodeIdKey[] = "labelForDomNodeId";
constexpr char kFrameInteractionInfoKey[] = "frameInteractionInfo";
constexpr char kSelectionKey[] = "selection";
constexpr char kStartDomNodeIdKey[] = "startDomNodeId";
constexpr char kStartOffsetKey[] = "startOffset";
constexpr char kEndDomNodeIdKey[] = "endDomNodeId";
constexpr char kEndOffsetKey[] = "endOffset";
constexpr char kSelectedTextKey[] = "selectedText";
constexpr char kFocusedDomNodeIdKey[] = "focusedDomNodeId";
constexpr char kDocumentIdKey[] = "documentId";
constexpr char kFormControlDataKey[] = "formControlData";
constexpr char kFormControlTypeKey[] = "formControlType";
constexpr char kFieldNameKey[] = "fieldName";
constexpr char kFieldValueKey[] = "fieldValue";
constexpr char kSelectOptionsKey[] = "selectOptions";
constexpr char kOptionValueKey[] = "value";
constexpr char kOptionTextKey[] = "text";
constexpr char kIsSelectedKey[] = "isSelected";
constexpr char kIsDisabledKey[] = "disabled";
constexpr char kPlaceholderKey[] = "placeholder";
constexpr char kIsCheckedKey[] = "isChecked";
constexpr char kIsRequiredKey[] = "isRequired";
constexpr char kIsReadonlyKey[] = "isReadonly";
constexpr char kHasDatalistKey[] = "hasDatalist";
constexpr char kAriaAutocompleteKey[] = "ariaAutocomplete";
constexpr char kRedactionDecisionKey[] = "redactionDecision";
constexpr char kFormDataKey[] = "formData";
constexpr char kFormNameKey[] = "formName";
constexpr char kFormActionUrlKey[] = "actionUrl";
constexpr char kNodeInteractionInfoKey[] = "nodeInteractionInfo";
constexpr char kScrollerInfoKey[] = "scrollerInfo";
constexpr char kScrollingBoundsKey[] = "scrollingBounds";
constexpr char kVisibleAreaKey[] = "visibleArea";
constexpr char kUserScrollableHorizontalKey[] = "userScrollableHorizontal";
constexpr char kUserScrollableVerticalKey[] = "userScrollableVertical";
constexpr char kXKey[] = "x";
constexpr char kYKey[] = "y";
constexpr char kIsFocusableKey[] = "isFocusable";
constexpr char kClickabilityReasonsKey[] = "clickabilityReasons";
constexpr char kInteractionDisabledReasonsKey[] = "interactionDisabledReasons";
constexpr char kIsDisabledInteractionKey[] = "isDisabled";
constexpr char kDocumentScopedZOrderKey[] = "documentScopedZOrder";
constexpr char kMediaDataKey[] = "mediaData";
constexpr char kMediaDataTypeKey[] = "mediaDataType";
constexpr char kDurationMillisecondsKey[] = "durationMilliseconds";
constexpr char kCurrentPositionMillisecondsKey[] =
    "currentPositionMilliseconds";
constexpr char kIsPlayingKey[] = "isPlaying";
constexpr char kLabelKey[] = "label";
constexpr char kGeometryKey[] = "geometry";
constexpr char kOuterBoundingBoxKey[] = "outerBoundingBox";
constexpr char kVisibleBoundingBoxKey[] = "visibleBoundingBox";
constexpr char kFragmentVisibleBoundingBoxesKey[] =
    "fragmentVisibleBoundingBoxes";
constexpr char kCssPositionKey[] = "cssPosition";
constexpr char kIsFocusedDocumentKey[] = "isFocusedDocument";
constexpr char kRangeDataKey[] = "rangeData";
constexpr char kMinValueKey[] = "minValue";
constexpr char kMaxValueKey[] = "maxValue";
constexpr char kCurrentValueKey[] = "currentValue";
constexpr char kStepKey[] = "step";

// Values matching the `RedactedFrameMetadata.Reason` enum in
// components/content_extraction/core/resources/page_content_types.ts.
constexpr int kRedactedFrameReasonCrossSite = 1;
constexpr int kRedactedFrameReasonCrossOrigin = 2;

// Returns `value` truncated to `T` when `value` is an integer or double within
// `T`'s representable range, or `std::nullopt` otherwise.
template <typename T = int>
std::optional<T> ReadJsNumber(const base::Value& value) {
  std::optional<double> double_value = value.GetIfDouble();
  const bool is_in_range = double_value.has_value() &&
                           base::IsValueInRangeForNumericType<T>(*double_value);
  if (!is_in_range) {
    return std::nullopt;
  }

  return base::checked_cast<T>(*double_value);
}

// Returns the numeric entry at `key` in `dict` truncated to `T` when within
// `T`'s representable range, or `std::nullopt` if missing, non-numeric, or out
// of range.
template <typename T = int>
std::optional<T> ReadJsNumber(const base::DictValue& dict,
                              std::string_view key) {
  const base::Value* value = dict.Find(key);
  if (!value) {
    return std::nullopt;
  }

  return ReadJsNumber<T>(*value);
}

// Returns true when all four coordinates are 0.
bool IsZeroRect(const optimization_guide::proto::BoundingRect& rect) {
  return rect.x() == 0 && rect.y() == 0 && rect.width() == 0 &&
         rect.height() == 0;
}

bool IsZeroRect(const gfx::Rect& rect) {
  return rect == gfx::Rect();
}

// Reads a token value from the `iframe_data` dictionary under the specified
// `key`. Returns an optional string that is only set if the token is found and
// is not empty.
std::optional<std::string> GetTokenValueFromIframeData(
    const base::DictValue& iframe_data,
    std::string_view key) {
  if (const base::DictValue* token_dict = iframe_data.FindDict(key)) {
    if (const std::string* token_string =
            token_dict->FindString(kTokenValueKey)) {
      return *token_string;
    }
  }
  return std::nullopt;
}

// Populates the text data of a content `destination_node` from the `text_data`
// content.
void PopulateTextData(
    const base::DictValue& text_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const std::string* text_content = text_data.FindString(kTextContentKey)) {
    destination_node->mutable_content_attributes()
        ->mutable_text_data()
        ->set_text_content(*text_content);
  }

  // Handle Emphasis, Text Size, and Color. Allocate `text_style` once to match
  // desktop's `ConvertTextInfo` even when all fields are default or unparsed.
  if (const base::DictValue* text_style = text_data.FindDict(kTextStyleKey)) {
    optimization_guide::proto::TextStyle* proto_text_style =
        destination_node->mutable_content_attributes()
            ->mutable_text_data()
            ->mutable_text_style();
    std::optional<bool> has_emphasis = text_style->FindBool(kHasEmphasisKey);
    if (has_emphasis && *has_emphasis) {
      proto_text_style->set_has_emphasis(true);
    }
    std::optional<int> text_size = ReadJsNumber(*text_style, kTextSizeKey);
    if (text_size && optimization_guide::proto::TextSize_IsValid(*text_size) &&
        *text_size !=
            optimization_guide::proto::TextSize::TEXT_SIZE_M_DEFAULT) {
      proto_text_style->set_text_size(
          static_cast<optimization_guide::proto::TextSize>(*text_size));
    }

    if (const std::string* color_str = text_style->FindString(kColorKey)) {
      uint32_t color_val = 0;
      if (base::StringToUint(*color_str, &color_val)) {
        proto_text_style->set_color(color_val);
      }
    }

    if (text_style->FindBool(kPreservesWhitespaceKey).value_or(false)) {
      destination_node->mutable_content_attributes()
          ->mutable_text_data()
          ->mutable_text_style()
          ->set_preserves_whitespace(true);
    }
  }
}

// Populates the anchor data of the `destination_node` from the
// `anchor_data` content.
void PopulateAnchorData(
    const base::DictValue& anchor_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const std::string* url = anchor_data.FindString(kUrlKey)) {
    destination_node->mutable_content_attributes()
        ->mutable_anchor_data()
        ->set_url(*url);
  }
  if (const base::ListValue* rels = anchor_data.FindList(kRelKey)) {
    for (const base::Value& rel : *rels) {
      std::optional<int> rel_value = ReadJsNumber(rel);
      if (rel_value &&
          optimization_guide::proto::AnchorRel_IsValid(*rel_value)) {
        destination_node->mutable_content_attributes()
            ->mutable_anchor_data()
            ->add_rel(
                static_cast<optimization_guide::proto::AnchorRel>(*rel_value));
      }
    }
  }
}

// Populates the image data of the `destination_node` from the
// `image_data` content.
void PopulateImageData(
    const base::DictValue& image_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const std::string* image_caption =
          image_data.FindString(kImageCaptionKey)) {
    destination_node->mutable_content_attributes()
        ->mutable_image_data()
        ->set_image_caption(*image_caption);
  }
}

// Populates the canvas data of the `destination_node` from the
// `canvas_data` content.
void PopulateCanvasData(
    const base::DictValue& canvas_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const base::DictValue* layout_size =
          canvas_data.FindDict(kLayoutSizeKey)) {
    if (std::optional<int> width = ReadJsNumber(*layout_size, kWidthKey)) {
      destination_node->mutable_content_attributes()
          ->mutable_canvas_data()
          ->set_layout_width(*width);
    }
    if (std::optional<int> height = ReadJsNumber(*layout_size, kHeightKey)) {
      destination_node->mutable_content_attributes()
          ->mutable_canvas_data()
          ->set_layout_height(*height);
    }
  }
}

// Populates the video data of the `destination_node` from the
// `video_data` content.
void PopulateVideoData(
    const base::DictValue& video_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const std::string* url = video_data.FindString(kUrlKey)) {
    destination_node->mutable_content_attributes()
        ->mutable_video_data()
        ->set_url(*url);
  }
}

// Populates `destination_frame_data`'s media data from the `media_data`
// content.
void PopulateMediaData(
    const base::DictValue& media_data,
    optimization_guide::proto::FrameData* destination_frame_data) {
  optimization_guide::proto::MediaData* media_data_proto =
      destination_frame_data->mutable_media_data();

  if (std::optional<int> media_type =
          ReadJsNumber(media_data, kMediaDataTypeKey)) {
    if (optimization_guide::proto::MediaDataType_IsValid(*media_type)) {
      media_data_proto->set_media_data_type(
          static_cast<optimization_guide::proto::MediaDataType>(*media_type));
    }
  }

  if (std::optional<int64_t> duration =
          ReadJsNumber<int64_t>(media_data, kDurationMillisecondsKey)) {
    media_data_proto->set_duration_milliseconds(*duration);
  }

  if (std::optional<int64_t> position =
          ReadJsNumber<int64_t>(media_data, kCurrentPositionMillisecondsKey)) {
    media_data_proto->set_current_position_milliseconds(*position);
  }

  media_data_proto->set_is_playing(
      media_data.FindBool(kIsPlayingKey).value_or(false));
}

// Populates the given `destination_frame_data` from the `local_frame_data`
// JSON dictionary content representing the frame data extracted from the
// renderer. Returns a FrameDataNodeResult containing the focus state.
FrameDataNodeResult PopulateFrameData(
    const base::DictValue& local_frame_data,
    optimization_guide::proto::FrameData* destination_frame_data,
    const url::Origin& origin) {
  // Always populate the security origin.
  optimization_guide::SecurityOriginSerializer::Serialize(
      origin, destination_frame_data->mutable_security_origin());

  if (const std::string* url_ptr = local_frame_data.FindString(kSourceURLKey)) {
    GURL url(*url_ptr);
    if (url.is_valid() && url.SchemeIs(url::kDataScheme)) {
      destination_frame_data->set_url("data:");
    } else {
      destination_frame_data->set_url(*url_ptr);
    }
  }

  if (const std::string* title_ptr = local_frame_data.FindString(kTitleKey)) {
    destination_frame_data->set_title(*title_ptr);
  }

  std::optional<bool> contains_paid_content =
      local_frame_data.FindBool(kContainsPaidContentKey);
  if (contains_paid_content && *contains_paid_content) {
    destination_frame_data->mutable_paid_content_metadata()
        ->set_contains_paid_content(true);
  }

  const base::DictValue* interaction_info_dict =
      local_frame_data.FindDict(kFrameInteractionInfoKey);
  if (interaction_info_dict) {
    if (std::optional<int> focused_dom_node_id =
            ReadJsNumber(*interaction_info_dict, kFocusedDomNodeIdKey)) {
      destination_frame_data->mutable_frame_interaction_info()
          ->set_focused_node_id(*focused_dom_node_id);
    }

    const base::DictValue* selection_dict =
        interaction_info_dict->FindDict(kSelectionKey);
    if (selection_dict) {
      optimization_guide::proto::Selection* selection =
          destination_frame_data->mutable_frame_interaction_info()
              ->mutable_selection();

      if (std::optional<int> start_node_id =
              ReadJsNumber(*selection_dict, kStartDomNodeIdKey)) {
        selection->set_start_node_id(*start_node_id);
      }

      if (std::optional<int> start_offset =
              ReadJsNumber(*selection_dict, kStartOffsetKey)) {
        selection->set_start_offset(*start_offset);
      }

      if (std::optional<int> end_node_id =
              ReadJsNumber(*selection_dict, kEndDomNodeIdKey)) {
        selection->set_end_node_id(*end_node_id);
      }

      if (std::optional<int> end_offset =
              ReadJsNumber(*selection_dict, kEndOffsetKey)) {
        selection->set_end_offset(*end_offset);
      }

      if (const std::string* selected_text =
              selection_dict->FindString(kSelectedTextKey)) {
        selection->set_selected_text(*selected_text);
      }
    }
  }

  const std::string* document_id_ptr =
      local_frame_data.FindString(kDocumentIdKey);
  if (document_id_ptr && !document_id_ptr->empty()) {
    destination_frame_data->mutable_document_identifier()->set_serialized_token(
        *document_id_ptr);
  }

  if (const base::DictValue* media_data =
          local_frame_data.FindDict(kMediaDataKey)) {
    PopulateMediaData(*media_data, destination_frame_data);
  }

  return {.is_focused =
              local_frame_data.FindBool(kIsFocusedDocumentKey).value_or(false)};
}

// Populates the iframe data of the `destination_node` from the
// `iframe_data` content. Calls `on_frame_extracted` with the extracted frame.
void PopulateIframeData(
    const base::DictValue& iframe_data,
    optimization_guide::proto::ContentNode* destination_node,
    const url::Origin& origin,
    const base::RepeatingCallback<void(bool is_focused,
                                       const std::string& document_id)>&
        on_frame_extracted) {
  if (const base::DictValue* content = iframe_data.FindDict(kContentKey)) {
    if (const base::DictValue* local_frame_data =
            content->FindDict(kLocalFrameDataKey)) {
      optimization_guide::proto::FrameData* node_frame_data =
          destination_node->mutable_content_attributes()
              ->mutable_iframe_data()
              ->mutable_frame_data();
      FrameDataNodeResult result =
          PopulateFrameData(*local_frame_data, node_frame_data, origin);
      if (on_frame_extracted) {
        on_frame_extracted.Run(
            result.is_focused,
            node_frame_data->document_identifier().serialized_token());
      }
    } else if (const base::DictValue* redacted_frame_metadata =
                   content->FindDict(kRedactedFrameMetadataKey)) {
      optimization_guide::proto::IframeData::RedactedFrameMetadata*
          proto_metadata = destination_node->mutable_content_attributes()
                               ->mutable_iframe_data()
                               ->mutable_redacted_frame_metadata();
      auto reason = optimization_guide::proto::
          IframeData_RedactedFrameMetadata_Reason_REASON_UNSPECIFIED;
      if (std::optional<int> reason_val =
              ReadJsNumber(*redacted_frame_metadata, kReasonKey)) {
        switch (*reason_val) {
          case kRedactedFrameReasonCrossSite:
            reason = optimization_guide::proto::
                IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE;
            break;
          case kRedactedFrameReasonCrossOrigin:
            reason = optimization_guide::proto::
                IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_ORIGIN;
            break;
        }
      }
      proto_metadata->set_reason(reason);
    }
  }
}

// Populates the table data of the `destination_node` from the
// `table_data` content.
void PopulateTableData(
    const base::DictValue& table_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (const std::string* table_name = table_data.FindString(kTableNameKey)) {
    destination_node->mutable_content_attributes()
        ->mutable_table_data()
        ->set_table_name(*table_name);
  }
}

// Populates the table row data of the `destination_node` from the
// `table_row_data` content.
void PopulateTableRowData(
    const base::DictValue& table_row_data,
    optimization_guide::proto::ContentNode* destination_node) {
  if (std::optional<int> row_type = ReadJsNumber(table_row_data, kRowTypeKey)) {
    if (optimization_guide::proto::TableRowType_IsValid(*row_type)) {
      destination_node->mutable_content_attributes()
          ->mutable_table_row_data()
          ->set_type(
              static_cast<optimization_guide::proto::TableRowType>(*row_type));
    }
  }
}

// Populates the Autofill data associated with `dom_node_id` into
// `proto_form_control_data`.
void PopulateAutofillData(
    int32_t dom_node_id,
    AutofillExtractionContext* autofill_context,
    optimization_guide::proto::FormControlData* proto_form_control_data) {
  if (!autofill_context || !proto_form_control_data) {
    return;
  }

  std::optional<AutofillFieldMetadata> autofill_metadata =
      GetAutofillFieldData(dom_node_id, *autofill_context);
  if (!autofill_metadata) {
    return;
  }

  proto_form_control_data->set_autofill_section_id(
      autofill_metadata->section_id);
  proto_form_control_data->add_coarse_autofill_field_type(
      autofill_metadata->coarse_field_type);

  if (autofill_metadata->redaction_reason ==
          AutofillFieldRedactionReason::kShouldRedactForPayments &&
      !autofill_context->extract_autofill_credit_card_redactions) {
    return;
  }

  if (autofill_metadata->redaction_reason ==
          AutofillFieldRedactionReason::kShouldRedactForOtp &&
      !autofill_context->extract_autofill_otp_redactions) {
    return;
  }

  // Prioritize existing redaction decisions (e.g., from JS) over Autofill.
  if (proto_form_control_data->redaction_decision() !=
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY) {
    return;
  }

  optimization_guide::proto::RedactionDecision autofill_redaction_decision =
      ConvertAutofillFieldRedactionReason(*proto_form_control_data,
                                          autofill_metadata->redaction_reason);

  if (autofill_redaction_decision ==
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY) {
    return;
  }

  proto_form_control_data->set_redaction_decision(autofill_redaction_decision);

  if (ShouldRedactContent(proto_form_control_data->redaction_decision(),
                          *autofill_context)) {
    proto_form_control_data->clear_field_value();
  }
}

// Populates the form control data of the `destination_node` from the
// `form_control_data` content. `autofill_context` is optional and, if provided,
// used to populate Autofill form data and apply redaction.
void PopulateFormControlData(
    const base::DictValue& form_control_data,
    AutofillExtractionContext* autofill_context,
    optimization_guide::proto::ContentNode* destination_node) {
  optimization_guide::proto::FormControlData* proto_form_control_data =
      destination_node->mutable_content_attributes()
          ->mutable_form_control_data();

  if (std::optional<int> form_control_type =
          ReadJsNumber(form_control_data, kFormControlTypeKey)) {
    if (optimization_guide::proto::FormControlType_IsValid(
            *form_control_type)) {
      proto_form_control_data->set_form_control_type(
          static_cast<optimization_guide::proto::FormControlType>(
              *form_control_type));
    }
  }

  if (const std::string* field_name =
          form_control_data.FindString(kFieldNameKey)) {
    proto_form_control_data->set_field_name(*field_name);
  }

  if (const std::string* field_value =
          form_control_data.FindString(kFieldValueKey)) {
    proto_form_control_data->set_field_value(*field_value);
  }

  if (const std::string* placeholder =
          form_control_data.FindString(kPlaceholderKey)) {
    proto_form_control_data->set_placeholder(*placeholder);
  }

  proto_form_control_data->set_is_checked(
      form_control_data.FindBool(kIsCheckedKey).value_or(false));

  proto_form_control_data->set_is_required(
      form_control_data.FindBool(kIsRequiredKey).value_or(false));

  proto_form_control_data->set_is_readonly(
      form_control_data.FindBool(kIsReadonlyKey).value_or(false));

  proto_form_control_data->set_has_datalist(
      form_control_data.FindBool(kHasDatalistKey).value_or(false));

  if (std::optional<int> aria_autocomplete =
          ReadJsNumber(form_control_data, kAriaAutocompleteKey)) {
    if (optimization_guide::proto::AriaAutocomplete_IsValid(
            *aria_autocomplete) &&
        *aria_autocomplete !=
            optimization_guide::proto::ARIA_AUTOCOMPLETE_UNSPECIFIED) {
      proto_form_control_data->set_aria_autocomplete(
          static_cast<optimization_guide::proto::AriaAutocomplete>(
              *aria_autocomplete));
    }
  }

  if (std::optional<int> redaction_decision =
          ReadJsNumber(form_control_data, kRedactionDecisionKey)) {
    if (optimization_guide::proto::RedactionDecision_IsValid(
            *redaction_decision)) {
      proto_form_control_data->set_redaction_decision(
          static_cast<optimization_guide::proto::RedactionDecision>(
              *redaction_decision));
    }
  }

  if (const base::ListValue* select_options =
          form_control_data.FindList(kSelectOptionsKey)) {
    for (const base::Value& option_value : *select_options) {
      if (option_value.is_dict()) {
        const base::DictValue* option_dict = &option_value.GetDict();
        optimization_guide::proto::SelectOption* proto_select_option =
            proto_form_control_data->add_select_options();

        if (const std::string* value =
                option_dict->FindString(kOptionValueKey)) {
          proto_select_option->set_value(*value);
        }
        if (const std::string* text = option_dict->FindString(kOptionTextKey)) {
          proto_select_option->set_text(*text);
        }
        proto_select_option->set_is_selected(
            option_dict->FindBool(kIsSelectedKey).value_or(false));
        proto_select_option->set_is_disabled(
            option_dict->FindBool(kIsDisabledKey).value_or(false));
      }
    }
  }

  if (destination_node->content_attributes()
          .has_common_ancestor_dom_node_id()) {
    PopulateAutofillData(
        destination_node->content_attributes().common_ancestor_dom_node_id(),
        autofill_context, proto_form_control_data);
  }
}

// Populates the range data of `destination_node` from `range_data`, validating
// finite values, positive `step`, and `max_value >= min_value` and omitting
// `current_value` unless `destination_node` has
// `REDACTION_DECISION_NO_REDACTION_NECESSARY` (matching
// `page_content_proto_util.cc`).
void PopulateRangeData(
    const base::DictValue& range_data,
    optimization_guide::proto::ContentNode* destination_node) {
  const std::optional<double> min_value =
      ReadJsNumber<double>(range_data, kMinValueKey);
  const std::optional<double> max_value =
      ReadJsNumber<double>(range_data, kMaxValueKey);
  const std::optional<double> current_value =
      ReadJsNumber<double>(range_data, kCurrentValueKey);
  const std::optional<double> step = ReadJsNumber<double>(range_data, kStepKey);

  if ((min_value.has_value() && !std::isfinite(*min_value)) ||
      (max_value.has_value() && !std::isfinite(*max_value)) ||
      (current_value.has_value() && !std::isfinite(*current_value))) {
    return;
  }
  if (step.has_value() && (!std::isfinite(*step) || *step <= 0.0)) {
    return;
  }
  if (min_value.has_value() && max_value.has_value() &&
      *max_value < *min_value) {
    return;
  }
  if (!min_value.has_value() && !max_value.has_value() &&
      !current_value.has_value() && !step.has_value()) {
    return;
  }

  const auto redaction_decision =
      destination_node->content_attributes().has_form_control_data()
          ? destination_node->content_attributes()
                .form_control_data()
                .redaction_decision()
          : optimization_guide::proto::
                REDACTION_DECISION_NO_REDACTION_NECESSARY;
  const bool allow_current_value =
      redaction_decision ==
      optimization_guide::proto::REDACTION_DECISION_NO_REDACTION_NECESSARY;

  auto* proto_range_data =
      destination_node->mutable_content_attributes()->mutable_range_data();
  if (min_value.has_value()) {
    proto_range_data->set_min_value(*min_value);
  }
  if (max_value.has_value()) {
    proto_range_data->set_max_value(*max_value);
  }
  if (allow_current_value && current_value.has_value()) {
    proto_range_data->set_current_value(*current_value);
  }
  if (step.has_value()) {
    proto_range_data->set_step(*step);
  }
  if (!proto_range_data->has_min_value() &&
      !proto_range_data->has_max_value() &&
      !proto_range_data->has_current_value() && !proto_range_data->has_step()) {
    destination_node->mutable_content_attributes()->clear_range_data();
  }
}

// Populates the form data of the `destination_node` from the `form_data`
// content.
void PopulateFormInfo(
    const base::DictValue& form_data,
    optimization_guide::proto::ContentNode* destination_node) {
  optimization_guide::proto::FormInfo* proto_form_info =
      destination_node->mutable_content_attributes()->mutable_form_data();

  if (const std::string* form_name = form_data.FindString(kFormNameKey)) {
    proto_form_info->set_form_name(*form_name);
  }

  if (const std::string* action_url = form_data.FindString(kFormActionUrlKey)) {
    proto_form_info->set_action_url(*action_url);
  }
}

// Populates the `destination_node` with the `node_interaction_data` content.
void PopulateNodeInteractionInfo(
    const base::DictValue& node_interaction_data,
    optimization_guide::proto::ContentNode* destination_node) {
  auto* info_proto = destination_node->mutable_content_attributes()
                         ->mutable_interaction_info();

  // Scroller Info.
  if (const base::DictValue* scroller_info =
          node_interaction_data.FindDict(kScrollerInfoKey)) {
    auto* scroller_proto = info_proto->mutable_scroller_info();
    if (const base::DictValue* bounds =
            scroller_info->FindDict(kScrollingBoundsKey)) {
      if (std::optional<int> width = ReadJsNumber(*bounds, kWidthKey)) {
        scroller_proto->mutable_scrolling_bounds()->set_width(*width);
      }
      if (std::optional<int> height = ReadJsNumber(*bounds, kHeightKey)) {
        scroller_proto->mutable_scrolling_bounds()->set_height(*height);
      }
    }
    if (const base::DictValue* visible_area =
            scroller_info->FindDict(kVisibleAreaKey)) {
      auto* rect = scroller_proto->mutable_visible_area();
      if (std::optional<int> x = ReadJsNumber(*visible_area, kXKey)) {
        rect->set_x(*x);
      }
      if (std::optional<int> y = ReadJsNumber(*visible_area, kYKey)) {
        rect->set_y(*y);
      }
      if (std::optional<int> width = ReadJsNumber(*visible_area, kWidthKey)) {
        rect->set_width(*width);
      }
      if (std::optional<int> height = ReadJsNumber(*visible_area, kHeightKey)) {
        rect->set_height(*height);
      }
    }
    scroller_proto->set_user_scrollable_horizontal(
        scroller_info->FindBool(kUserScrollableHorizontalKey).value_or(false));
    scroller_proto->set_user_scrollable_vertical(
        scroller_info->FindBool(kUserScrollableVerticalKey).value_or(false));
  }

  // Focusable.
  if (node_interaction_data.FindBool(kIsFocusableKey).value_or(false)) {
    info_proto->set_is_focusable(true);
  }

  // Clickability Reasons.
  if (const base::ListValue* reasons =
          node_interaction_data.FindList(kClickabilityReasonsKey)) {
    for (const auto& reason : *reasons) {
      if (std::optional<int> r = ReadJsNumber(reason)) {
        if (optimization_guide::proto::ClickabilityReason_IsValid(*r)) {
          info_proto->add_clickability_reasons(
              static_cast<optimization_guide::proto::ClickabilityReason>(*r));
        }
      }
    }
  }

  // Disabled.
  if (node_interaction_data.FindBool(kIsDisabledInteractionKey)
          .value_or(false)) {
    info_proto->set_is_disabled(true);
  }

  // Disabled Reasons.
  if (const base::ListValue* disabled_reasons =
          node_interaction_data.FindList(kInteractionDisabledReasonsKey)) {
    for (const auto& reason : *disabled_reasons) {
      if (std::optional<int> r = ReadJsNumber(reason)) {
        if (optimization_guide::proto::InteractionDisabledReason_IsValid(*r)) {
          info_proto->add_interaction_disabled_reasons(
              static_cast<optimization_guide::proto::InteractionDisabledReason>(
                  *r));
        }
      }
    }
  }

  // Document Scoped Z-Order.
  if (std::optional<int> z_order =
          ReadJsNumber(node_interaction_data, kDocumentScopedZOrderKey)) {
    info_proto->set_document_scoped_z_order(*z_order);
  }
}

// Extracts and returns a BoundingRect proto from the given dictionary.
// Returns std::nullopt if any required dimension is missing or invalid,
// ensuring we do not set potentially misleading 0 values.
std::optional<optimization_guide::proto::BoundingRect> ExtractBoundingRect(
    const base::DictValue& dict) {
  std::optional<int> x = ReadJsNumber(dict, kXKey);
  std::optional<int> y = ReadJsNumber(dict, kYKey);
  std::optional<int> width = ReadJsNumber(dict, kWidthKey);
  std::optional<int> height = ReadJsNumber(dict, kHeightKey);

  if (!x || !y || !width || !height) {
    // Do not create the rectangle if one part is missing.
    return std::nullopt;
  }

  optimization_guide::proto::BoundingRect proto;
  proto.set_x(*x);
  proto.set_y(*y);
  proto.set_width(*width);
  proto.set_height(*height);
  return proto;
}

// Populates the geometry data of the `node` from the `geometry_dict` content.
// Extracts outer bounding box, visible bounding box, and any fragments if
// applicable.
void PopulateGeometry(const base::DictValue& geometry_dict,
                      optimization_guide::proto::ContentNode* node) {
  auto mutable_geometry = [node]() {
    return node->mutable_content_attributes()->mutable_geometry();
  };

  bool has_valid_outer_box = false;
  if (const base::DictValue* outer_box =
          geometry_dict.FindDict(kOuterBoundingBoxKey)) {
    if (std::optional<optimization_guide::proto::BoundingRect> box =
            ExtractBoundingRect(*outer_box)) {
      has_valid_outer_box = true;
      // Allocate `geometry` even when all boxes are zero so `has_geometry()`
      // stays true in actionable mode, matching desktop's `ConvertGeometry`.
      optimization_guide::proto::Geometry* proto_geometry = mutable_geometry();
      if (!IsZeroRect(*box)) {
        *proto_geometry->mutable_outer_bounding_box() = std::move(*box);
      }
    }
  }

  if (const base::DictValue* visible_box =
          geometry_dict.FindDict(kVisibleBoundingBoxKey)) {
    if (std::optional<optimization_guide::proto::BoundingRect> box =
            ExtractBoundingRect(*visible_box)) {
      optimization_guide::proto::Geometry* proto_geometry = mutable_geometry();
      if (!IsZeroRect(*box)) {
        *proto_geometry->mutable_visible_bounding_box() = std::move(*box);
      }
    }
  }

  // Fall back to the visible box when the unclipped outer box fails to parse
  // or overflows `int32` bounds, matching Blink's `ComputeNodeGeometry`.
  const optimization_guide::proto::Geometry& geometry =
      node->content_attributes().geometry();
  const bool should_fallback_to_visible =
      !has_valid_outer_box && geometry.has_visible_bounding_box();
  if (should_fallback_to_visible) {
    *mutable_geometry()->mutable_outer_bounding_box() =
        geometry.visible_bounding_box();
  }

  if (std::optional<int> css_position =
          ReadJsNumber(geometry_dict, kCssPositionKey)) {
    if (optimization_guide::proto::CssPosition_IsValid(*css_position)) {
      optimization_guide::proto::Geometry* proto_geometry = mutable_geometry();
      if (*css_position !=
          optimization_guide::proto::CSS_POSITION_STATIC_DEFAULT) {
        proto_geometry->set_css_position(
            static_cast<optimization_guide::proto::CssPosition>(*css_position));
      }
    }
  }

  if (const base::ListValue* fragments =
          geometry_dict.FindList(kFragmentVisibleBoundingBoxesKey)) {
    for (const auto& fragment : *fragments) {
      if (const base::DictValue* fragment_dict = fragment.GetIfDict()) {
        // Add the fragment to the list of fragments.
        if (std::optional<optimization_guide::proto::BoundingRect> box =
                ExtractBoundingRect(*fragment_dict)) {
          optimization_guide::proto::Geometry* proto_geometry =
              mutable_geometry();
          if (!IsZeroRect(*box)) {
            *proto_geometry->add_fragment_visible_bounding_boxes() =
                std::move(*box);
          }
        }
      }
    }
  }
}

// Maps a frame's local coordinates to main frame coordinates.
struct FrameTransform {
  // Main frame position of the frame's origin.
  gfx::Vector2d offset;
  // Visible part of the frame, in main frame coordinates. May be empty.
  gfx::Rect visible_area;
};

// Returns `rect` as a `gfx::Rect`.
gfx::Rect ToGfxRect(const optimization_guide::proto::BoundingRect& rect) {
  return gfx::Rect(rect.x(), rect.y(), rect.width(), rect.height());
}

// Copies non-zero `source` into `destination`.
void SetBoundingRect(const gfx::Rect& source,
                     optimization_guide::proto::BoundingRect* destination) {
  DCHECK(!IsZeroRect(source));
  destination->set_x(source.x());
  destination->set_y(source.y());
  destination->set_width(source.width());
  destination->set_height(source.height());
}

// Offsets `rect` and clips it to the frame's visible area. May return empty.
gfx::Rect TranslateVisibleRect(
    const optimization_guide::proto::BoundingRect& rect,
    const FrameTransform& transform) {
  gfx::Rect result = ToGfxRect(rect);
  result.Offset(transform.offset);
  result.Intersect(transform.visible_area);
  return result;
}

// Converts `geometry` to main frame coordinates using `transform`.
void TranslateGeometry(const FrameTransform& transform,
                       optimization_guide::proto::Geometry* geometry) {
  // The outer box is not clipped; it is the node's layout position.
  if (geometry->has_outer_bounding_box()) {
    gfx::Rect translated = ToGfxRect(geometry->outer_bounding_box());
    translated.Offset(transform.offset);
    if (IsZeroRect(translated)) {
      geometry->clear_outer_bounding_box();
    } else {
      SetBoundingRect(translated, geometry->mutable_outer_bounding_box());
    }
  }

  if (geometry->has_visible_bounding_box()) {
    gfx::Rect visible =
        TranslateVisibleRect(geometry->visible_bounding_box(), transform);
    if (visible.IsEmpty()) {
      geometry->clear_visible_bounding_box();
    } else {
      SetBoundingRect(visible, geometry->mutable_visible_bounding_box());
    }
  }

  // Drop fragments that are clipped away, compacting in place.
  auto* fragments = geometry->mutable_fragment_visible_bounding_boxes();
  int kept_count = 0;
  for (int i = 0; i < fragments->size(); ++i) {
    gfx::Rect fragment = TranslateVisibleRect(fragments->Get(i), transform);
    if (!fragment.IsEmpty()) {
      SetBoundingRect(fragment, fragments->Mutable(kept_count++));
    }
  }
  fragments->DeleteSubrange(kept_count, fragments->size() - kept_count);
}

// Clears bounding boxes from `node` and its descendants when an ancestor
// iframe's origin cannot be represented in main frame coordinates.
void ClearSubtreeBoundingBoxes(optimization_guide::proto::ContentNode& node) {
  if (node.content_attributes().has_geometry()) {
    optimization_guide::proto::Geometry* geometry =
        node.mutable_content_attributes()->mutable_geometry();
    geometry->clear_outer_bounding_box();
    geometry->clear_visible_bounding_box();
    geometry->clear_fragment_visible_bounding_boxes();
    if (!geometry->has_css_position()) {
      node.mutable_content_attributes()->clear_geometry();
    }
  }

  for (optimization_guide::proto::ContentNode& child :
       *node.mutable_children_nodes()) {
    ClearSubtreeBoundingBoxes(child);
  }
}

// Converts the geometry of `node` and its descendants to main frame
// coordinates. `transform` is null for main frame nodes.
void TranslateSubtreeGeometries(optimization_guide::proto::ContentNode& node,
                                const FrameTransform* transform) {
  if (transform && node.content_attributes().has_geometry()) {
    TranslateGeometry(*transform,
                      node.mutable_content_attributes()->mutable_geometry());
  }

  std::optional<FrameTransform> next_transform;
  const FrameTransform* children_transform = transform;
  if (node.has_content_attributes() &&
      node.content_attributes().attribute_type() ==
          optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    // `node`'s own geometry was already translated and clipped above, so for
    // nested iframes the offsets and visible areas of all ancestor iframes
    // compose.
    const optimization_guide::proto::Geometry& geometry =
        node.content_attributes().geometry();
    // Without an iframe outer box (non-actionable mode, an offscreen iframe
    // whose coordinates overflowed `int32`, or a zero-size iframe at the origin
    // whose all-zero outer box was omitted), descendants cannot be mapped to
    // main frame coordinates or are clipped out anyway, so strip any
    // frame-local bounding boxes.
    if (!geometry.has_outer_bounding_box()) {
      for (optimization_guide::proto::ContentNode& child :
           *node.mutable_children_nodes()) {
        ClearSubtreeBoundingBoxes(child);
      }
      return;
    }
    // The outer box origin stays correct when the iframe is scrolled
    // partially out of view; the visible box clips its content.
    // TODO(crbug.com/573645615): The outer box is the iframe's border box,
    // but the child frame's coordinates originate at its content box, inset
    // by border and padding (2px by default). Account for
    // `clientLeft`/`clientTop` and padding, or adjust the origin in JS.
    const optimization_guide::proto::BoundingRect& outer =
        geometry.outer_bounding_box();
    next_transform = FrameTransform{
        .offset = gfx::Vector2d(outer.x(), outer.y()),
        .visible_area = geometry.has_visible_bounding_box()
                            ? ToGfxRect(geometry.visible_bounding_box())
                            : gfx::Rect(),
    };
    children_transform = &*next_transform;
  }

  for (optimization_guide::proto::ContentNode& child :
       *node.mutable_children_nodes()) {
    TranslateSubtreeGeometries(child, children_transform);
  }
}

}  // namespace

void PopulateAPCNodeFromContentTree(
    const base::DictValue& node_content,
    const url::Origin& origin,
    FrameGrafter& grafter,
    AutofillExtractionContext* autofill_context,
    optimization_guide::proto::ContentNode* destination_node,
    const base::RepeatingCallback<void(bool is_focused,
                                       const std::string& document_id)>&
        on_frame_extracted) {
  if (!destination_node) {
    return;
  }

  std::optional<AutofillExtractionContext> child_autofill_context;

  const base::DictValue* content_attributes =
      node_content.FindDict(kContentAttributesKey);

  // A node must have content attribute to be populated.
  if (!content_attributes) {
    return;
  }

  // Handle DOM Node ID.
  if (std::optional<int> dom_node_id =
          ReadJsNumber(*content_attributes, kDomNodeIdKey)) {
    destination_node->mutable_content_attributes()
        ->set_common_ancestor_dom_node_id(*dom_node_id);
  }

  if (std::optional<int> label_for_id =
          ReadJsNumber(*content_attributes, kLabelForDomNodeIdKey)) {
    destination_node->mutable_content_attributes()->set_label_for_dom_node_id(
        *label_for_id);
  }

  // Populate the attribute type.
  std::optional<optimization_guide::proto::ContentAttributeType> type;

  std::optional<int> attribute_type =
      ReadJsNumber(*content_attributes, kAttributeTypeKey);
  if (attribute_type && optimization_guide::proto::ContentAttributeType_IsValid(
                            *attribute_type)) {
    type = static_cast<optimization_guide::proto::ContentAttributeType>(
        *attribute_type);
    destination_node->mutable_content_attributes()->set_attribute_type(*type);
  } else {
    // TODO(crbug.com/464473686): Record a histogram for this error case.
    // A node must have a valid attribute type to be populated.
    return;
  }

  switch (*type) {
    case optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT: {
      const base::DictValue* text_data =
          content_attributes->FindDict(kTextInfoKey);
      if (text_data) {
        PopulateTextData(*text_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR: {
      const base::DictValue* anchor_data =
          content_attributes->FindDict(kAnchorDataKey);
      if (anchor_data) {
        PopulateAnchorData(*anchor_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_IMAGE: {
      const base::DictValue* image_data =
          content_attributes->FindDict(kImageInfoKey);
      if (image_data) {
        PopulateImageData(*image_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_CANVAS: {
      if (const base::DictValue* canvas_data =
              content_attributes->FindDict(kCanvasDataKey)) {
        PopulateCanvasData(*canvas_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_VIDEO: {
      if (const base::DictValue* video_data =
              content_attributes->FindDict(kVideoDataKey)) {
        PopulateVideoData(*video_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME: {
      if (const base::DictValue* iframe_data =
              content_attributes->FindDict(kIframeDataKey)) {
        // TODO(crbug.com/464473686): Record anomaly if there is a remote token
        // and children for an iframe node (which has content attribute of type
        // iframe and a number of children nodes > 0); those 2 should be
        // mutally exclusive.
        if (std::optional<std::string> token_string =
                GetTokenValueFromIframeData(*iframe_data,
                                            kRemoteFrameTokenKey)) {
          // If we have a remote token, it means the content is in another
          // frame (likely cross-origin) and we should register a placeholder.
          if (std::optional<autofill::RemoteFrameToken> remote =
                  DeserializeFrameIdAsRemoteFrameToken(*token_string)) {
            // Populate iframe data before registering placeholder to ensure
            // `frame_data` is marked present on the node.
            PopulateIframeData(*iframe_data, destination_node, origin,
                               on_frame_extracted);
            // The DOM `src` is page-controlled and stays stale after
            // `contentWindow.location` navigations, so the placeholder never
            // carries it as `url` or `security_origin`. Grafting swaps in the
            // child frame's own `frame_data`, and
            // `ResolveCrossSiteFrameContent` sets both from an authoritative
            // committed `WebFrame` when one exists. Clearing here also covers
            // placeholders that `FrameGrafter` skips without calling the
            // unresolved handler (self-graft or cycle). Only touch
            // `frame_data` when present, so that the `IframeData.data` oneof
            // keeps any parsed `redacted_frame_metadata`.
            if (destination_node->content_attributes()
                    .iframe_data()
                    .has_frame_data()) {
              optimization_guide::proto::FrameData* placeholder_frame_data =
                  destination_node->mutable_content_attributes()
                      ->mutable_iframe_data()
                      ->mutable_frame_data();
              placeholder_frame_data->clear_url();
              placeholder_frame_data->clear_security_origin();
            }
            grafter.RegisterPlaceholder(*remote, destination_node);
            // Break rather than return so that the placeholder node's geometry
            // is populated below
            break;
          }
        }

        if (autofill_context) {
          if (std::optional<std::string> token_string =
                  GetTokenValueFromIframeData(*iframe_data,
                                              kLocalFrameTokenKey)) {
            if (std::optional<autofill::LocalFrameToken> local_token =
                    DeserializeFrameIdAsLocalFrameToken(*token_string)) {
              child_autofill_context.emplace(
                  autofill_context->web_state, local_token,
                  autofill_context->extract_autofill_credit_card_redactions,
                  autofill_context->extract_autofill_otp_redactions,
                  autofill_context->section_numbers);
            }
          }
        }

        // We do not skip populating the proto data for the frame even if we
        // failed to extract the child context (e.g. missing local token).
        // This matches Blink's behavior where availability of content is
        // prioritized over strict guarantee of redaction when Autofill data
        // is missing while required.
        PopulateIframeData(*iframe_data, destination_node, origin,
                           on_frame_extracted);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE: {
      const base::DictValue* table_data =
          content_attributes->FindDict(kTableDataKey);
      if (table_data) {
        PopulateTableData(*table_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_TABLE_ROW: {
      const base::DictValue* table_row_data =
          content_attributes->FindDict(kTableRowDataKey);
      if (table_row_data) {
        PopulateTableRowData(*table_row_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_FORM: {
      const base::DictValue* form_data =
          content_attributes->FindDict(kFormDataKey);
      if (form_data) {
        PopulateFormInfo(*form_data, destination_node);
      }
      break;
    }
    case optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL: {
      const base::DictValue* form_control_data =
          content_attributes->FindDict(kFormControlDataKey);
      if (form_control_data) {
        PopulateFormControlData(*form_control_data, autofill_context,
                                destination_node);
        if (destination_node->content_attributes()
                .form_control_data()
                .redaction_decision() !=
            optimization_guide::proto::
                REDACTION_DECISION_NO_REDACTION_NECESSARY) {
          grafter.set_has_sensitive_fields_to_redact(true);
        }
      }
      break;
    }
    default:
      break;
  }

  // Handle Range Data (after `FormControlData` so Autofill redaction applies).
  if (const base::DictValue* range_data =
          content_attributes->FindDict(kRangeDataKey)) {
    PopulateRangeData(*range_data, destination_node);
  }

  // Handle Interaction Info.
  const base::DictValue* interaction_info =
      content_attributes->FindDict(kNodeInteractionInfoKey);
  if (interaction_info) {
    PopulateNodeInteractionInfo(*interaction_info, destination_node);
  }

  // Handle ARIA Label.
  if (std::optional<std::string_view> label =
          content_attributes->FindStr(kLabelKey);
      label && !label->empty()) {
    destination_node->mutable_content_attributes()->set_label(*label);
  }

  // Handle Geometry.
  if (const base::DictValue* geometry =
          content_attributes->FindDict(kGeometryKey)) {
    PopulateGeometry(*geometry, destination_node);
  }

  // Handle Annotated Role.
  if (const base::ListValue* annotated_roles =
          content_attributes->FindList(kAnnotatedRolesKey)) {
    for (const base::Value& role : *annotated_roles) {
      std::optional<int> role_value = ReadJsNumber(role);
      if (role_value &&
          optimization_guide::proto::AnnotatedRole_IsValid(*role_value)) {
        destination_node->mutable_content_attributes()->add_annotated_roles(
            static_cast<optimization_guide::proto::AnnotatedRole>(*role_value));
      }
    }
  }

  // Handle ARIA Role.
  if (std::optional<int> aria_role =
          ReadJsNumber(*content_attributes, kAriaRoleKey)) {
    if (optimization_guide::proto::AXRole_IsValid(*aria_role)) {
      destination_node->mutable_content_attributes()->set_aria_role(
          static_cast<optimization_guide::proto::AXRole>(*aria_role));
    }
  }

  // Recursively populate children.
  if (const base::ListValue* children_nodes =
          node_content.FindList(kChildrenNodesKey)) {
    for (const base::Value& child_value : *children_nodes) {
      if (child_value.is_dict()) {
        PopulateAPCNodeFromContentTree(
            child_value.GetDict(), origin, grafter,
            child_autofill_context ? &*child_autofill_context
                                   : autofill_context,
            destination_node->add_children_nodes(), on_frame_extracted);
      }
    }
  }
}

FrameDataNodeResult PopulateFrameDataNode(
    const base::DictValue& frame_data_content,
    const url::Origin& origin,
    optimization_guide::proto::FrameData* destination_frame_data_node) {
  CHECK(destination_frame_data_node);
  return PopulateFrameData(frame_data_content, destination_frame_data_node,
                           origin);
}

// Populates `page_interaction_info_node` from the
// `page_interaction_info_content` content.
void PopulatePageInteractionInfoNode(
    const base::DictValue& page_interaction_info_content,
    optimization_guide::proto::PageInteractionInfo*
        destination_page_interaction_info_node) {
  CHECK_EQ(destination_page_interaction_info_node->ByteSizeLong(), 0u);
  if (std::optional<int> focused_node_id =
          ReadJsNumber(page_interaction_info_content, kFocusedDomNodeIdKey)) {
    destination_page_interaction_info_node->set_focused_node_id(
        *focused_node_id);
  }
}

void PopulateViewportGeometryNode(
    const base::DictValue& viewport_geometry_content,
    optimization_guide::proto::BoundingRect*
        destination_viewport_geometry_node) {
  // Check that the destination node is only populated once.
  CHECK_EQ(destination_viewport_geometry_node->ByteSizeLong(), 0u);

  if (std::optional<int> x = ReadJsNumber(viewport_geometry_content, kXKey)) {
    destination_viewport_geometry_node->set_x(*x);
  }
  if (std::optional<int> y = ReadJsNumber(viewport_geometry_content, kYKey)) {
    destination_viewport_geometry_node->set_y(*y);
  }
  if (std::optional<int> width =
          ReadJsNumber(viewport_geometry_content, kWidthKey)) {
    destination_viewport_geometry_node->set_width(*width);
  }
  if (std::optional<int> height =
          ReadJsNumber(viewport_geometry_content, kHeightKey)) {
    destination_viewport_geometry_node->set_height(*height);
  }
}

void PopulateAutofillInformation(
    web::WebState* web_state,
    optimization_guide::proto::AutofillInformation* autofill_information) {
  autofill::AutofillClientIOS* client =
      autofill::AutofillClientIOS::FromWebState(web_state);
  if (!client || !client->HasPersonalDataManager()) {
    return;
  }

  const autofill::PersonalDataManager& pdm = client->GetPersonalDataManager();

  bool address_autofill_enabled = client->IsAutofillProfileEnabled();
  bool has_address_profiles = !pdm.address_data_manager().GetProfiles().empty();
  if (address_autofill_enabled && has_address_profiles) {
    autofill_information->add_fillable_data(
        optimization_guide::proto::AutofillInformation_FillableData_ADDRESS);
  }

  bool payment_autofill_enabled = false;
  bool has_credit_cards = false;
  if (auto* payments_client = client->GetPaymentsAutofillClient()) {
    payment_autofill_enabled =
        payments_client->IsAutofillPaymentMethodsEnabled();
    has_credit_cards = !pdm.payments_data_manager().GetCreditCards().empty();
  }
  if (payment_autofill_enabled && has_credit_cards) {
    autofill_information->add_fillable_data(
        optimization_guide::proto::
            AutofillInformation_FillableData_CREDIT_CARD);
  }
}

namespace {

// Finds the child WebFrame associated with `remote_token` via `registrar`
// and `web_frames_manager`. Returns nullptr if unresolvable.
web::WebFrame* FindChildWebFrame(const autofill::RemoteFrameToken& remote_token,
                                 autofill::ChildFrameRegistrar* registrar,
                                 web::WebFramesManager* web_frames_manager) {
  if (!registrar || !web_frames_manager) {
    return nullptr;
  }
  std::optional<autofill::LocalFrameToken> local_token =
      registrar->LookupChildFrame(remote_token);
  if (!local_token) {
    return nullptr;
  }
  return web_frames_manager->GetFrameWithId(local_token->ToString());
}

}  // namespace

void ResolveCrossSiteFrameContent(
    FrameGrafter& grafter,
    autofill::ChildFrameRegistrar* registrar,
    bool include_same_site_only,
    optimization_guide::proto::AnnotatedPageContent* apc,
    web::WebFramesManager* web_frames_manager) {
  CHECK(registrar);
  CHECK(apc);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::ChildFrameRegistrar* registrar,
         autofill::RemoteFrameToken remote) {
        return registrar->LookupChildFrame(remote);
      },
      registrar);

  GURL main_frame_url(apc->main_frame_data().url());
  net::SchemefulSite main_frame_site(main_frame_url);

  auto unresolved_handler = base::BindRepeating(
      [](FrameGrafter* grafter, autofill::ChildFrameRegistrar* registrar,
         web::WebFramesManager* web_frames_manager, bool include_same_site_only,
         net::SchemefulSite main_frame_site,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* placeholder) {
        if (!placeholder) {
          return;
        }
        const auto& content_attributes = placeholder->content_attributes();
        if (content_attributes.attribute_type() !=
                optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME ||
            !content_attributes.iframe_data().has_frame_data()) {
          return;
        }

        // Check for an authoritative committed child `WebFrame`, regardless of
        // `include_same_site_only`. Never derive `url` or `security_origin`
        // from the DOM `src` attribute, which stays stale across
        // `contentWindow.location` or targeted navigations;
        // `PopulateAPCNodeFromContentTree` leaves both unset on placeholders.
        web::WebFrame* child_frame =
            FindChildWebFrame(remote_token, registrar, web_frames_manager);
        auto* mutable_frame_data = placeholder->mutable_content_attributes()
                                       ->mutable_iframe_data()
                                       ->mutable_frame_data();
        std::optional<url::Origin> committed_origin;
        if (child_frame) {
          // Enrich the placeholder's frame data with committed origin and URL
          // if available, preserving `data:` URL scrubbing.
          if (child_frame->GetUrl().is_valid()) {
            if (child_frame->GetUrl().SchemeIs(url::kDataScheme)) {
              mutable_frame_data->set_url("data:");
            } else {
              mutable_frame_data->set_url(child_frame->GetUrl().spec());
            }
          } else {
            mutable_frame_data->clear_url();
          }
          committed_origin = child_frame->GetSecurityOrigin();
          optimization_guide::SecurityOriginSerializer::Serialize(
              *committed_origin, mutable_frame_data->mutable_security_origin());
        } else {
          // Without an authoritative child `WebFrame`, leave `url` and
          // `security_origin` unset (matching Desktop when `iframe_rfh` is
          // null) before `RecordCrossSiteIframePlaceholder` copies
          // `frame_data` into `ScreenshotInfo::IframeInfo`. The parser already
          // leaves both unset; clearing again is defense in depth.
          mutable_frame_data->clear_url();
          mutable_frame_data->clear_security_origin();
        }

        if (!include_same_site_only) {
          return;
        }

        // Only spare an un-grafted placeholder when backed by a committed
        // same-site `WebFrame`. An opaque origin will not match.
        if (committed_origin &&
            main_frame_site == net::SchemefulSite(*committed_origin)) {
          return;
        }

        // Record the cross-site iframe for screenshot redaction before clearing
        // frame_data.
        grafter->RecordCrossSiteIframePlaceholder(*placeholder);

        // Redact the placeholder in the APC tree (clears `frame_data`).
        placeholder->mutable_content_attributes()
            ->mutable_iframe_data()
            ->mutable_redacted_frame_metadata()
            ->set_reason(
                optimization_guide::proto::
                    IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
      },
      &grafter, registrar, web_frames_manager, include_same_site_only,
      main_frame_site);

  // Unregistered/orphan frames (e.g. invisible utility or tracking iframes that
  // are omitted from the main DOM layout walk) are dropped from the tree to
  // avoid duplicate node_id=1 collisions.
  // TODO(crbug.com/549274706): Add support for collecting/preserving redaction
  // bounding boxes from orphaned/un-grafted frames, matching desktop
  // kAnnotatedPageContentRedactionsOnOrphanedFrames behavior.
  grafter.ResolveUnregisteredContent(mapping_lookup,
                                     /*placer=*/base::DoNothing(),
                                     unresolved_handler);
}

void ResolveFocusedFrame(
    std::vector<FrameFocusInfo>& focused_frame_infos,
    const std::vector<autofill::RemoteFrameToken>& remote_frames,
    autofill::ChildFrameRegistrar* registrar,
    optimization_guide::proto::AnnotatedPageContent* apc) {
  CHECK(registrar);
  for (const autofill::RemoteFrameToken& remote_token : remote_frames) {
    if (std::optional<autofill::LocalFrameToken> local_token =
            registrar->LookupChildFrame(remote_token)) {
      for (auto& info : focused_frame_infos) {
        if (info.local_token && *info.local_token == *local_token) {
          info.document_id = remote_token.ToString();
        }
      }
    }
  }

  // Pick the first frame that is focused and has a document id as the
  // focused_frame.
  for (const auto& info : focused_frame_infos) {
    if (!info.document_id.empty()) {
      apc->mutable_page_interaction_info()
          ->mutable_focused_frame()
          ->set_serialized_token(info.document_id);
      break;
    }
  }
}

void TranslateIframeNodeGeometries(
    optimization_guide::proto::AnnotatedPageContent* apc) {
  if (!apc || !apc->has_root_node()) {
    return;
  }
  TranslateSubtreeGeometries(*apc->mutable_root_node(),
                             /*transform=*/nullptr);
}
// LINT.ThenChange(//components/optimization_guide/content/browser/page_content_proto_util.cc:ConvertAIPageContent)
