// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/search_input_policy.h"

#include "base/memory/raw_ref.h"
#include "chrome/browser/ttc/core/apc_node_resolver.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {

namespace {

using optimization_guide::proto::ContentAttributes;
using optimization_guide::proto::ContentNode;
using optimization_guide::proto::FormControlType;

ContentNode MakeFormControl(int dom_node_id, FormControlType type) {
  ContentNode node;
  ContentAttributes* attrs = node.mutable_content_attributes();
  attrs->set_common_ancestor_dom_node_id(dom_node_id);
  attrs->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  attrs->mutable_form_control_data()->set_form_control_type(type);
  return node;
}

ContentNode MakeSearchContainer() {
  ContentNode node;
  node.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  node.mutable_content_attributes()->add_annotated_roles(
      optimization_guide::proto::ANNOTATED_ROLE_SEARCH);
  return node;
}

TEST(SearchInputPolicyTest, QualifiesInputSearch) {
  ContentNode node = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
  EXPECT_TRUE(IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(node)}));
}

TEST(SearchInputPolicyTest, QualifiesTextAndTextareaWithRoleSearchbox) {
  ContentNode text_searchbox = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  text_searchbox.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_TRUE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(text_searchbox)}));

  ContentNode textarea_searchbox = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA);
  textarea_searchbox.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_TRUE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(textarea_searchbox)}));
}

TEST(SearchInputPolicyTest, QualifiesTextAndTextareaInsideSearchContainers) {
  // <search><form><input type="text"><select><button type="submit">
  // <iframe><input type="text"></iframe></form></search>
  // Subframe text fields inside an <iframe> are excluded from the outer
  // document's count.
  ContentNode annotated_search = MakeSearchContainer();
  ContentNode* input = annotated_search.add_children_nodes();
  *input = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  *annotated_search.add_children_nodes() = MakeFormControl(
      12, optimization_guide::proto::FORM_CONTROL_TYPE_SELECT_ONE);
  *annotated_search.add_children_nodes() = MakeFormControl(
      13, optimization_guide::proto::FORM_CONTROL_TYPE_BUTTON_SUBMIT);
  ContentNode* iframe = annotated_search.add_children_nodes();
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  *iframe->add_children_nodes() = MakeFormControl(
      14, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  EXPECT_TRUE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*input),
      .search_container = &annotated_search,
  }));

  // YouTube pattern: search container containing <textarea role="combobox">.
  ContentNode youtube_search = MakeSearchContainer();
  ContentNode* textarea_combobox = youtube_search.add_children_nodes();
  *textarea_combobox = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA);
  textarea_combobox->mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_TEXTFIELDWITHCOMBOBOX);
  EXPECT_TRUE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*textarea_combobox),
      .search_container = &youtube_search,
  }));

  // Nested single input: search > form > div > input.
  ContentNode nested_search = MakeSearchContainer();
  ContentNode* form = nested_search.add_children_nodes();
  form->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM);
  ContentNode* div = form->add_children_nodes();
  div->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ContentNode* nested_input = div->add_children_nodes();
  *nested_input = MakeFormControl(
      30, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  EXPECT_TRUE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*nested_input),
      .search_container = &nested_search,
  }));
}

TEST(SearchInputPolicyTest, RejectsMultiFieldSearchContainers) {
  // Direct siblings: two INPUT_TEXT controls inside one search container.
  ContentNode direct_multi = MakeSearchContainer();
  ContentNode* direct_a = direct_multi.add_children_nodes();
  *direct_a = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  ContentNode* direct_b = direct_multi.add_children_nodes();
  *direct_b = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  for (const ContentNode* node : {direct_a, direct_b}) {
    EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
        .node = raw_ref(*node),
        .search_container = &direct_multi,
    }));
  }

  // Nested two inputs: search > form > div > input (x2).
  ContentNode nested_multi = MakeSearchContainer();
  ContentNode* form = nested_multi.add_children_nodes();
  form->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM);
  ContentNode* div_a = form->add_children_nodes();
  div_a->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ContentNode* nested_a = div_a->add_children_nodes();
  *nested_a = MakeFormControl(
      40, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  ContentNode* div_b = form->add_children_nodes();
  div_b->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  ContentNode* nested_b = div_b->add_children_nodes();
  *nested_b = MakeFormControl(
      41, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  for (const ContentNode* node : {nested_a, nested_b}) {
    EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
        .node = raw_ref(*node),
        .search_container = &nested_multi,
    }));
  }

  // Text + date pair: INPUT_DATE counts toward the text-field limit.
  ContentNode text_and_date = MakeSearchContainer();
  ContentNode* text_input = text_and_date.add_children_nodes();
  *text_input = MakeFormControl(
      50, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  *text_and_date.add_children_nodes() = MakeFormControl(
      51, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_DATE);
  EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*text_input),
      .search_container = &text_and_date,
  }));
}

TEST(SearchInputPolicyTest, RejectsPlainTextAndTextareaOutsideSearchContainer) {
  ContentNode text_input = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(text_input)}));

  ContentNode textarea = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(textarea)}));

  ContentNode combobox_textarea = MakeFormControl(
      12, optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA);
  combobox_textarea.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_TEXTFIELDWITHCOMBOBOX);
  EXPECT_FALSE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(combobox_textarea)}));
}

TEST(SearchInputPolicyTest, RejectsNonTextFormControlsEvenWithSearchSignals) {
  ContentNode email_with_role = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_EMAIL);
  email_with_role.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_FALSE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(email_with_role)}));

  ContentNode search_container = MakeSearchContainer();
  ContentNode* email_in_container = search_container.add_children_nodes();
  *email_in_container = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_EMAIL);
  EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*email_in_container),
      .search_container = &search_container,
  }));
}

TEST(SearchInputPolicyTest, RejectsNonFormControlAndMissingFormControlData) {
  ContentNode container;
  container.mutable_content_attributes()->set_common_ancestor_dom_node_id(10);
  container.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  container.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(container)}));

  ContentNode anchor;
  anchor.mutable_content_attributes()->set_common_ancestor_dom_node_id(11);
  anchor.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  anchor.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(anchor)}));

  ContentNode missing_data;
  missing_data.mutable_content_attributes()->set_common_ancestor_dom_node_id(
      12);
  missing_data.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  missing_data.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_SEARCHBOX);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(missing_data)}));
}

TEST(SearchInputPolicyTest, RejectsReadonlyAndDisabledControls) {
  ContentNode readonly_search = MakeFormControl(
      10, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
  readonly_search.mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_is_readonly(true);
  EXPECT_FALSE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(readonly_search)}));

  ContentNode search_container = MakeSearchContainer();
  ContentNode* readonly_textarea = search_container.add_children_nodes();
  *readonly_textarea = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_TEXT_AREA);
  readonly_textarea->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_is_readonly(true);
  EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(*readonly_textarea),
      .search_container = &search_container,
  }));

  ContentNode reason_disabled = MakeFormControl(
      13, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
  reason_disabled.mutable_content_attributes()
      ->mutable_interaction_info()
      ->add_interaction_disabled_reasons(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_DISABLED);
  EXPECT_FALSE(IsQualifyingSearchInput(
      ResolvedApcNode{.node = raw_ref(reason_disabled)}));

  ContentNode aria_disabled = MakeFormControl(
      14, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
  aria_disabled.mutable_content_attributes()
      ->mutable_interaction_info()
      ->add_interaction_disabled_reasons(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_DISABLED);
  EXPECT_FALSE(
      IsQualifyingSearchInput(ResolvedApcNode{.node = raw_ref(aria_disabled)}));

  ContentNode iframe_disabled_search = MakeFormControl(
      15, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_SEARCH);
  EXPECT_FALSE(IsQualifyingSearchInput(ResolvedApcNode{
      .node = raw_ref(iframe_disabled_search),
      .in_disabled_subtree = true,
  }));
}

}  // namespace

}  // namespace ttc
