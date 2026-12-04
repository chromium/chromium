// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frame_tree_details.h"

#import <memory>
#import <string>

#import "ios/web/test/fakes/fake_web_frame_impl.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace web {

class WebFrameTreeDetailsTest : public PlatformTest {
 protected:
  std::unique_ptr<FakeWebFrameImpl> CreateFrame(const std::string& frame_id,
                                                bool is_main_frame) {
    auto frame = std::make_unique<FakeWebFrameImpl>(
        frame_id, is_main_frame,
        url::Origin::Create(GURL("https://example.com/")));
    frame->SetFrameTreeDetails(
        std::make_unique<WebFrameTreeDetails>(frame.get()));
    return frame;
  }
};

// Tests that initial properties of WebFrameTreeDetails are set correctly.
TEST_F(WebFrameTreeDetailsTest, InitialProperties) {
  auto frame = CreateFrame("frame_id", /*is_main_frame=*/true);
  WebFrameTreeDetails* tree = frame->GetFrameTreeDetails();
  ASSERT_TRUE(tree);

  EXPECT_EQ(frame.get(), tree->GetFrame());
  EXPECT_EQ(nullptr, tree->GetParent());
  EXPECT_TRUE(tree->GetChildren().empty());
  EXPECT_EQ(nullptr, tree->GetChildFrameWithId("child_id"));
}

// Tests adding a child frame tree node and that duplicate additions are
// idempotent.
TEST_F(WebFrameTreeDetailsTest, AddChildFrame) {
  auto parent_frame = CreateFrame("parent_id", /*is_main_frame=*/true);
  auto child_frame = CreateFrame("child_id", /*is_main_frame=*/false);
  WebFrameTreeDetails* parent_tree = parent_frame->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree = child_frame->GetFrameTreeDetails();
  ASSERT_TRUE(parent_tree);
  ASSERT_TRUE(child_tree);

  parent_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");

  EXPECT_EQ(parent_tree, child_tree->GetParent());
  EXPECT_EQ(1u, parent_tree->GetChildren().size());
  EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithId("child_id"));

  // Adding the same child again should be a no-op.
  parent_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");
  EXPECT_EQ(1u, parent_tree->GetChildren().size());
  EXPECT_EQ(parent_tree, child_tree->GetParent());
}

// Tests that destroying a child frame removes it from the parent.
TEST_F(WebFrameTreeDetailsTest, ChildDestructionUpdatesParent) {
  auto parent = CreateFrame("parent", /*is_main_frame=*/true);
  WebFrameTreeDetails* parent_tree = parent->GetFrameTreeDetails();
  ASSERT_TRUE(parent_tree);

  {
    auto child = CreateFrame("child", /*is_main_frame=*/false);
    WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
    ASSERT_TRUE(child_tree);
    parent_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");
    EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithId("child"));
  }

  EXPECT_EQ(nullptr, parent_tree->GetChildFrameWithId("child"));
  EXPECT_TRUE(parent_tree->GetChildren().empty());
}

// Tests that destroying a parent frame clears the child's parent pointer.
TEST_F(WebFrameTreeDetailsTest, ParentDestructionUpdatesChild) {
  auto child = CreateFrame("child", /*is_main_frame=*/false);
  WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
  ASSERT_TRUE(child_tree);

  {
    auto parent = CreateFrame("parent", /*is_main_frame=*/true);
    WebFrameTreeDetails* parent_tree = parent->GetFrameTreeDetails();
    ASSERT_TRUE(parent_tree);
    parent_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");
    EXPECT_EQ(parent_tree, child_tree->GetParent());
  }

  EXPECT_EQ(nullptr, child_tree->GetParent());
}

// Tests building a multi-level frame hierarchy.
TEST_F(WebFrameTreeDetailsTest, MultiLevelHierarchy) {
  auto root = CreateFrame("root", /*is_main_frame=*/true);
  auto child = CreateFrame("child", /*is_main_frame=*/false);
  auto grandchild = CreateFrame("grandchild", /*is_main_frame=*/false);

  WebFrameTreeDetails* root_tree = root->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
  WebFrameTreeDetails* grandchild_tree = grandchild->GetFrameTreeDetails();

  root_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");
  child_tree->AddChildFrame(grandchild_tree, /*parent_child_token=*/"");

  EXPECT_EQ(nullptr, root_tree->GetParent());
  EXPECT_EQ(root_tree, child_tree->GetParent());
  EXPECT_EQ(child_tree, grandchild_tree->GetParent());

  EXPECT_EQ(child_tree, root_tree->GetChildFrameWithId("child"));
  EXPECT_EQ(grandchild_tree, child_tree->GetChildFrameWithId("grandchild"));
  EXPECT_EQ(nullptr, root_tree->GetChildFrameWithId("grandchild"));
}

// Tests that GetChildFrameWithToken returns the child WebFrameTreeDetails
// associated with the token and clears it when the child is destroyed.
TEST_F(WebFrameTreeDetailsTest, GetChildFrameWithToken) {
  auto parent = CreateFrame("parent", /*is_main_frame=*/true);
  WebFrameTreeDetails* parent_tree = parent->GetFrameTreeDetails();
  ASSERT_TRUE(parent_tree);

  static constexpr char kToken[] = "token_123";
  {
    auto child = CreateFrame("child", /*is_main_frame=*/false);
    WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
    ASSERT_TRUE(child_tree);
    parent_tree->AddChildFrame(child_tree, kToken);

    WebFrameTreeDetails* retrieved_tree =
        parent_tree->GetChildFrameWithToken(kToken);
    ASSERT_EQ(child_tree, retrieved_tree);
    EXPECT_EQ(child.get(), retrieved_tree->GetFrame());
    EXPECT_EQ(nullptr, parent_tree->GetChildFrameWithToken("unknown_token"));
  }

  // Child frame was destroyed.
  EXPECT_EQ(nullptr, parent_tree->GetChildFrameWithToken(kToken));
}

// Tests that adding a node as its own child is ignored.
TEST_F(WebFrameTreeDetailsTest, SelfParentingIgnored) {
  auto frame = CreateFrame("frame_id", /*is_main_frame=*/true);
  WebFrameTreeDetails* tree = frame->GetFrameTreeDetails();
  ASSERT_TRUE(tree);

  tree->AddChildFrame(tree, "self_token");

  EXPECT_EQ(nullptr, tree->GetParent());
  EXPECT_TRUE(tree->GetChildren().empty());
  EXPECT_EQ(nullptr, tree->GetChildFrameWithToken("self_token"));
}

// Tests that GetChildFrameWithId is case-insensitive.
TEST_F(WebFrameTreeDetailsTest, CaseInsensitiveSubFrameLookup) {
  auto parent = CreateFrame("parent", /*is_main_frame=*/true);
  auto child = CreateFrame("abCD1234", /*is_main_frame=*/false);
  WebFrameTreeDetails* parent_tree = parent->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
  ASSERT_TRUE(parent_tree);
  ASSERT_TRUE(child_tree);

  parent_tree->AddChildFrame(child_tree, /*parent_child_token=*/"");

  EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithId("abcd1234"));
  EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithId("ABCD1234"));
}

// Tests that updating a child's token removes the old token mapping.
TEST_F(WebFrameTreeDetailsTest, AddChildFrameReplacesOldToken) {
  auto parent = CreateFrame("parent", /*is_main_frame=*/true);
  auto child = CreateFrame("child", /*is_main_frame=*/false);
  WebFrameTreeDetails* parent_tree = parent->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
  ASSERT_TRUE(parent_tree);
  ASSERT_TRUE(child_tree);

  parent_tree->AddChildFrame(child_tree, "old_token");
  EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithToken("old_token"));

  parent_tree->AddChildFrame(child_tree, "new_token");
  EXPECT_EQ(nullptr, parent_tree->GetChildFrameWithToken("old_token"));
  EXPECT_EQ(child_tree, parent_tree->GetChildFrameWithToken("new_token"));
}

// Tests that adding an ancestor as a child (multi-hop cycle) is ignored.
TEST_F(WebFrameTreeDetailsTest, MultiHopCycleIgnored) {
  auto root = CreateFrame("root", /*is_main_frame=*/true);
  auto child = CreateFrame("child", /*is_main_frame=*/false);
  WebFrameTreeDetails* root_tree = root->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree = child->GetFrameTreeDetails();
  ASSERT_TRUE(root_tree);
  ASSERT_TRUE(child_tree);

  root_tree->AddChildFrame(child_tree, "root_to_child");
  child_tree->AddChildFrame(root_tree, "cycle_token");

  EXPECT_EQ(nullptr, root_tree->GetParent());
  EXPECT_EQ(root_tree, child_tree->GetParent());
  EXPECT_TRUE(child_tree->GetChildren().empty());
  EXPECT_EQ(nullptr, child_tree->GetChildFrameWithToken("cycle_token"));
}

}  // namespace web
