// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/apc_node_resolver.h"

#include <optional>
#include <string_view>

#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {

namespace {

using optimization_guide::proto::AnnotatedPageContent;
using optimization_guide::proto::ContentAttributes;
using optimization_guide::proto::ContentNode;

constexpr char kMainDocId[] = "main-doc-token";
constexpr char kSubframeDocId[] = "subframe-doc-token";

AnnotatedPageContent MakeActionableApc() {
  AnnotatedPageContent apc;
  apc.set_mode(optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS);
  apc.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kMainDocId);
  return apc;
}

ContentNode MakeAnchor(int dom_node_id, std::string_view url) {
  ContentNode node;
  ContentAttributes* attrs = node.mutable_content_attributes();
  attrs->set_common_ancestor_dom_node_id(dom_node_id);
  attrs->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_ANCHOR);
  attrs->mutable_anchor_data()->set_url(url);
  return node;
}

TEST(ApcNodeResolverTest, RejectsNonActionableApcMode) {
  AnnotatedPageContent apc;
  apc.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kMainDocId);
  *apc.mutable_root_node()->add_children_nodes() =
      MakeAnchor(10, "https://example.com/article");

  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 10).has_value());
}

TEST(ApcNodeResolverTest, FindsNodesInMainFrameAndSubframe) {
  AnnotatedPageContent apc = MakeActionableApc();
  *apc.mutable_root_node()->add_children_nodes() =
      MakeAnchor(10, "https://example.com/article");

  ContentNode* iframe = apc.mutable_root_node()->add_children_nodes();
  iframe->mutable_content_attributes()->set_common_ancestor_dom_node_id(20);
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kSubframeDocId);
  *iframe->add_children_nodes() = MakeAnchor(30, "https://example.com/pricing");

  std::optional<ResolvedApcNode> main_node =
      FindTargetNodeInApc(apc, kMainDocId, 10);
  ASSERT_TRUE(main_node.has_value());
  EXPECT_FALSE(main_node->in_disabled_subtree);
  EXPECT_EQ(main_node->node->content_attributes().anchor_data().url(),
            "https://example.com/article");

  // The iframe element itself belongs to the parent document.
  EXPECT_TRUE(FindTargetNodeInApc(apc, kMainDocId, 20).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kSubframeDocId, 20).has_value());

  std::optional<ResolvedApcNode> child_node =
      FindTargetNodeInApc(apc, kSubframeDocId, 30);
  ASSERT_TRUE(child_node.has_value());
  EXPECT_FALSE(child_node->in_disabled_subtree);
  EXPECT_EQ(child_node->node->content_attributes().anchor_data().url(),
            "https://example.com/pricing");

  // Node IDs are scoped to their owning document.
  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 30).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kSubframeDocId, 10).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, "", 10).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 0).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, -1).has_value());
}

TEST(ApcNodeResolverTest, DoesNotDescendIntoUnidentifiedIframe) {
  AnnotatedPageContent apc = MakeActionableApc();

  ContentNode* iframe = apc.mutable_root_node()->add_children_nodes();
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  *iframe->add_children_nodes() = MakeAnchor(42, "https://example.com/hidden");

  ContentNode* redacted_iframe = apc.mutable_root_node()->add_children_nodes();
  redacted_iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  redacted_iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata();
  *redacted_iframe->add_children_nodes() =
      MakeAnchor(43, "https://example.com/redacted");

  ContentNode* empty_token_iframe =
      apc.mutable_root_node()->add_children_nodes();
  empty_token_iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  empty_token_iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token("");
  ContentNode* nested_iframe = empty_token_iframe->add_children_nodes();
  nested_iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  nested_iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kSubframeDocId);
  *nested_iframe->add_children_nodes() =
      MakeAnchor(44, "https://example.com/nested");

  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 42).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 43).has_value());
  EXPECT_FALSE(FindTargetNodeInApc(apc, kSubframeDocId, 44).has_value());
}

TEST(ApcNodeResolverTest, PropagatesInheritableIframeDisabledState) {
  constexpr optimization_guide::proto::InteractionDisabledReason
      kInheritableReasons[] = {
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_POINTER_EVENTS_NONE,
          optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_HIDDEN,
          optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_DISABLED,
      };
  for (const auto reason : kInheritableReasons) {
    AnnotatedPageContent apc = MakeActionableApc();
    ContentNode* iframe = apc.mutable_root_node()->add_children_nodes();
    iframe->mutable_content_attributes()->set_attribute_type(
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
    iframe->mutable_content_attributes()
        ->mutable_iframe_data()
        ->mutable_frame_data()
        ->mutable_document_identifier()
        ->set_serialized_token(kSubframeDocId);
    iframe->mutable_content_attributes()
        ->mutable_interaction_info()
        ->add_interaction_disabled_reasons(reason);
    *iframe->add_children_nodes() =
        MakeAnchor(30, "https://example.com/inside-disabled-iframe");

    std::optional<ResolvedApcNode> resolved =
        FindTargetNodeInApc(apc, kSubframeDocId, 30);
    ASSERT_TRUE(resolved.has_value()) << reason;
    EXPECT_TRUE(resolved->in_disabled_subtree) << reason;
  }

  constexpr optimization_guide::proto::InteractionDisabledReason
      kNonInheritableReasons[] = {
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_CURSOR_NOT_ALLOWED,
          optimization_guide::proto::
              INTERACTION_DISABLED_REASON_ARIA_ROLE_PRESENTATIONAL,
      };
  for (const auto reason : kNonInheritableReasons) {
    AnnotatedPageContent apc = MakeActionableApc();
    ContentNode* iframe = apc.mutable_root_node()->add_children_nodes();
    iframe->mutable_content_attributes()->set_attribute_type(
        optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
    iframe->mutable_content_attributes()
        ->mutable_iframe_data()
        ->mutable_frame_data()
        ->mutable_document_identifier()
        ->set_serialized_token(kSubframeDocId);
    iframe->mutable_content_attributes()
        ->mutable_interaction_info()
        ->add_interaction_disabled_reasons(reason);
    *iframe->add_children_nodes() =
        MakeAnchor(30, "https://example.com/inside-iframe");

    std::optional<ResolvedApcNode> resolved =
        FindTargetNodeInApc(apc, kSubframeDocId, 30);
    ASSERT_TRUE(resolved.has_value()) << reason;
    EXPECT_FALSE(resolved->in_disabled_subtree) << reason;
  }
}

TEST(ApcNodeResolverTest, EnforcesPopupOpenerDocumentId) {
  AnnotatedPageContent apc = MakeActionableApc();
  *apc.mutable_root_node()->add_children_nodes() =
      MakeAnchor(10, "https://example.com/main-item");
  apc.mutable_popup_window()
      ->mutable_opener_document_id()
      ->set_serialized_token(kMainDocId);
  *apc.mutable_popup_window()->mutable_root_node()->add_children_nodes() =
      MakeAnchor(77, "https://example.com/popup-item");

  std::optional<ResolvedApcNode> popup_node =
      FindTargetNodeInApc(apc, kMainDocId, 77);
  ASSERT_TRUE(popup_node.has_value());
  EXPECT_FALSE(popup_node->in_disabled_subtree);
  EXPECT_EQ(popup_node->node->content_attributes().anchor_data().url(),
            "https://example.com/popup-item");

  // Main-frame lookup still falls through after a popup miss.
  std::optional<ResolvedApcNode> main_node =
      FindTargetNodeInApc(apc, kMainDocId, 10);
  ASSERT_TRUE(main_node.has_value());
  EXPECT_EQ(main_node->node->content_attributes().anchor_data().url(),
            "https://example.com/main-item");

  EXPECT_FALSE(FindTargetNodeInApc(apc, "stale-doc-token", 77).has_value());
}

ContentNode MakeFormControl(int dom_node_id,
                            optimization_guide::proto::FormControlType type) {
  ContentNode node;
  ContentAttributes* attrs = node.mutable_content_attributes();
  attrs->set_common_ancestor_dom_node_id(dom_node_id);
  attrs->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  attrs->mutable_form_control_data()->set_form_control_type(type);
  return node;
}

TEST(ApcNodeResolverTest, TracksNearestSearchContainer) {
  AnnotatedPageContent apc = MakeActionableApc();

  ContentNode* search_container = apc.mutable_root_node()->add_children_nodes();
  search_container->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(10);
  search_container->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  search_container->mutable_content_attributes()->add_annotated_roles(
      optimization_guide::proto::ANNOTATED_ROLE_SEARCH);
  *search_container->add_children_nodes() = MakeFormControl(
      11, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);

  ContentNode* inner_search = search_container->add_children_nodes();
  inner_search->mutable_content_attributes()->set_common_ancestor_dom_node_id(
      20);
  inner_search->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_CONTAINER);
  inner_search->mutable_content_attributes()->add_annotated_roles(
      optimization_guide::proto::ANNOTATED_ROLE_SEARCH);
  *inner_search->add_children_nodes() = MakeFormControl(
      21, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);

  ContentNode* iframe = search_container->add_children_nodes();
  iframe->mutable_content_attributes()->set_common_ancestor_dom_node_id(13);
  iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  iframe->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kSubframeDocId);
  *iframe->add_children_nodes() = MakeFormControl(
      14, optimization_guide::proto::FORM_CONTROL_TYPE_INPUT_TEXT);

  // A node carrying ANNOTATED_ROLE_SEARCH itself does not set
  // `search_container` on itself.
  std::optional<ResolvedApcNode> self_search_node =
      FindTargetNodeInApc(apc, kMainDocId, 10);
  ASSERT_TRUE(self_search_node.has_value());
  EXPECT_EQ(self_search_node->search_container, nullptr);

  // A descendant inside the outer search container points to it.
  std::optional<ResolvedApcNode> child_node =
      FindTargetNodeInApc(apc, kMainDocId, 11);
  ASSERT_TRUE(child_node.has_value());
  EXPECT_EQ(child_node->search_container, search_container);

  // Nested search containers resolve to the nearest enclosing one.
  std::optional<ResolvedApcNode> inner_child =
      FindTargetNodeInApc(apc, kMainDocId, 21);
  ASSERT_TRUE(inner_child.has_value());
  EXPECT_EQ(inner_child->search_container, inner_search);

  // The <iframe> element itself sits inside the outer document's search
  // container.
  std::optional<ResolvedApcNode> iframe_node =
      FindTargetNodeInApc(apc, kMainDocId, 13);
  ASSERT_TRUE(iframe_node.has_value());
  EXPECT_EQ(iframe_node->search_container, search_container);

  // Descending across an <iframe> boundary resets `search_container`.
  std::optional<ResolvedApcNode> iframe_child =
      FindTargetNodeInApc(apc, kSubframeDocId, 14);
  ASSERT_TRUE(iframe_child.has_value());
  EXPECT_EQ(iframe_child->search_container, nullptr);
}

}  // namespace

}  // namespace ttc
