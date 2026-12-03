// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/click_link_policy.h"

#include <optional>
#include <string_view>

#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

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

TEST(LinkQualifierTest, FindTargetNodeRejectsNonActionableApcMode) {
  AnnotatedPageContent apc;
  apc.mutable_main_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(kMainDocId);
  *apc.mutable_root_node()->add_children_nodes() =
      MakeAnchor(10, "https://example.com/article");

  EXPECT_FALSE(FindTargetNodeInApc(apc, kMainDocId, 10).has_value());
}

TEST(LinkQualifierTest, FindTargetNodeInMainFrameAndSubframe) {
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

TEST(LinkQualifierTest, FindTargetNodeDoesNotDescendIntoUnidentifiedIframe) {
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

TEST(LinkQualifierTest,
     FindTargetNodePropagatesInheritableIframeDisabledState) {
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
    EXPECT_EQ(
        QualifySafeLink(*resolved),
        base::unexpected(LinkDisqualificationReason::kInteractionDisabled))
        << reason;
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
    EXPECT_EQ(QualifySafeLink(*resolved),
              GURL("https://example.com/inside-iframe"))
        << reason;
  }
}

TEST(LinkQualifierTest, FindTargetNodeEnforcesPopupOpenerDocumentId) {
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

TEST(LinkQualifierTest, QualifySafeLinkAcceptsValidHttpAndHttpsLinks) {
  ContentNode same_origin = MakeAnchor(1, "https://example.com/article/42");
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(same_origin)}),
            GURL("https://example.com/article/42"));

  ContentNode cross_origin =
      MakeAnchor(2, "http://news.example.org/story?id=7#chapter-2");
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(cross_origin)}),
            GURL("http://news.example.org/story?id=7#chapter-2"));

  ContentNode fragment_link =
      MakeAnchor(3, "https://example.com/inbox#section");
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(fragment_link)}),
            GURL("https://example.com/inbox#section"));

  ContentNode explicit_link_role = MakeAnchor(4, "https://example.com/about");
  explicit_link_role.mutable_content_attributes()->set_aria_role(
      optimization_guide::proto::AX_ROLE_LINK);
  EXPECT_EQ(
      QualifySafeLink(ResolvedApcNode{.node = raw_ref(explicit_link_role)}),
      GURL("https://example.com/about"));

  constexpr optimization_guide::proto::ClickabilityReason kAllowedReasons[] = {
      optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER,
      optimization_guide::proto::CLICKABILITY_REASON_MOUSE_CLICK,
      optimization_guide::proto::CLICKABILITY_REASON_CURSOR_POINTER,
  };
  for (const auto reason : kAllowedReasons) {
    ContentNode node = MakeAnchor(5, "https://example.com/docs");
    node.mutable_content_attributes()
        ->mutable_interaction_info()
        ->add_clickability_reasons(reason);
    EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(node)}),
              GURL("https://example.com/docs"))
        << reason;
  }
}

TEST(LinkQualifierTest, QualifySafeLinkRejectsNonAnchor) {
  ContentNode button = MakeAnchor(1, "https://example.com/dest");
  button.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_FORM_CONTROL);
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(button)}),
            base::unexpected(LinkDisqualificationReason::kNotAnchor));

  ContentNode anchor_without_data = MakeAnchor(2, "https://example.com/dest");
  anchor_without_data.mutable_content_attributes()->clear_anchor_data();
  EXPECT_EQ(
      QualifySafeLink(ResolvedApcNode{.node = raw_ref(anchor_without_data)}),
      base::unexpected(LinkDisqualificationReason::kNotAnchor));
}

TEST(LinkQualifierTest, QualifySafeLinkRejectsInteractionDisabled) {
  ContentNode disabled = MakeAnchor(1, "https://example.com/dest");
  disabled.mutable_content_attributes()
      ->mutable_interaction_info()
      ->add_interaction_disabled_reasons(
          optimization_guide::proto::INTERACTION_DISABLED_REASON_ARIA_DISABLED);
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(disabled)}),
            base::unexpected(LinkDisqualificationReason::kInteractionDisabled));
}

TEST(LinkQualifierTest, QualifySafeLinkEnforcesStrictAriaRoleAllowlist) {
  constexpr optimization_guide::proto::AXRole kDisallowedRoles[] = {
      optimization_guide::proto::AX_ROLE_BUTTON,
      optimization_guide::proto::AX_ROLE_MENUITEM,
      optimization_guide::proto::AX_ROLE_CHECKBOX,
      optimization_guide::proto::AX_ROLE_RADIOBUTTON,
      optimization_guide::proto::AX_ROLE_TREEITEM,
      optimization_guide::proto::AX_ROLE_TAB,
      optimization_guide::proto::AX_ROLE_SWITCH,
  };
  for (const auto role : kDisallowedRoles) {
    ContentNode node = MakeAnchor(1, "https://example.com/action");
    node.mutable_content_attributes()->set_aria_role(role);
    EXPECT_EQ(
        QualifySafeLink(ResolvedApcNode{.node = raw_ref(node)}),
        base::unexpected(LinkDisqualificationReason::kInteractiveAriaRole))
        << role;
  }
}

TEST(LinkQualifierTest, QualifySafeLinkRejectsInteractiveClickabilityReasons) {
  constexpr optimization_guide::proto::ClickabilityReason kDisallowedReasons[] =
      {
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_TRUE,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_EXPANDED_FALSE,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_TOGGLE,
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_SELECTABLE,
          optimization_guide::proto::CLICKABILITY_REASON_EDITABLE,
      };
  for (const auto reason : kDisallowedReasons) {
    ContentNode node = MakeAnchor(1, "https://example.com/menu");
    node.mutable_content_attributes()
        ->mutable_interaction_info()
        ->add_clickability_reasons(reason);
    EXPECT_EQ(
        QualifySafeLink(ResolvedApcNode{.node = raw_ref(node)}),
        base::unexpected(LinkDisqualificationReason::kInteractiveAriaRole))
        << reason;
  }

  // Allowed clickability reasons do not mask disallowed widget reasons.
  ContentNode mixed = MakeAnchor(2, "https://example.com/menu");
  mixed.mutable_content_attributes()
      ->mutable_interaction_info()
      ->add_clickability_reasons(
          optimization_guide::proto::CLICKABILITY_REASON_CLICK_HANDLER);
  mixed.mutable_content_attributes()
      ->mutable_interaction_info()
      ->add_clickability_reasons(
          optimization_guide::proto::CLICKABILITY_REASON_ARIA_HAS_POPUP);
  EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(mixed)}),
            base::unexpected(LinkDisqualificationReason::kInteractiveAriaRole));
}

TEST(LinkQualifierTest, QualifySafeLinkRejectsInvalidAndDisallowedUrls) {
  constexpr std::string_view kInvalidUrls[] = {
      "",
      "/relative/path",
      "https://user:pass@example.com/dest",
      "https://:pass@example.com/dest",
      "https://trusted.example@evil.example/",
      "https://x@example.com/inbox#delete",
  };
  for (std::string_view url : kInvalidUrls) {
    ContentNode node = MakeAnchor(1, url);
    EXPECT_EQ(
        QualifySafeLink(ResolvedApcNode{.node = raw_ref(node)}),
        base::unexpected(LinkDisqualificationReason::kMissingOrInvalidUrl))
        << url;
  }

  constexpr std::string_view kDisallowedUrls[] = {
      "javascript:void(0)",
      "mailto:user@example.com",
      "tel:+15551234567",
      "chrome://settings",
      "file:///etc/passwd",
      "data:text/html,hi",
      "blob:https://example.com/1234",
  };
  for (std::string_view url : kDisallowedUrls) {
    ContentNode node = MakeAnchor(2, url);
    EXPECT_EQ(QualifySafeLink(ResolvedApcNode{.node = raw_ref(node)}),
              base::unexpected(LinkDisqualificationReason::kDisallowedScheme))
        << url;
  }
}

TEST(LinkQualifierTest, ReasonToStringReturnsStableNames) {
  EXPECT_EQ(ToStringView(LinkDisqualificationReason::kNotAnchor), "not_anchor");
  EXPECT_EQ(ToStringView(LinkDisqualificationReason::kInteractionDisabled),
            "interaction_disabled");
  EXPECT_EQ(ToStringView(LinkDisqualificationReason::kInteractiveAriaRole),
            "interactive_aria_role");
  EXPECT_EQ(ToStringView(LinkDisqualificationReason::kMissingOrInvalidUrl),
            "missing_or_invalid_url");
  EXPECT_EQ(ToStringView(LinkDisqualificationReason::kDisallowedScheme),
            "disallowed_scheme");
}

}  // namespace

}  // namespace ttc
