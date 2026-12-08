// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/permission_prompt_observer.h"

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "components/permissions/embedded_permission_prompt_flow_model.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

namespace permissions {
namespace {

class MockObserver : public PermissionPromptObserver::Observer {
 public:
  MOCK_METHOD(void,
              OnPermissionPromptChanged,
              (bool is_showing, const gfx::Size& prompt_size),
              (override));
};

class PermissionPromptObserverTest : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    PermissionPromptObserver::CreateForWebContents(web_contents());
    observer_ = PermissionPromptObserver::FromWebContents(web_contents());
    observer_->AddObserver(&mock_observer_);
  }

  void TearDown() override {
    if (observer_) {
      observer_->RemoveObserver(&mock_observer_);
      observer_ = nullptr;
    }
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  raw_ptr<PermissionPromptObserver> observer_ = nullptr;
  testing::StrictMock<MockObserver> mock_observer_;
};

TEST_F(PermissionPromptObserverTest, DirectPromptNotifiesOnShowResizeAndHide) {
  EXPECT_FALSE(observer_->is_showing());
  EXPECT_EQ(gfx::Size(), observer_->prompt_size());

  EXPECT_CALL(mock_observer_,
              OnPermissionPromptChanged(true, gfx::Size(100, 200)));
  observer_->NotifyPermissionPromptChanged(true, gfx::Size(100, 200));
  EXPECT_TRUE(observer_->is_showing());
  EXPECT_EQ(gfx::Size(100, 200), observer_->prompt_size());

  // Duplicate notification with identical state/size is deduplicated.
  observer_->NotifyPermissionPromptChanged(true, gfx::Size(100, 200));

  EXPECT_CALL(mock_observer_,
              OnPermissionPromptChanged(true, gfx::Size(120, 220)));
  observer_->NotifyPermissionPromptChanged(true, gfx::Size(120, 220));
  EXPECT_EQ(gfx::Size(120, 220), observer_->prompt_size());

  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(false, gfx::Size()));
  observer_->NotifyPermissionPromptChanged(false, gfx::Size());
  EXPECT_FALSE(observer_->is_showing());
  EXPECT_EQ(gfx::Size(), observer_->prompt_size());
}

TEST_F(PermissionPromptObserverTest,
       PromptShowingScopesCombineWithoutDuplicate) {
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(true, gfx::Size()));
  base::ScopedClosureRunner scope1 = observer_->CreatePromptShowingScope();
  EXPECT_TRUE(observer_->is_showing());

  // Acquiring a second scope while already showing emits no duplicate event.
  base::ScopedClosureRunner scope2 = observer_->CreatePromptShowingScope();
  EXPECT_TRUE(observer_->is_showing());

  // Ending the first scope keeps `is_showing` true while `scope2` is active.
  scope1.RunAndReset();
  EXPECT_TRUE(observer_->is_showing());

  // Ending the last scope notifies `false`.
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(false, gfx::Size()));
  scope2.RunAndReset();
  EXPECT_FALSE(observer_->is_showing());
}

TEST_F(PermissionPromptObserverTest,
       CombinesOverlappingDirectAndPromptShowingScopes) {
  EXPECT_CALL(mock_observer_,
              OnPermissionPromptChanged(true, gfx::Size(80, 90)));
  observer_->NotifyPermissionPromptChanged(true, gfx::Size(80, 90));

  base::ScopedClosureRunner scope = observer_->CreatePromptShowingScope();
  EXPECT_TRUE(observer_->is_showing());
  EXPECT_EQ(gfx::Size(80, 90), observer_->prompt_size());

  // Hiding the direct prompt clears the size but keeps `is_showing` true.
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(true, gfx::Size()));
  observer_->NotifyPermissionPromptChanged(false, gfx::Size());
  EXPECT_TRUE(observer_->is_showing());
  EXPECT_EQ(gfx::Size(), observer_->prompt_size());

  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(false, gfx::Size()));
  scope.RunAndReset();
  EXPECT_FALSE(observer_->is_showing());
}

TEST_F(PermissionPromptObserverTest,
       PromptShowingScopeOutlivingWebContentsIsSafe) {
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(true, gfx::Size()));
  base::ScopedClosureRunner scope = observer_->CreatePromptShowingScope();

  observer_->RemoveObserver(&mock_observer_);
  observer_ = nullptr;
  DeleteContents();

  // Running the scope after the WebContents/observer is destroyed must be a
  // safe no-op.
  scope.RunAndReset();
}

TEST_F(PermissionPromptObserverTest,
       EmbeddedPermissionPromptFlowModelScopeIsIdempotentAndReleasedOnDestroy) {
  auto flow_model = std::make_unique<EmbeddedPermissionPromptFlowModel>(
      web_contents(), /*delegate=*/nullptr);

  // First screen acquires the scope and notifies `true` once.
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(true, gfx::Size()))
      .Times(1);
  flow_model->EnsurePromptShowingScope();
  EXPECT_TRUE(observer_->is_showing());

  // Subsequent calls across multi-screen transitions are idempotent.
  flow_model->EnsurePromptShowingScope();
  EXPECT_TRUE(observer_->is_showing());

  // Destroying the flow model releases the scope and notifies `false`.
  EXPECT_CALL(mock_observer_, OnPermissionPromptChanged(false, gfx::Size()))
      .Times(1);
  flow_model.reset();
  EXPECT_FALSE(observer_->is_showing());
}

}  // namespace
}  // namespace permissions
