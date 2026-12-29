// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/chrome_actor_surface_registry_delegate.h"

#include <memory>

#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/password_manager/content/browser/content_password_manager_driver_factory.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using ::testing::Return;

class ChromeActorSurfaceRegistryDelegateTest : public testing::Test {
 public:
  void SetUp() override {
    headless_manager_ = std::make_unique<HeadlessWebContentsManager>(&profile_);
    delegate_ = std::make_unique<ChromeActorSurfaceRegistryDelegate>(
        *headless_manager_);
  }

  void TearDown() override {
    delegate_.reset();
    headless_manager_.reset();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<HeadlessWebContentsManager> headless_manager_;
  std::unique_ptr<ChromeActorSurfaceRegistryDelegate> delegate_;
};

TEST_F(ChromeActorSurfaceRegistryDelegateTest, IsTabInProfile) {
  std::unique_ptr<content::WebContents> contents =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  TestingProfile other_profile;
  std::unique_ptr<content::WebContents> other_contents =
      content::WebContentsTester::CreateTestWebContents(&other_profile,
                                                        nullptr);
  tabs::MockTabInterface tab;
  tabs::MockTabInterface other_tab;
  ON_CALL(tab, GetContents()).WillByDefault(Return(contents.get()));
  ON_CALL(other_tab, GetContents()).WillByDefault(Return(other_contents.get()));

  EXPECT_TRUE(delegate_->IsTabInProfile(tab));
  EXPECT_FALSE(delegate_->IsTabInProfile(other_tab));
}

TEST_F(ChromeActorSurfaceRegistryDelegateTest,
       CreateAndDestroyHeadlessWebContentsUseManager) {
  content::WebContents* contents = delegate_->CreateHeadlessWebContents();
  ASSERT_TRUE(contents);
  EXPECT_EQ(contents->GetDelegate(), headless_manager_.get());
  EXPECT_TRUE(headless_manager_->Contains(contents));

  content::WebContentsDestroyedWatcher watcher(contents);
  delegate_->DestroyHeadlessWebContents(contents);
  EXPECT_TRUE(watcher.IsDestroyed());
}

// Actor tools such as ChangePasswordTool, AttemptLoginTool and
// AttemptFormFillingTool need the autofill and password manager clients. A tab
// gets them from TabFeatures; a headless page gets them from the delegate.
TEST_F(ChromeActorSurfaceRegistryDelegateTest,
       CreateHeadlessWebContentsAttachesToolHelpers) {
  content::WebContents* contents = delegate_->CreateHeadlessWebContents();
  ASSERT_TRUE(contents);

  EXPECT_TRUE(autofill::ContentAutofillClient::FromWebContents(contents));
  EXPECT_TRUE(ChromePasswordManagerClient::FromWebContents(contents));
  EXPECT_TRUE(
      password_manager::ContentPasswordManagerDriverFactory::FromWebContents(
          contents));

  delegate_->DestroyHeadlessWebContents(contents);
}

// A headless page can't close itself: its surface and WebContents stay until
// ActorSurfaceRegistry::DestroyHeadlessActorSurface().
TEST_F(ChromeActorSurfaceRegistryDelegateTest,
       HeadlessPageClosingItselfKeepsSurface) {
  ActorSurfaceRegistry registry(
      std::make_unique<ChromeActorSurfaceRegistryDelegate>(*headless_manager_));
  ActorSurface* surface = registry.CreateHeadlessActorSurface(
      ActorKeyedService::GetPassKeyForTesting());
  const ActorSurfaceHandle actor_surface_handle = surface->GetHandle();
  content::WebContents* contents = surface->GetWebContents();
  content::WebContentsDestroyedWatcher watcher(contents);

  // The page closing itself, e.g. through window.close().
  contents->Close();

  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_EQ(registry.Get(actor_surface_handle), surface);
  EXPECT_EQ(surface->GetWebContents(), contents);

  registry.DestroyHeadlessActorSurface(
      actor_surface_handle, ActorKeyedService::GetPassKeyForTesting());
  EXPECT_TRUE(watcher.IsDestroyed());
}

}  // namespace
}  // namespace actor
