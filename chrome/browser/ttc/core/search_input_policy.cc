// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/search_input_policy.h"

#include "chrome/browser/ttc/core/apc_node_resolver.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"

namespace ttc {
namespace {

using ::optimization_guide::proto::ContentAttributes;
using ::optimization_guide::proto::ContentNode;
using ::optimization_guide::proto::FormControlType;

bool IsTextField(FormControlType type) {
  switch (type) {
    case optimization_guide::proto::FORM_CONTROL_TYPE_CONTENT_EDITABLE:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_DATE:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_DATETIME_LOCAL:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_EMAIL:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_MONTH:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_NUMBER:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_PASSWORD:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TELEPHONE:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TIME:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_URL:
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_WEEK:
    case optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA:
      return true;
    default:
      return false;
  }
}

int CountSameDocumentTextFields(const ContentNode& node, int limit) {
  if (limit <= 0) {
    return 0;
  }
  const ContentAttributes& attrs = node.content_attributes();
  if (attrs.attribute_type() ==
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME) {
    return 0;
  }
  int count = 0;
  if (attrs.attribute_type() ==
          optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL &&
      attrs.has_form_control_data() &&
      IsTextField(attrs.form_control_data().form_control_type())) {
    count = 1;
    if (count >= limit) {
      return count;
    }
  }
  for (const ContentNode& child : node.children_nodes()) {
    count += CountSameDocumentTextFields(child, limit - count);
    if (count >= limit) {
      return count;
    }
  }
  return count;
}

}  // namespace

bool IsQualifyingSearchInput(const ResolvedApcNode& resolved_node) {
  const ContentAttributes& attrs = resolved_node.node->content_attributes();
  if (attrs.attribute_type() !=
          optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL ||
      !attrs.has_form_control_data()) {
    return false;
  }

  const optimization_guide::proto::FormControlData& form_control =
      attrs.form_control_data();
  if (resolved_node.in_disabled_subtree || form_control.is_readonly() ||
      !attrs.interaction_info().interaction_disabled_reasons().empty()) {
    return false;
  }

  switch (form_control.form_control_type()) {
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH:
      return true;
    case optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT:
    case optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA:
      break;
    default:
      return false;
  }

  if (attrs.aria_role() == optimization_guide::proto::AX_ROLE_SEARCHBOX) {
    return true;
  }
  return resolved_node.search_container != nullptr &&
         CountSameDocumentTextFields(*resolved_node.search_container, 2) == 1;
}

}  // namespace ttc
