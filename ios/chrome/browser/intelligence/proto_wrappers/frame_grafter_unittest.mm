// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/proto_wrappers/frame_grafter.h"

#import <map>
#import <string>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/unguessable_token.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

autofill::LocalFrameToken CreateLocalToken() {
  return autofill::LocalFrameToken(base::UnguessableToken::Create());
}

autofill::RemoteFrameToken CreateRemoteToken() {
  return autofill::RemoteFrameToken(base::UnguessableToken::Create());
}

optimization_guide::proto::ContentNode* AddIframePlaceholder(
    optimization_guide::proto::ContentNode* parent,
    int x,
    int y,
    int width,
    int height) {
  auto* placeholder = parent->add_children_nodes();
  placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* geometry =
      placeholder->mutable_content_attributes()->mutable_geometry();
  auto* box = geometry->mutable_visible_bounding_box();
  box->set_x(x);
  box->set_y(y);
  box->set_width(width);
  box->set_height(height);
  // A fully visible iframe has equal outer and visible boxes.
  *geometry->mutable_outer_bounding_box() = *box;
  return placeholder;
}

void SetFrameData(optimization_guide::proto::ContentNode* iframe_node,
                  const std::string& url,
                  const std::string& origin) {
  auto* frame_data = iframe_node->mutable_content_attributes()
                         ->mutable_iframe_data()
                         ->mutable_frame_data();
  frame_data->set_url(url);
  frame_data->mutable_security_origin()->set_opaque(false);
  frame_data->mutable_security_origin()->set_value(origin);
}

}  // namespace

using FrameGrafterTest = PlatformTest;

// Tests that grafting works when placeholder and content are matched via
// mapping (Rich Extraction partial merge).
TEST_F(FrameGrafterTest, GraftContent_RichExtraction_PartialMerge) {
  FrameGrafter grafter;

  autofill::LocalFrameToken local_token = CreateLocalToken();
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();

  // Set a placeholder that already has its attribute type populated to trigger
  // the partial merge. This is for Rich Extraction.
  optimization_guide::proto::ContentNode placeholder;
  placeholder.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  grafter.RegisterPlaceholder(remote_token, &placeholder);

  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  content->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Grafted Content");
  content->frame_data.set_title("Grafted Title");

  // Nothing grafted yet.
  EXPECT_EQ(placeholder.children_nodes_size(), 0);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  // Use a placer that fails if called because it should not be needed in this
  // test as all the content is mapped to a placeholder.
  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  // Verify that the placeholder was filled with the content as a child node.
  ASSERT_EQ(placeholder.children_nodes_size(), 1);
  EXPECT_EQ(placeholder.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Grafted Content");
  EXPECT_EQ(placeholder.content_attributes().iframe_data().frame_data().title(),
            "Grafted Title");
}

// Tests that grafting works when placeholder and content are matched via
// mapping (Light Extraction full replacement).
TEST_F(FrameGrafterTest, GraftContent_LightExtraction_FullReplacement) {
  FrameGrafter grafter;
  autofill::LocalFrameToken local_token = CreateLocalToken();
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();
  optimization_guide::proto::ContentNode placeholder;
  // No attribute type set, so it triggers full replacement.

  grafter.RegisterPlaceholder(remote_token, &placeholder);

  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  content->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Grafted Content");

  // In Light Extraction, frame_data is not merged separately.
  content->frame_data.set_title("Ignored Title");

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  // Verify that the placeholder was replaced by the content.
  EXPECT_EQ(placeholder.content_attributes().text_data().text_content(),
            "Grafted Content");
  // frame_data was ignored/lost in replacement.
  EXPECT_FALSE(placeholder.content_attributes().has_iframe_data());
}

// Tests that unregistered frame content that can't be mapped is correctly
// placed.
TEST_F(FrameGrafterTest, ResolveUnmappedFrames) {
  FrameGrafter grafter;
  autofill::LocalFrameToken local_token = CreateLocalToken();

  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  content->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Unregistered Content");
  content->frame_data.set_title("Unregistered Title");

  // Use mapping lookup that doesn't map to anything where the `placer` will be
  // used as a fallback.
  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> { return std::nullopt; });

  int call_count = 0;
  auto placer = base::BindRepeating(
      [](int* count, FrameGrafter::FrameContent unregistered) {
        (*count)++;
        EXPECT_EQ(unregistered.content.content_attributes()
                      .text_data()
                      .text_content(),
                  "Unregistered Content");
        EXPECT_EQ(unregistered.frame_data.title(), "Unregistered Title");
      },
      &call_count);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  EXPECT_EQ(call_count, 1);
}

// Tests that a placeholder registered within content which itself remains
// unregistered (a nested frame whose parent frame could not be resolved) does
// not outlive that content: the parent content is handed to the `placer` and
// destroyed, and the nested placeholder is reported as unresolved and cleared
// beforehand.
TEST_F(FrameGrafterTest, NestedPlaceholderInUnresolvedContent) {
  FrameGrafter grafter;
  autofill::LocalFrameToken parent_token = CreateLocalToken();
  autofill::RemoteFrameToken nested_token = CreateRemoteToken();

  FrameGrafter::FrameContent* parent = grafter.DeclareContent(parent_token);
  optimization_guide::proto::ContentNode* nested_placeholder =
      parent->content.add_children_nodes();
  grafter.RegisterPlaceholder(nested_token, nested_placeholder);

  // Nothing resolves: the parent stays unregistered and is placed, and the
  // nested placeholder stays unresolved.
  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> { return std::nullopt; });
  int placed_count = 0;
  auto placer = base::BindRepeating(
      [](const FrameGrafter* g, int* count,
         FrameGrafter::FrameContent unregistered) {
        (*count)++;
        EXPECT_TRUE(g->GetRemoteFrames().empty());
      },
      &grafter, &placed_count);
  int unresolved_count = 0;
  auto unresolved_handler = base::BindRepeating(
      [](int* count, const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved) { (*count)++; },
      &unresolved_count);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer,
                                     unresolved_handler);

  EXPECT_EQ(placed_count, 1);
  EXPECT_EQ(unresolved_count, 1);
  EXPECT_TRUE(grafter.GetRemoteFrames().empty());
}

// Tests that the root node of declared content is never reported as an
// unresolved placeholder, and that later valid placeholders still resolve.
// Grafting the content destroys that root, so the
// `unresolved_placeholder_handler` would receive a dangling pointer
// (crbug.com/587014421).
TEST_F(FrameGrafterTest, RootOfDeclaredContentIsNotReportedAsUnresolved) {
  FrameGrafter grafter;
  // Ordered `child < crafted < sibling` so resolving `child` purges the
  // upcoming `crafted` entry and `upper_bound()` still advances to `sibling`.
  autofill::RemoteFrameToken child_remote_token(
      base::UnguessableToken::CreateForTesting(0, 1));
  autofill::RemoteFrameToken crafted_remote_token(
      base::UnguessableToken::CreateForTesting(0, 2));
  autofill::RemoteFrameToken sibling_remote_token(
      base::UnguessableToken::CreateForTesting(0, 3));
  autofill::LocalFrameToken child_local_token = CreateLocalToken();
  autofill::LocalFrameToken sibling_local_token = CreateLocalToken();

  optimization_guide::proto::ContentNode main_frame_root;
  optimization_guide::proto::ContentNode* child_placeholder =
      AddIframePlaceholder(&main_frame_root, 0, 0, 100, 100);
  optimization_guide::proto::ContentNode* sibling_placeholder =
      AddIframePlaceholder(&main_frame_root, 0, 100, 100, 100);
  grafter.RegisterPlaceholder(child_remote_token, child_placeholder);
  grafter.RegisterPlaceholder(sibling_remote_token, sibling_placeholder);

  // Only a compromised renderer can return a frame root that is an iframe
  // placeholder. `crafted_remote_token` maps to no content.
  FrameGrafter::FrameContent* child = grafter.DeclareContent(child_local_token);
  child->content.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  grafter.RegisterPlaceholder(crafted_remote_token, &child->content);

  FrameGrafter::FrameContent* sibling =
      grafter.DeclareContent(sibling_local_token);
  sibling->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Sibling Content");

  std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken> mappings = {
      {child_remote_token, child_local_token},
      {sibling_remote_token, sibling_local_token},
  };
  auto mapping_lookup = base::BindRepeating(
      [](const std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken>&
             map,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        auto it = map.find(requested_remote);
        return it != map.end() ? std::make_optional(it->second) : std::nullopt;
      },
      mappings);
  // Ignores `unresolved` so a regression fails the expectation below rather
  // than dereferencing freed memory.
  std::vector<autofill::RemoteFrameToken> unresolved_tokens;
  auto unresolved_handler = base::BindRepeating(
      [](std::vector<autofill::RemoteFrameToken>* tokens,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved) {
        tokens->push_back(remote_token);
      },
      &unresolved_tokens);

  grafter.ResolveUnregisteredContent(mapping_lookup, base::DoNothing(),
                                     unresolved_handler);

  EXPECT_TRUE(unresolved_tokens.empty());
  ASSERT_EQ(child_placeholder->children_nodes_size(), 1);
  EXPECT_EQ(child_placeholder->children_nodes(0)
                .content_attributes()
                .attribute_type(),
            optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  ASSERT_EQ(sibling_placeholder->children_nodes_size(), 1);
  EXPECT_EQ(sibling_placeholder->children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Sibling Content");
}

// Tests that a placeholder inside redacted content is never reported as an
// unresolved placeholder, and its cross-site record is purged when the
// redacted subtree is destroyed (crbug.com/587014421).
TEST_F(FrameGrafterTest,
       PlaceholderInRedactedContentIsNotReportedAsUnresolved) {
  FrameGrafter grafter;
  // Ordered `earlier_nested < child < nested_unresolved` so `earlier_nested`
  // records into `cross_site_iframe_records_` before `child` destroys the
  // subtree, while `nested_unresolved` tests purging an upcoming entry.
  autofill::RemoteFrameToken earlier_nested_token(
      base::UnguessableToken::CreateForTesting(0, 1));
  autofill::RemoteFrameToken child_remote_token(
      base::UnguessableToken::CreateForTesting(0, 2));
  autofill::RemoteFrameToken nested_remote_token(
      base::UnguessableToken::CreateForTesting(0, 3));
  autofill::LocalFrameToken child_local_token = CreateLocalToken();
  autofill::LocalFrameToken earlier_nested_local_token = CreateLocalToken();

  optimization_guide::proto::AnnotatedPageContent apc;
  // Omit `visible_bounding_box` on `child_placeholder` so only
  // `earlier_nested_placeholder` records into `cross_site_iframe_records_`.
  optimization_guide::proto::ContentNode* child_placeholder =
      apc.mutable_root_node()->add_children_nodes();
  child_placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  grafter.RegisterPlaceholder(child_remote_token, child_placeholder);

  // Only a compromised renderer can return a redacted frame root with
  // children. `nested_remote_token` maps to no content.
  FrameGrafter::FrameContent* child = grafter.DeclareContent(child_local_token);
  child->content.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  child->content.mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
  optimization_guide::proto::ContentNode* earlier_nested_placeholder =
      AddIframePlaceholder(&child->content, 0, 0, 10, 10);
  grafter.RegisterPlaceholder(earlier_nested_token, earlier_nested_placeholder);
  optimization_guide::proto::ContentNode* nested_placeholder =
      AddIframePlaceholder(&child->content, 10, 0, 10, 10);
  grafter.RegisterPlaceholder(nested_remote_token, nested_placeholder);

  FrameGrafter::FrameContent* earlier_nested =
      grafter.DeclareContent(earlier_nested_local_token);
  earlier_nested->content.mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);

  std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken> mappings = {
      {child_remote_token, child_local_token},
      {earlier_nested_token, earlier_nested_local_token},
  };
  auto mapping_lookup = base::BindRepeating(
      [](const std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken>&
             map,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        auto it = map.find(requested_remote);
        return it != map.end() ? std::make_optional(it->second) : std::nullopt;
      },
      mappings);
  // Ignores `unresolved` so a regression fails the expectation below rather
  // than dereferencing freed memory.
  std::vector<autofill::RemoteFrameToken> unresolved_tokens;
  auto unresolved_handler = base::BindRepeating(
      [](std::vector<autofill::RemoteFrameToken>* tokens,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved) {
        tokens->push_back(remote_token);
      },
      &unresolved_tokens);

  grafter.ResolveUnregisteredContent(mapping_lookup, base::DoNothing(),
                                     unresolved_handler);
  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  EXPECT_TRUE(unresolved_tokens.empty());
  EXPECT_FALSE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
  EXPECT_TRUE(child_placeholder->content_attributes()
                  .iframe_data()
                  .has_redacted_frame_metadata());
  EXPECT_EQ(child_placeholder->children_nodes_size(), 0);
}

// Tests that self-grafting and multi-frame cycle placeholders are skipped
// instead of detaching `FrameContent` into a self-owning heap cycle, preserving
// the content for its legitimate parent placeholder or for `placer` cleanup.
TEST_F(FrameGrafterTest, SelfGraftAndCyclePlaceholdersAreSkipped) {
  FrameGrafter grafter;
  // `self_remote_token` sorts before `parent_remote_token` so a compromised
  // child frame mapping a descendant placeholder back to itself runs before the
  // legitimate parent placeholder.
  autofill::RemoteFrameToken self_remote_token(
      base::UnguessableToken::CreateForTesting(0, 1));
  autofill::RemoteFrameToken parent_remote_token(
      base::UnguessableToken::CreateForTesting(0, 2));
  autofill::RemoteFrameToken cycle_a_to_b_token(
      base::UnguessableToken::CreateForTesting(0, 3));
  autofill::RemoteFrameToken cycle_b_to_a_token(
      base::UnguessableToken::CreateForTesting(0, 4));
  autofill::LocalFrameToken child_local_token = CreateLocalToken();
  autofill::LocalFrameToken cycle_a_local_token = CreateLocalToken();
  autofill::LocalFrameToken cycle_b_local_token = CreateLocalToken();

  optimization_guide::proto::ContentNode main_frame_root;
  optimization_guide::proto::ContentNode* parent_placeholder =
      AddIframePlaceholder(&main_frame_root, 0, 0, 100, 100);
  grafter.RegisterPlaceholder(parent_remote_token, parent_placeholder);

  FrameGrafter::FrameContent* child = grafter.DeclareContent(child_local_token);
  child->frame_data.set_title("Legitimate Child");
  optimization_guide::proto::ContentNode* self_placeholder =
      AddIframePlaceholder(&child->content, 0, 0, 10, 10);
  grafter.RegisterPlaceholder(self_remote_token, self_placeholder);

  // Two-frame cycle (`cycle_a` <-> `cycle_b`) with no parent in the main frame.
  FrameGrafter::FrameContent* cycle_a =
      grafter.DeclareContent(cycle_a_local_token);
  optimization_guide::proto::ContentNode* a_to_b_placeholder =
      AddIframePlaceholder(&cycle_a->content, 0, 0, 10, 10);
  grafter.RegisterPlaceholder(cycle_a_to_b_token, a_to_b_placeholder);

  FrameGrafter::FrameContent* cycle_b =
      grafter.DeclareContent(cycle_b_local_token);
  optimization_guide::proto::ContentNode* b_to_a_placeholder =
      AddIframePlaceholder(&cycle_b->content, 0, 0, 10, 10);
  grafter.RegisterPlaceholder(cycle_b_to_a_token, b_to_a_placeholder);

  std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken> mappings = {
      {self_remote_token, child_local_token},
      {parent_remote_token, child_local_token},
      {cycle_a_to_b_token, cycle_b_local_token},
      {cycle_b_to_a_token, cycle_a_local_token},
  };
  auto mapping_lookup = base::BindRepeating(
      [](const std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken>&
             map,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        auto it = map.find(requested_remote);
        return it != map.end() ? std::make_optional(it->second) : std::nullopt;
      },
      mappings);

  int placed_count = 0;
  auto placer = base::BindRepeating(
      [](int* count, FrameGrafter::FrameContent unregistered) { (*count)++; },
      &placed_count);
  std::vector<autofill::RemoteFrameToken> unresolved_tokens;
  auto unresolved_handler = base::BindRepeating(
      [](std::vector<autofill::RemoteFrameToken>* tokens,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved) {
        tokens->push_back(remote_token);
      },
      &unresolved_tokens);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer,
                                     unresolved_handler);

  EXPECT_TRUE(unresolved_tokens.empty());
  ASSERT_EQ(parent_placeholder->children_nodes_size(), 1);
  EXPECT_EQ(parent_placeholder->content_attributes()
                .iframe_data()
                .frame_data()
                .title(),
            "Legitimate Child");
  EXPECT_EQ(placed_count, 1);
}

// Tests that cross-site iframe placeholders recorded within content that
// remains unregistered (both a resolved redacted child and an unresolved
// grandchild inside a resolved child) do not leave dangling pointers in
// `cross_site_iframe_records_` when the unregistered parent is destroyed, while
// metadata for a cross-site iframe in a resolved frame survives.
TEST_F(FrameGrafterTest, NestedCrossSitePlaceholdersInUnresolvedContent) {
  optimization_guide::proto::AnnotatedPageContent apc;
  FrameGrafter grafter;
  autofill::LocalFrameToken parent_token = CreateLocalToken();
  autofill::RemoteFrameToken child_remote_token = CreateRemoteToken();
  autofill::LocalFrameToken child_local_token = CreateLocalToken();
  autofill::RemoteFrameToken grandchild_remote_token = CreateRemoteToken();
  autofill::RemoteFrameToken redacted_remote_token = CreateRemoteToken();
  autofill::LocalFrameToken redacted_local_token = CreateLocalToken();
  autofill::RemoteFrameToken resolved_parent_remote_token = CreateRemoteToken();
  autofill::LocalFrameToken resolved_parent_local_token = CreateLocalToken();
  autofill::RemoteFrameToken surviving_remote_token = CreateRemoteToken();

  FrameGrafter::FrameContent* parent = grafter.DeclareContent(parent_token);

  // 1. A child placeholder in `parent` that resolves to `child_local_token`,
  // which itself contains an unresolved cross-site `grandchild_placeholder`.
  optimization_guide::proto::ContentNode* child_placeholder =
      parent->content.add_children_nodes();
  child_placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  grafter.RegisterPlaceholder(child_remote_token, child_placeholder);

  FrameGrafter::FrameContent* child = grafter.DeclareContent(child_local_token);
  optimization_guide::proto::ContentNode* grandchild_placeholder =
      AddIframePlaceholder(&child->content, 20, 30, 100, 80);
  grafter.RegisterPlaceholder(grandchild_remote_token, grandchild_placeholder);

  // 2. A sibling placeholder in `parent` that resolves to a redacted frame
  // (`MergeContent` records it in `cross_site_iframe_records_`).
  optimization_guide::proto::ContentNode* redacted_placeholder =
      AddIframePlaceholder(&parent->content, 10, 10, 50, 50);
  grafter.RegisterPlaceholder(redacted_remote_token, redacted_placeholder);

  FrameGrafter::FrameContent* redacted_child =
      grafter.DeclareContent(redacted_local_token);
  redacted_child->content.mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);

  // 3. A resolved frame grafted into `apc.root_node()` containing a cross-site
  // iframe placeholder whose metadata must survive.
  optimization_guide::proto::ContentNode* resolved_parent_placeholder =
      AddIframePlaceholder(apc.mutable_root_node(), 50, 100, 300, 200);
  grafter.RegisterPlaceholder(resolved_parent_remote_token,
                              resolved_parent_placeholder);

  FrameGrafter::FrameContent* resolved_parent =
      grafter.DeclareContent(resolved_parent_local_token);
  optimization_guide::proto::ContentNode* surviving_placeholder =
      AddIframePlaceholder(&resolved_parent->content, 15, 25, 120, 90);
  auto* surviving_frame_data =
      surviving_placeholder->mutable_content_attributes()
          ->mutable_iframe_data()
          ->mutable_frame_data();
  surviving_frame_data->set_url("https://cross-site.example/frame");
  auto* security_origin = surviving_frame_data->mutable_security_origin();
  security_origin->set_opaque(false);
  security_origin->set_value("https://cross-site.example");
  grafter.RegisterPlaceholder(surviving_remote_token, surviving_placeholder);

  // `child_remote_token` and `redacted_remote_token` resolve into `parent`
  // (which stays unregistered), while `resolved_parent_remote_token` resolves
  // into `apc.root_node()`. Both `grandchild_remote_token` and
  // `surviving_remote_token` stay unresolved.
  auto mapping_lookup = base::BindRepeating(
      [](const std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken>&
             mappings,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (auto it = mappings.find(requested_remote); it != mappings.end()) {
          return it->second;
        }
        return std::nullopt;
      },
      std::map<autofill::RemoteFrameToken, autofill::LocalFrameToken>{
          {child_remote_token, child_local_token},
          {redacted_remote_token, redacted_local_token},
          {resolved_parent_remote_token, resolved_parent_local_token},
      });
  int placed_count = 0;
  auto placer = base::BindRepeating(
      [](int* count, FrameGrafter::FrameContent unregistered) { (*count)++; },
      &placed_count);
  int unresolved_count = 0;
  auto unresolved_handler = base::BindRepeating(
      [](FrameGrafter* g, int* count,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved) {
        (*count)++;
        g->RecordCrossSiteIframePlaceholder(*unresolved);
      },
      &grafter, &unresolved_count);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer,
                                     unresolved_handler);

  TranslateIframeNodeGeometries(&apc);
  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  EXPECT_EQ(placed_count, 1);
  EXPECT_EQ(unresolved_count, 2);
  EXPECT_TRUE(grafter.GetRemoteFrames().empty());

  ASSERT_TRUE(apc.has_gemini_in_chrome_page_metadata());
  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  // The grafted parent iframe is listed first (DFS order), without url/origin
  // because its declared content has no frame data.
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);
  const auto& parent_info = screenshot_info.iframe_info(0);
  EXPECT_FALSE(parent_info.has_url());
  EXPECT_FALSE(parent_info.has_security_origin());
  EXPECT_EQ(parent_info.bounding_box().x(), 50);
  EXPECT_EQ(parent_info.bounding_box().y(), 100);
  EXPECT_EQ(parent_info.bounding_box().width(), 300);
  EXPECT_EQ(parent_info.bounding_box().height(), 200);

  const auto& info = screenshot_info.iframe_info(1);
  EXPECT_EQ(info.url(), "https://cross-site.example/frame");
  EXPECT_FALSE(info.security_origin().opaque());
  EXPECT_EQ(info.security_origin().value(), "https://cross-site.example");
  EXPECT_EQ(info.bounding_box().x(), 65);
  EXPECT_EQ(info.bounding_box().y(), 125);
  EXPECT_EQ(info.bounding_box().width(), 120);
  EXPECT_EQ(info.bounding_box().height(), 90);
  EXPECT_TRUE(info.bounding_box().is_screenshot_relative());
}

// Tests that double placeholder registration is ignored.
TEST_F(FrameGrafterTest, DoubleRegistration) {
  FrameGrafter grafter;
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();
  autofill::LocalFrameToken local_token = CreateLocalToken();
  optimization_guide::proto::ContentNode placeholder1;
  placeholder1.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  optimization_guide::proto::ContentNode placeholder2;
  placeholder2.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  grafter.RegisterPlaceholder(remote_token, &placeholder1);
  grafter.RegisterPlaceholder(remote_token, &placeholder2);

  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  content->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Grafted Content");

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  ASSERT_EQ(placeholder1.children_nodes_size(), 1);
  EXPECT_EQ(placeholder1.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Grafted Content");
  // placeholder2 should be untouched/empty (and specifically have 0 children)
  // because the second registration is ignored.
  EXPECT_EQ(placeholder2.children_nodes_size(), 0);
}

// Tests that double added content is ignored.
TEST_F(FrameGrafterTest, DoubleDeclareContent) {
  FrameGrafter grafter;
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();
  autofill::LocalFrameToken local_token = CreateLocalToken();

  FrameGrafter::FrameContent* content1 = grafter.DeclareContent(local_token);
  content1->content.mutable_content_attributes()
      ->mutable_text_data()
      ->set_text_content("Content 1");
  // Declare the same token again should return nullptr.
  FrameGrafter::FrameContent* content2 = grafter.DeclareContent(local_token);
  EXPECT_FALSE(content2);

  optimization_guide::proto::ContentNode placeholder;
  placeholder.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  grafter.RegisterPlaceholder(remote_token, &placeholder);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  // Should get the first content.
  ASSERT_EQ(placeholder.children_nodes_size(), 1);
  EXPECT_EQ(placeholder.children_nodes(0)
                .content_attributes()
                .text_data()
                .text_content(),
            "Content 1");
}

// Tests that grafting works when the declared content has
// redacted_frame_metadata.
TEST_F(FrameGrafterTest, GraftContent_RedactedIframe) {
  FrameGrafter grafter;
  autofill::LocalFrameToken local_token = CreateLocalToken();
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();
  optimization_guide::proto::ContentNode placeholder;

  placeholder.mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  placeholder.mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->set_title("Original Title");

  grafter.RegisterPlaceholder(remote_token, &placeholder);

  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  content->content.mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());

  // No children nodes should be added.
  EXPECT_EQ(placeholder.children_nodes_size(), 0);

  // The placeholder's iframe_data should now contain the redacted metadata.
  EXPECT_TRUE(placeholder.content_attributes()
                  .iframe_data()
                  .has_redacted_frame_metadata());
  EXPECT_EQ(placeholder.content_attributes()
                .iframe_data()
                .redacted_frame_metadata()
                .reason(),
            optimization_guide::proto::
                IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);

  // The original frame_data (e.g. "Original Title") should be cleared because
  // it's a oneof.
  EXPECT_FALSE(placeholder.content_attributes().iframe_data().has_frame_data());
}

// Tests that ResolveUnregisteredContent invokes the unresolved callback for
// placeholders that couldn't be resolved.
TEST_F(FrameGrafterTest, UnresolvedPlaceholdersHandled) {
  FrameGrafter grafter;
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();
  optimization_guide::proto::ContentNode placeholder;
  grafter.RegisterPlaceholder(remote_token, &placeholder);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> { return std::nullopt; });

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  std::vector<std::pair<autofill::RemoteFrameToken,
                        optimization_guide::proto::ContentNode*>>
      unresolved;
  auto unresolved_handler = base::BindRepeating(
      [](std::vector<std::pair<autofill::RemoteFrameToken,
                               optimization_guide::proto::ContentNode*>>*
             unresolved_list,
         const autofill::RemoteFrameToken& remote_token,
         optimization_guide::proto::ContentNode* unresolved_placeholder) {
        unresolved_list->emplace_back(remote_token, unresolved_placeholder);
      },
      &unresolved);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer,
                                     unresolved_handler);

  ASSERT_EQ(unresolved.size(), 1u);
  EXPECT_EQ(unresolved[0].first, remote_token);
  EXPECT_EQ(unresolved[0].second, &placeholder);
}

// Tests that redaction bounding boxes from root and child frames, translated
// by `TranslateIframeNodeGeometries` using the placeholder origin, are
// collected via post-assembly tree traversal.
TEST_F(FrameGrafterTest, CollectsTranslatedFormControlRedactionBoxes) {
  autofill::LocalFrameToken local_token = CreateLocalToken();
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();

  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode& root_node = *apc.mutable_root_node();
  FrameGrafter grafter;

  // Root frame child node with a redaction box at (10, 20, 100, 30).
  auto* root_control = root_node.add_children_nodes();
  root_control->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_redaction_decision(
          optimization_guide::proto::
              REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  auto* root_box = root_control->mutable_content_attributes()
                       ->mutable_geometry()
                       ->mutable_visible_bounding_box();
  root_box->set_x(10);
  root_box->set_y(20);
  root_box->set_width(100);
  root_box->set_height(30);

  // Placeholder positioned at (50, 100, 400, 300).
  auto* placeholder = root_node.add_children_nodes();
  placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* iframe_box = placeholder->mutable_content_attributes()
                         ->mutable_geometry()
                         ->mutable_visible_bounding_box();
  iframe_box->set_x(50);
  iframe_box->set_y(100);
  iframe_box->set_width(400);
  iframe_box->set_height(300);
  *placeholder->mutable_content_attributes()
       ->mutable_geometry()
       ->mutable_outer_bounding_box() = *iframe_box;
  grafter.RegisterPlaceholder(remote_token, placeholder);

  // Subframe has a child node with redaction decision at local coordinates (15,
  // 25, 80, 20).
  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  auto* sub_control = content->content.add_children_nodes();
  sub_control->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_redaction_decision(
          optimization_guide::proto::
              REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
  auto* sub_box = sub_control->mutable_content_attributes()
                      ->mutable_geometry()
                      ->mutable_visible_bounding_box();
  sub_box->set_x(15);
  sub_box->set_y(25);
  sub_box->set_width(80);
  sub_box->set_height(20);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());
  TranslateIframeNodeGeometries(&apc);
  grafter.set_has_sensitive_fields_to_redact(true);
  grafter.CollectFormControlRedactionBoxesFromTree(root_node);

  const auto& boxes = grafter.universal_bounding_boxes_for_redaction();
  ASSERT_EQ(boxes.size(), 2u);

  // Main frame box is untouched: (10, 20, 100, 30).
  EXPECT_TRUE(
      CGRectEqualToRect(boxes[0].visible_box, CGRectMake(10, 20, 100, 30)));
  EXPECT_EQ(
      boxes[0].decision,
      optimization_guide::proto::REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);

  // Child frame box is shifted by placeholder (50, 100): (65, 125, 80, 20).
  EXPECT_TRUE(
      CGRectEqualToRect(boxes[1].visible_box, CGRectMake(65, 125, 80, 20)));
  EXPECT_EQ(boxes[1].decision,
            optimization_guide::proto::
                REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
}

// Tests that redaction bounding boxes inside multi-level nested iframes (Main
// -> Iframe A -> Iframe B) are collected with all ancestor offsets applied.
TEST_F(FrameGrafterTest, MultiLevelNestedIframeRedactionBoxes) {
  autofill::LocalFrameToken local_token_a = CreateLocalToken();
  autofill::RemoteFrameToken remote_token_a = CreateRemoteToken();
  autofill::LocalFrameToken local_token_b = CreateLocalToken();
  autofill::RemoteFrameToken remote_token_b = CreateRemoteToken();

  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode& root_node = *apc.mutable_root_node();
  FrameGrafter grafter;

  // Iframe A placeholder at (100, 200, 500, 400).
  auto* placeholder_a = root_node.add_children_nodes();
  placeholder_a->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* box_a = placeholder_a->mutable_content_attributes()
                    ->mutable_geometry()
                    ->mutable_visible_bounding_box();
  box_a->set_x(100);
  box_a->set_y(200);
  box_a->set_width(500);
  box_a->set_height(400);
  *placeholder_a->mutable_content_attributes()
       ->mutable_geometry()
       ->mutable_outer_bounding_box() = *box_a;
  grafter.RegisterPlaceholder(remote_token_a, placeholder_a);

  // Content A contains Iframe B placeholder at local coordinates (30, 40, 200,
  // 150).
  FrameGrafter::FrameContent* content_a = grafter.DeclareContent(local_token_a);
  auto* placeholder_b = content_a->content.add_children_nodes();
  placeholder_b->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* box_b = placeholder_b->mutable_content_attributes()
                    ->mutable_geometry()
                    ->mutable_visible_bounding_box();
  box_b->set_x(30);
  box_b->set_y(40);
  box_b->set_width(200);
  box_b->set_height(150);
  *placeholder_b->mutable_content_attributes()
       ->mutable_geometry()
       ->mutable_outer_bounding_box() = *box_b;
  grafter.RegisterPlaceholder(remote_token_b, placeholder_b);

  // Content B contains a sensitive payment form control at local coordinates
  // (10, 15, 60, 20).
  FrameGrafter::FrameContent* content_b = grafter.DeclareContent(local_token_b);
  auto* sub_control = content_b->content.add_children_nodes();
  sub_control->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_redaction_decision(
          optimization_guide::proto::
              REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
  auto* sub_box = sub_control->mutable_content_attributes()
                      ->mutable_geometry()
                      ->mutable_visible_bounding_box();
  sub_box->set_x(10);
  sub_box->set_y(15);
  sub_box->set_width(60);
  sub_box->set_height(20);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken rem_a, autofill::LocalFrameToken loc_a,
         autofill::RemoteFrameToken rem_b, autofill::LocalFrameToken loc_b,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == rem_a) {
          return loc_a;
        }
        if (requested_remote == rem_b) {
          return loc_b;
        }
        return std::nullopt;
      },
      remote_token_a, local_token_a, remote_token_b, local_token_b);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());
  TranslateIframeNodeGeometries(&apc);
  grafter.set_has_sensitive_fields_to_redact(true);
  grafter.CollectFormControlRedactionBoxesFromTree(root_node);

  const auto& boxes = grafter.universal_bounding_boxes_for_redaction();
  ASSERT_EQ(boxes.size(), 1u);

  // Expected offset = (100 + 30 + 10, 200 + 40 + 15) = (140, 255).
  EXPECT_TRUE(
      CGRectEqualToRect(boxes[0].visible_box, CGRectMake(140, 255, 60, 20)));
  EXPECT_EQ(boxes[0].decision,
            optimization_guide::proto::
                REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
}

// Test that if an intermediate parent iframe has no visible bounding box (e.g.
// display: none), its child redaction boxes are skipped.
TEST_F(FrameGrafterTest, HiddenParentIframeSkipsChildRedactions) {
  autofill::LocalFrameToken local_token = CreateLocalToken();
  autofill::RemoteFrameToken remote_token = CreateRemoteToken();

  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode& root_node = *apc.mutable_root_node();
  FrameGrafter grafter;

  // Iframe placeholder with NO visible bounding box.
  auto* placeholder = root_node.add_children_nodes();
  placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  grafter.RegisterPlaceholder(remote_token, placeholder);

  // Subframe has a child node with a redaction decision.
  FrameGrafter::FrameContent* content = grafter.DeclareContent(local_token);
  auto* sub_control = content->content.add_children_nodes();
  sub_control->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_redaction_decision(
          optimization_guide::proto::
              REDACTION_DECISION_REDACTED_IS_SENSITIVE_PAYMENT_FIELD);
  auto* sub_box = sub_control->mutable_content_attributes()
                      ->mutable_geometry()
                      ->mutable_visible_bounding_box();
  sub_box->set_x(15);
  sub_box->set_y(25);
  sub_box->set_width(80);
  sub_box->set_height(20);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken remote, autofill::LocalFrameToken local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == remote) {
          return local;
        }
        return std::nullopt;
      },
      remote_token, local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  grafter.ResolveUnregisteredContent(mapping_lookup, placer, base::DoNothing());
  TranslateIframeNodeGeometries(&apc);
  grafter.set_has_sensitive_fields_to_redact(true);
  grafter.CollectFormControlRedactionBoxesFromTree(root_node);

  const auto& boxes = grafter.universal_bounding_boxes_for_redaction();
  EXPECT_TRUE(boxes.empty());
}

// Test that CollectFormControlRedactionBoxesFromTree skips tree traversal when
// has_sensitive_fields_to_redact is false.
TEST_F(FrameGrafterTest,
       CollectFormControlRedactionBoxesFromTree_SkipsWhenNoSensitiveFields) {
  FrameGrafter grafter;
  optimization_guide::proto::ContentNode root_node;

  auto* root_control = root_node.add_children_nodes();
  root_control->mutable_content_attributes()
      ->mutable_form_control_data()
      ->set_redaction_decision(
          optimization_guide::proto::
              REDACTION_DECISION_REDACTED_HAS_BEEN_PASSWORD);
  auto* root_box = root_control->mutable_content_attributes()
                       ->mutable_geometry()
                       ->mutable_visible_bounding_box();
  root_box->set_x(10);
  root_box->set_y(20);
  root_box->set_width(100);
  root_box->set_height(30);

  EXPECT_FALSE(grafter.has_sensitive_fields_to_redact());
  grafter.CollectFormControlRedactionBoxesFromTree(root_node);

  EXPECT_TRUE(grafter.universal_bounding_boxes_for_redaction().empty());
}

// Test that FrameGrafter records cross-site iframe placeholders and correctly
// populates screenshot_info on AnnotatedPageContent.
TEST_F(FrameGrafterTest,
       RecordCrossSiteIframePlaceholderAndPopulateScreenshotInfo) {
  optimization_guide::proto::AnnotatedPageContent apc;
  auto* placeholder = apc.mutable_root_node()->add_children_nodes();
  FrameGrafter grafter;
  auto* content_attrs = placeholder->mutable_content_attributes();
  content_attrs->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  auto* box = content_attrs->mutable_geometry()->mutable_visible_bounding_box();
  box->set_x(15);
  box->set_y(45);
  box->set_width(320);
  box->set_height(240);

  auto* frame_data = content_attrs->mutable_iframe_data()->mutable_frame_data();
  frame_data->set_url("https://cross-site.example/embed");
  auto* security_origin = frame_data->mutable_security_origin();
  security_origin->set_opaque(false);
  security_origin->set_value("https://cross-site.example");

  grafter.RecordCrossSiteIframePlaceholder(*placeholder);

  apc.mutable_viewport_geometry()->set_width(390);
  apc.mutable_viewport_geometry()->set_height(844);

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  ASSERT_TRUE(apc.has_gemini_in_chrome_page_metadata());
  ASSERT_TRUE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  EXPECT_EQ(screenshot_info.screenshot_size().width(), 390);
  EXPECT_EQ(screenshot_info.screenshot_size().height(), 844);
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);

  const auto& info = screenshot_info.iframe_info(0);
  EXPECT_EQ(info.url(), "https://cross-site.example/embed");
  EXPECT_FALSE(info.security_origin().opaque());
  EXPECT_EQ(info.security_origin().value(), "https://cross-site.example");
  EXPECT_EQ(info.bounding_box().x(), 15);
  EXPECT_EQ(info.bounding_box().y(), 45);
  EXPECT_EQ(info.bounding_box().width(), 320);
  EXPECT_EQ(info.bounding_box().height(), 240);
  EXPECT_TRUE(info.bounding_box().is_screenshot_relative());
}

// Tests that `PopulateScreenshotInfo` omits `screenshot_info` when
// `TranslateIframeNodeGeometries` clips away the visible box of every recorded
// cross-site iframe.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_OmitsScreenshotInfoWhenAllRecordsAreClipped) {
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_viewport_geometry()->set_width(390);
  apc.mutable_viewport_geometry()->set_height(844);
  // A same-site iframe scrolled 100px above the top of the viewport.
  optimization_guide::proto::ContentNode* parent_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 20, 0, 300, 200);
  optimization_guide::proto::BoundingRect* parent_outer_box =
      parent_iframe->mutable_content_attributes()
          ->mutable_geometry()
          ->mutable_outer_bounding_box();
  parent_outer_box->set_y(-100);
  parent_outer_box->set_height(300);
  // A nested cross-site placeholder in the scrolled-out part of the parent.
  optimization_guide::proto::ContentNode* nested_placeholder =
      AddIframePlaceholder(parent_iframe, 10, 20, 100, 50);
  FrameGrafter grafter;
  grafter.RecordCrossSiteIframePlaceholder(*nested_placeholder);

  TranslateIframeNodeGeometries(&apc);
  ASSERT_FALSE(nested_placeholder->content_attributes()
                   .geometry()
                   .has_visible_bounding_box());
  // With `all_frames`, the visible parent iframe would be listed.
  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/false);

  EXPECT_FALSE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
}

// Tests that `PopulateScreenshotInfo` lists every visible iframe in DFS order
// with the url and origin of its `frame_data`, even without any record.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_AddsEntryForEveryVisibleIframe) {
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_viewport_geometry()->set_width(390);
  apc.mutable_viewport_geometry()->set_height(844);
  optimization_guide::proto::ContentNode* same_site_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 10, 20, 300, 200);
  SetFrameData(same_site_iframe, "https://sub.example.com/frame",
               "https://sub.example.com");
  optimization_guide::proto::ContentNode* cross_site_iframe =
      AddIframePlaceholder(same_site_iframe, 30, 40, 100, 80);
  SetFrameData(cross_site_iframe, "https://cross-site.example/frame",
               "https://cross-site.example");
  FrameGrafter grafter;

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  ASSERT_TRUE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  EXPECT_EQ(screenshot_info.screenshot_size().width(), 390);
  EXPECT_EQ(screenshot_info.screenshot_size().height(), 844);
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);

  const auto& same_site_info = screenshot_info.iframe_info(0);
  EXPECT_EQ(same_site_info.url(), "https://sub.example.com/frame");
  EXPECT_EQ(same_site_info.security_origin().value(),
            "https://sub.example.com");
  EXPECT_EQ(same_site_info.bounding_box().x(), 10);
  EXPECT_EQ(same_site_info.bounding_box().y(), 20);
  EXPECT_EQ(same_site_info.bounding_box().width(), 300);
  EXPECT_EQ(same_site_info.bounding_box().height(), 200);
  EXPECT_TRUE(same_site_info.bounding_box().is_screenshot_relative());

  const auto& cross_site_info = screenshot_info.iframe_info(1);
  EXPECT_EQ(cross_site_info.url(), "https://cross-site.example/frame");
  EXPECT_EQ(cross_site_info.security_origin().value(),
            "https://cross-site.example");
  EXPECT_EQ(cross_site_info.bounding_box().x(), 30);
  EXPECT_EQ(cross_site_info.bounding_box().y(), 40);
  EXPECT_EQ(cross_site_info.bounding_box().width(), 100);
  EXPECT_EQ(cross_site_info.bounding_box().height(), 80);
  EXPECT_TRUE(cross_site_info.bounding_box().is_screenshot_relative());
}

// Tests that a redacted placeholder, which lost its `frame_data`, takes its url
// and origin from its record, while other iframes are still listed.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_UsesRecordForRedactedPlaceholder) {
  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode* redacted_placeholder =
      AddIframePlaceholder(apc.mutable_root_node(), 5, 10, 50, 60);
  SetFrameData(redacted_placeholder, "https://cross-site.example/redacted",
               "https://cross-site.example");
  optimization_guide::proto::ContentNode* grafted_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 100, 120, 70, 80);
  SetFrameData(grafted_iframe, "https://example.com/grafted",
               "https://example.com");
  FrameGrafter grafter;
  grafter.RecordCrossSiteIframePlaceholder(*redacted_placeholder);
  // Redaction replaces `frame_data` through the `IframeData.data` oneof.
  redacted_placeholder->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);
  ASSERT_FALSE(redacted_placeholder->content_attributes()
                   .iframe_data()
                   .has_frame_data());

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);

  const auto& redacted_info = screenshot_info.iframe_info(0);
  EXPECT_EQ(redacted_info.url(), "https://cross-site.example/redacted");
  EXPECT_EQ(redacted_info.security_origin().value(),
            "https://cross-site.example");
  EXPECT_EQ(redacted_info.bounding_box().x(), 5);
  EXPECT_EQ(redacted_info.bounding_box().y(), 10);

  const auto& grafted_info = screenshot_info.iframe_info(1);
  EXPECT_EQ(grafted_info.url(), "https://example.com/grafted");
  EXPECT_EQ(grafted_info.security_origin().value(), "https://example.com");
  EXPECT_EQ(grafted_info.bounding_box().x(), 100);
  EXPECT_EQ(grafted_info.bounding_box().y(), 120);
}

// Tests that a visible iframe without `frame_data` or a record is listed
// without url or origin, so the server treats it as cross-site.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_IframeWithoutFrameDataFailsClosed) {
  optimization_guide::proto::AnnotatedPageContent apc;
  AddIframePlaceholder(apc.mutable_root_node(), 15, 25, 120, 90);
  FrameGrafter grafter;

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);
  const auto& info = screenshot_info.iframe_info(0);
  EXPECT_FALSE(info.has_url());
  EXPECT_FALSE(info.has_security_origin());
  EXPECT_EQ(info.bounding_box().x(), 15);
  EXPECT_EQ(info.bounding_box().y(), 25);
  EXPECT_EQ(info.bounding_box().width(), 120);
  EXPECT_EQ(info.bounding_box().height(), 90);
  EXPECT_TRUE(info.bounding_box().is_screenshot_relative());
}

// Tests that an iframe url is kept only if it is same-origin with the entry's
// origin. A mismatched url from `frame_data` or from a record is dropped, and
// so is an `about:blank` url. The origin is always kept.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_KeepsUrlOnlyIfSameOriginWithOrigin) {
  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode* matching_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 0, 0, 10, 10);
  SetFrameData(matching_iframe, "https://example.com/frame",
               "https://example.com");
  optimization_guide::proto::ContentNode* spoofed_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 20, 0, 10, 10);
  SetFrameData(spoofed_iframe, "https://www.google.com/recaptcha/api",
               "https://evil.example");
  optimization_guide::proto::ContentNode* spoofed_placeholder =
      AddIframePlaceholder(apc.mutable_root_node(), 40, 0, 10, 10);
  SetFrameData(spoofed_placeholder, "https://www.google.com/recaptcha/api",
               "https://evil.example");
  optimization_guide::proto::ContentNode* about_blank_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 60, 0, 10, 10);
  SetFrameData(about_blank_iframe, "about:blank", "https://example.com");
  FrameGrafter grafter;
  grafter.RecordCrossSiteIframePlaceholder(*spoofed_placeholder);
  spoofed_placeholder->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_redacted_frame_metadata()
      ->set_reason(
          optimization_guide::proto::
              IframeData_RedactedFrameMetadata_Reason_REASON_CROSS_SITE);

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 4);

  const auto& matching_info = screenshot_info.iframe_info(0);
  EXPECT_EQ(matching_info.url(), "https://example.com/frame");
  EXPECT_EQ(matching_info.security_origin().value(), "https://example.com");

  const auto& spoofed_info = screenshot_info.iframe_info(1);
  EXPECT_FALSE(spoofed_info.has_url());
  EXPECT_EQ(spoofed_info.security_origin().value(), "https://evil.example");
  EXPECT_EQ(spoofed_info.bounding_box().x(), 20);

  const auto& spoofed_record_info = screenshot_info.iframe_info(2);
  EXPECT_FALSE(spoofed_record_info.has_url());
  EXPECT_EQ(spoofed_record_info.security_origin().value(),
            "https://evil.example");
  EXPECT_EQ(spoofed_record_info.bounding_box().x(), 40);

  const auto& about_blank_info = screenshot_info.iframe_info(3);
  EXPECT_FALSE(about_blank_info.has_url());
  EXPECT_EQ(about_blank_info.security_origin().value(), "https://example.com");
}

// Tests that `screenshot_info` is not written when no iframe has a visible box.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_OmitsScreenshotInfoWithoutVisibleIframes) {
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_viewport_geometry()->set_width(390);
  apc.mutable_viewport_geometry()->set_height(844);
  apc.mutable_root_node()
      ->add_children_nodes()
      ->mutable_content_attributes()
      ->set_attribute_type(optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT);
  optimization_guide::proto::ContentNode* hidden_iframe =
      apc.mutable_root_node()->add_children_nodes();
  hidden_iframe->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  SetFrameData(hidden_iframe, "https://example.com/hidden",
               "https://example.com");
  FrameGrafter grafter;

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  EXPECT_FALSE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
}

// Tests that `PopulateScreenshotInfo` lists only the recorded cross-site iframe
// placeholders when `all_frames` is false.
TEST_F(FrameGrafterTest,
       PopulateScreenshotInfo_OnlyRecordsWhenAllFramesDisabled) {
  optimization_guide::proto::AnnotatedPageContent apc;
  optimization_guide::proto::ContentNode* recorded_placeholder =
      AddIframePlaceholder(apc.mutable_root_node(), 5, 10, 50, 60);
  SetFrameData(recorded_placeholder, "https://cross-site.example/recorded",
               "https://cross-site.example");
  optimization_guide::proto::ContentNode* grafted_iframe =
      AddIframePlaceholder(apc.mutable_root_node(), 100, 120, 70, 80);
  SetFrameData(grafted_iframe, "https://example.com/grafted",
               "https://example.com");
  FrameGrafter grafter;
  grafter.RecordCrossSiteIframePlaceholder(*recorded_placeholder);

  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/false);

  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);
  EXPECT_EQ(screenshot_info.iframe_info(0).url(),
            "https://cross-site.example/recorded");
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().x(), 5);
}

// Tests that a cross-site iframe nested inside an ancestor iframe includes the
// ancestor's offset, applied by `TranslateIframeNodeGeometries`, in its
// screenshot bounding box.
TEST_F(FrameGrafterTest, NestedCrossSiteIframeUsesTranslatedBox) {
  optimization_guide::proto::AnnotatedPageContent apc;
  FrameGrafter grafter;
  autofill::LocalFrameToken parent_local_token = CreateLocalToken();
  autofill::RemoteFrameToken parent_remote_token = CreateRemoteToken();
  autofill::RemoteFrameToken nested_remote_token = CreateRemoteToken();

  auto* root_node = apc.mutable_root_node();

  // Parent iframe placeholder in root at (50, 100, 300, 200).
  auto* parent_placeholder = root_node->add_children_nodes();
  parent_placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* parent_box = parent_placeholder->mutable_content_attributes()
                         ->mutable_geometry()
                         ->mutable_visible_bounding_box();
  parent_box->set_x(50);
  parent_box->set_y(100);
  parent_box->set_width(300);
  parent_box->set_height(200);
  *parent_placeholder->mutable_content_attributes()
       ->mutable_geometry()
       ->mutable_outer_bounding_box() = *parent_box;
  grafter.RegisterPlaceholder(parent_remote_token, parent_placeholder);

  // Content for parent iframe contains a nested cross-site iframe placeholder
  // at (20, 30, 100, 80).
  FrameGrafter::FrameContent* parent_content =
      grafter.DeclareContent(parent_local_token);
  auto* nested_placeholder = parent_content->content.add_children_nodes();
  nested_placeholder->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);
  auto* nested_box = nested_placeholder->mutable_content_attributes()
                         ->mutable_geometry()
                         ->mutable_visible_bounding_box();
  nested_box->set_x(20);
  nested_box->set_y(30);
  nested_box->set_width(100);
  nested_box->set_height(80);

  auto* nested_frame_data = nested_placeholder->mutable_content_attributes()
                                ->mutable_iframe_data()
                                ->mutable_frame_data();
  nested_frame_data->set_url("https://nested.example/frame");
  auto* security_origin = nested_frame_data->mutable_security_origin();
  security_origin->set_opaque(false);
  security_origin->set_value("https://nested.example");

  grafter.RegisterPlaceholder(nested_remote_token, nested_placeholder);

  auto mapping_lookup = base::BindRepeating(
      [](autofill::RemoteFrameToken parent_remote,
         autofill::LocalFrameToken parent_local,
         autofill::RemoteFrameToken requested_remote)
          -> std::optional<autofill::LocalFrameToken> {
        if (requested_remote == parent_remote) {
          return parent_local;
        }
        return std::nullopt;
      },
      parent_remote_token, parent_local_token);

  auto placer = base::BindRepeating(
      [](FrameGrafter::FrameContent unregistered) { FAIL(); });

  auto unresolved_handler = base::BindRepeating(
      [](FrameGrafter* g, const autofill::RemoteFrameToken& token,
         optimization_guide::proto::ContentNode* unresolved) {
        g->RecordCrossSiteIframePlaceholder(*unresolved);
      },
      &grafter);

  grafter.ResolveUnregisteredContent(mapping_lookup, placer,
                                     unresolved_handler);

  apc.mutable_viewport_geometry()->set_width(390);
  apc.mutable_viewport_geometry()->set_height(844);

  TranslateIframeNodeGeometries(&apc);
  grafter.PopulateScreenshotInfo(&apc, /*all_frames=*/true);

  ASSERT_TRUE(apc.has_gemini_in_chrome_page_metadata());
  ASSERT_TRUE(apc.gemini_in_chrome_page_metadata().has_screenshot_info());
  const auto& screenshot_info =
      apc.gemini_in_chrome_page_metadata().screenshot_info();
  // The grafted parent iframe is listed first (DFS order), without url/origin
  // because its declared content has no frame data.
  ASSERT_EQ(screenshot_info.iframe_info_size(), 2);
  const auto& parent_info = screenshot_info.iframe_info(0);
  EXPECT_FALSE(parent_info.has_url());
  EXPECT_FALSE(parent_info.has_security_origin());
  EXPECT_EQ(parent_info.bounding_box().x(), 50);
  EXPECT_EQ(parent_info.bounding_box().y(), 100);

  const auto& info = screenshot_info.iframe_info(1);
  EXPECT_EQ(info.url(), "https://nested.example/frame");
  EXPECT_FALSE(info.security_origin().opaque());
  EXPECT_EQ(info.security_origin().value(), "https://nested.example");
  // Expected coordinates: 50 + 20 = 70, 100 + 30 = 130.
  EXPECT_EQ(info.bounding_box().x(), 70);
  EXPECT_EQ(info.bounding_box().y(), 130);
  EXPECT_EQ(info.bounding_box().width(), 100);
  EXPECT_EQ(info.bounding_box().height(), 80);
  EXPECT_TRUE(info.bounding_box().is_screenshot_relative());
}
