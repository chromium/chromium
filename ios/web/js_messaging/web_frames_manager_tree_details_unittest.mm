// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frames_manager_tree_details.h"

#import <memory>
#import <string>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "ios/web/common/features.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/js_messaging/web_frame_tree_details.h"
#import "ios/web/js_messaging/web_frames_manager_impl.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/test/fakes/fake_web_frame_impl.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace web {

class WebFramesManagerTreeDetailsTest : public PlatformTest {
 protected:
  WebFramesManagerTreeDetailsTest() {
    scoped_feature_list_.InitAndEnableFeature(web::features::kWebFrameTree);
    manager_ =
        std::make_unique<WebFramesManagerImpl>(ContentWorld::kIsolatedWorld);
  }

  WebFramesManagerImpl& manager() { return *manager_; }

  std::unique_ptr<FakeWebFrameImpl> CreateFrame(const std::string& frame_id,
                                                bool is_main_frame) {
    auto frame = std::make_unique<FakeWebFrameImpl>(
        frame_id, is_main_frame,
        url::Origin::Create(GURL("https://example.test")));
    frame->SetFrameTreeDetails(
        std::make_unique<WebFrameTreeDetails>(frame.get()));
    return frame;
  }

  WebFrameTreeDetails* GetTreeDetails(WebFrame* frame) {
    return frame->GetWebFrameInternal()->GetFrameTreeDetails();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<WebFramesManagerImpl> manager_;
};

// Tests registering a child token first, then the parent token.
TEST_F(WebFramesManagerTreeDetailsTest, RegisterChildFrameChildFirst) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();

  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));
  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);

  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId);
  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());

  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);

  WebFrameTreeDetails* main_tree = GetTreeDetails(main_ptr);
  WebFrameTreeDetails* child_tree = GetTreeDetails(child_ptr);
  ASSERT_TRUE(main_tree);
  ASSERT_TRUE(child_tree);
  EXPECT_EQ(main_tree, child_tree->GetParent());
  EXPECT_EQ(1ul, main_tree->GetChildren().size());
  EXPECT_EQ(child_tree, main_tree->GetChildFrameWithId(kChildFakeFrameId));
  EXPECT_EQ(child_tree, main_tree->GetChildFrameWithToken("token_123"));
}

// Tests registering a parent token first, then the child token.
TEST_F(WebFramesManagerTreeDetailsTest, RegisterChildFrameParentFirst) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();

  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));
  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);

  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);
  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());

  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId);

  WebFrameTreeDetails* main_tree = GetTreeDetails(main_ptr);
  WebFrameTreeDetails* child_tree = GetTreeDetails(child_ptr);
  ASSERT_TRUE(main_tree);
  ASSERT_TRUE(child_tree);
  EXPECT_EQ(main_tree, child_tree->GetParent());
  EXPECT_EQ(1ul, main_tree->GetChildren().size());
  EXPECT_EQ(child_tree, main_tree->GetChildFrameWithId(kChildFakeFrameId));
  EXPECT_EQ(child_tree, main_tree->GetChildFrameWithToken("token_123"));
}

// Tests that frames are linked when both parent and child tokens arrive before
// the parent WebFrame is added to the manager.
TEST_F(WebFramesManagerTreeDetailsTest,
       ParentFrameAddedAfterBothTokensRegistered) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();

  manager().AddFrame(std::move(child_frame));
  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);

  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId);
  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);
  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());

  manager().AddFrame(std::move(main_frame));

  WebFrameTreeDetails* main_tree = GetTreeDetails(main_ptr);
  WebFrameTreeDetails* child_tree = GetTreeDetails(child_ptr);
  ASSERT_TRUE(main_tree);
  ASSERT_TRUE(child_tree);
  EXPECT_EQ(main_tree, child_tree->GetParent());
  EXPECT_EQ(child_tree, main_tree->GetChildFrameWithToken("token_123"));
}

// Tests that WebFrameBecameAvailable observers see the parent link when tokens
// are registered before AddFrame is called.
TEST_F(WebFramesManagerTreeDetailsTest,
       ObserverSeesParentWhenTokensRegisteredBeforeAddFrame) {
  class ParentCheckingObserver : public WebFramesManagerImpl::Observer {
   public:
    void WebFrameBecameAvailable(WebFramesManager* web_frames_manager,
                                 WebFrame* web_frame) override {
      if (!web_frame->IsMainFrame()) {
        WebFrameTreeDetails* tree =
            web_frame->GetWebFrameInternal()->GetFrameTreeDetails();
        observed_parent_ = tree ? tree->GetParent() : nullptr;
      }
    }

    WebFrameTreeDetails* observed_parent() const { return observed_parent_; }

   private:
    raw_ptr<WebFrameTreeDetails> observed_parent_ = nullptr;
  };

  ParentCheckingObserver observer;
  manager().AddObserver(&observer);

  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  manager().AddFrame(std::move(main_frame));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);
  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId);

  manager().AddFrame(CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false));

  EXPECT_EQ(GetTreeDetails(main_ptr), observer.observed_parent());
  manager().RemoveObserver(&observer);
}

// Tests that RemoveFrameWithId cleans up pending tokens for both added and
// unadded frames so later registrations do not link stale tokens.
TEST_F(WebFramesManagerTreeDetailsTest, RemoveFrameCleansPendingTokens) {
  manager().AddFrame(CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);
  tree_details->RegisterParentForParentChildToken("token_parent",
                                                  kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_child",
                                                 kChildFakeFrameId);

  manager().RemoveFrameWithId(kMainFakeFrameId);
  manager().RemoveFrameWithId(kChildFakeFrameId);

  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();
  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));

  tree_details->RegisterChildForParentChildToken("token_parent",
                                                 kChildFakeFrameId);
  tree_details->RegisterParentForParentChildToken("token_child",
                                                  kMainFakeFrameId);

  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());
  EXPECT_TRUE(GetTreeDetails(main_ptr)->GetChildren().empty());
}

// Tests that RemoveAllWebFrames clears pending tokens.
TEST_F(WebFramesManagerTreeDetailsTest, RemoveAllWebFramesClearsPendingTokens) {
  manager().AddFrame(CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);
  tree_details->RegisterParentForParentChildToken("token_parent",
                                                  kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_child",
                                                 kChildFakeFrameId);

  manager().RemoveAllWebFrames();

  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();
  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));

  tree_details->RegisterChildForParentChildToken("token_parent",
                                                 kChildFakeFrameId);
  tree_details->RegisterParentForParentChildToken("token_child",
                                                  kMainFakeFrameId);

  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());
  EXPECT_TRUE(GetTreeDetails(main_ptr)->GetChildren().empty());
}

// Tests that duplicate parent or child registrations for an already linked
// pair do not leave orphan pending tokens.
TEST_F(WebFramesManagerTreeDetailsTest, DuplicateRegistrationIgnoredAfterLink) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();
  auto child2_frame = CreateFrame(kChildFakeFrameId2, /*is_main_frame=*/false);
  WebFrame* child2_ptr = child2_frame.get();

  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));
  manager().AddFrame(std::move(child2_frame));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);
  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId);

  // Re-registering parent token must not store a new pending parent entry.
  tree_details->RegisterParentForParentChildToken("token_123",
                                                  kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_123",
                                                 kChildFakeFrameId2);
  EXPECT_EQ(nullptr, GetTreeDetails(child2_ptr)->GetParent());

  // Re-registering child token while already linked must not store a pending
  // child entry that could link after the original parent is removed.
  tree_details->RegisterChildForParentChildToken("token_456",
                                                 kChildFakeFrameId);
  manager().RemoveFrameWithId(kMainFakeFrameId);
  tree_details->RegisterParentForParentChildToken("token_456",
                                                  kChildFakeFrameId2);
  EXPECT_EQ(nullptr, GetTreeDetails(child_ptr)->GetParent());
}

// Tests that the main frame cannot be linked as a child of another frame.
TEST_F(WebFramesManagerTreeDetailsTest, MainFrameCannotBeLinkedAsChild) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto child_frame = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();

  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(child_frame));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);
  tree_details->RegisterParentForParentChildToken("bad_token",
                                                  kChildFakeFrameId);
  tree_details->RegisterChildForParentChildToken("bad_token", kMainFakeFrameId);

  EXPECT_EQ(nullptr, GetTreeDetails(main_ptr)->GetParent());
  EXPECT_TRUE(GetTreeDetails(child_ptr)->GetChildren().empty());
}

// Tests that attempting to reparent an already-linked child frame is ignored.
TEST_F(WebFramesManagerTreeDetailsTest, ReparentingIgnored) {
  auto main_frame = CreateFrame(kMainFakeFrameId, /*is_main_frame=*/true);
  WebFrame* main_ptr = main_frame.get();
  auto other_parent = CreateFrame(kChildFakeFrameId, /*is_main_frame=*/false);
  WebFrame* other_parent_ptr = other_parent.get();
  auto child_frame = CreateFrame(kChildFakeFrameId2, /*is_main_frame=*/false);
  WebFrame* child_ptr = child_frame.get();

  manager().AddFrame(std::move(main_frame));
  manager().AddFrame(std::move(other_parent));

  WebFramesManagerTreeDetails* tree_details = manager().GetFrameTreeDetails();
  ASSERT_TRUE(tree_details);

  // Queue two different parent tokens for `child_frame` before it is added.
  tree_details->RegisterChildForParentChildToken("token_a", kChildFakeFrameId2);
  tree_details->RegisterParentForParentChildToken("token_a", kMainFakeFrameId);
  tree_details->RegisterChildForParentChildToken("token_b", kChildFakeFrameId2);
  tree_details->RegisterParentForParentChildToken("token_b", kChildFakeFrameId);

  manager().AddFrame(std::move(child_frame));

  EXPECT_EQ(GetTreeDetails(main_ptr), GetTreeDetails(child_ptr)->GetParent());
  EXPECT_TRUE(GetTreeDetails(other_parent_ptr)->GetChildren().empty());
}

// Standalone fixture so `ScopedFeatureList` can be configured per test before
// constructing `WebFramesManagerImpl`.
class WebFramesManagerImplTreeDetailsTest : public PlatformTest {};

// Tests that `GetFrameTreeDetails()` is non-null only for `kIsolatedWorld`
// when `kWebFrameTree` is enabled.
TEST_F(WebFramesManagerImplTreeDetailsTest,
       ConstructorInitializesFrameTreeDetails) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(web::features::kWebFrameTree);

  WebFramesManagerImpl page_world_manager(ContentWorld::kPageContentWorld);
  EXPECT_EQ(nullptr, page_world_manager.GetFrameTreeDetails());

  WebFramesManagerImpl isolated_world_manager(ContentWorld::kIsolatedWorld);
  EXPECT_NE(nullptr, isolated_world_manager.GetFrameTreeDetails());
}

// Tests that `GetFrameTreeDetails()` is null when `kWebFrameTree` is disabled.
TEST_F(WebFramesManagerImplTreeDetailsTest,
       FrameTreeDetailsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(web::features::kWebFrameTree);

  WebFramesManagerImpl isolated_world_manager(ContentWorld::kIsolatedWorld);
  EXPECT_EQ(nullptr, isolated_world_manager.GetFrameTreeDetails());
}

}  // namespace web
