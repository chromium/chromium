// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/headless_web_contents_manager.h"

#include <memory>

#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/actor/chrome_actor_surface_registry_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

base::PassKey<ChromeActorSurfaceRegistryDelegate> DelegatePassKey() {
  return ChromeActorSurfaceRegistryDelegate::GetPassKeyForTesting();
}

// Sets up a TestingProfile and test renderer environment so the manager can
// create WebContents in unit tests.
class HeadlessWebContentsManagerTest : public testing::Test {
 public:
  void SetUp() override {
    manager_ = std::make_unique<HeadlessWebContentsManager>(&profile_);
  }

  void TearDown() override { manager_.reset(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<HeadlessWebContentsManager> manager_;
};

// Android sizes a headless page through its view tree, not
// `WebContents::Resize()`, so this only holds on desktop.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(HeadlessWebContentsManagerTest, CreateSizesToViewport) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());

  EXPECT_EQ(contents->GetContainerBounds().size(),
            HeadlessWebContentsManager::kViewportSize);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(HeadlessWebContentsManagerTest, CreateStartsHidden) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());

  EXPECT_EQ(contents->GetVisibility(), content::Visibility::HIDDEN);
}

TEST_F(HeadlessWebContentsManagerTest, AdoptContentsHidesVisibleContents) {
  std::unique_ptr<content::WebContents> external = content::WebContents::Create(
      content::WebContents::CreateParams(&profile_));
  content::WebContents* raw = external.get();
  ASSERT_EQ(raw->GetVisibility(), content::Visibility::VISIBLE);

  manager_->AdoptContents(std::move(external));

  EXPECT_EQ(raw->GetVisibility(), content::Visibility::HIDDEN);
}

TEST_F(HeadlessWebContentsManagerTest, DestroyDestroysContents) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());
  content::WebContentsDestroyedWatcher watcher(contents);

  manager_->Destroy(contents, DelegatePassKey());

  EXPECT_TRUE(watcher.IsDestroyed());
  EXPECT_FALSE(manager_->Contains(contents));
}

// The page can't close itself: window.close() reaches the manager through
// CloseContents(), which leaves the page alive.
TEST_F(HeadlessWebContentsManagerTest, PageInitiatedCloseKeepsContents) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());
  content::WebContentsDestroyedWatcher watcher(contents);

  contents->Close();

  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_TRUE(manager_->Contains(contents));

  // Destroy it explicitly before teardown.
  manager_->Destroy(contents, DelegatePassKey());
  EXPECT_TRUE(watcher.IsDestroyed());
}

// TakeContents() hands the page over intact: no destruction, and the manager
// no longer owns or delegates for it.
TEST_F(HeadlessWebContentsManagerTest,
       TakeContentsTransfersOwnershipWithoutDestroying) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());
  content::WebContentsDestroyedWatcher watcher(contents);

  std::unique_ptr<content::WebContents> owned =
      manager_->TakeContents(contents);

  EXPECT_EQ(owned.get(), contents);
  EXPECT_EQ(owned->GetDelegate(), nullptr);
  // Destroying the manager leaves the released page alone.
  manager_.reset();
  EXPECT_FALSE(watcher.IsDestroyed());

  owned.reset();
  EXPECT_TRUE(watcher.IsDestroyed());
}

// AdoptContents() makes the manager own and delegate for a page it didn't
// create; the page is then destroyed like any other headless page.
TEST_F(HeadlessWebContentsManagerTest, AdoptContentsTakesOwnership) {
  std::unique_ptr<content::WebContents> owned = content::WebContents::Create(
      content::WebContents::CreateParams(&profile_));
  content::WebContents* contents = owned.get();
  content::WebContentsDestroyedWatcher watcher(contents);

  manager_->AdoptContents(std::move(owned));

  EXPECT_EQ(contents->GetDelegate(), manager_.get());
  EXPECT_FALSE(watcher.IsDestroyed());

  manager_->Destroy(contents, DelegatePassKey());
  EXPECT_TRUE(watcher.IsDestroyed());
}

// TakeContents() and AdoptContents() round-trip the same page intact.
TEST_F(HeadlessWebContentsManagerTest, TakeThenAdoptKeepsPage) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());
  content::WebContentsDestroyedWatcher watcher(contents);

  manager_->AdoptContents(manager_->TakeContents(contents));

  EXPECT_FALSE(watcher.IsDestroyed());
  EXPECT_EQ(contents->GetDelegate(), manager_.get());
  // Still owned: destroying the manager destroys the page.
  manager_.reset();
  EXPECT_TRUE(watcher.IsDestroyed());
}

// Contains() follows the page through Create(), TakeContents(),
// AdoptContents() and Destroy().
TEST_F(HeadlessWebContentsManagerTest, ContainsTracksOwnership) {
  content::WebContents* contents = manager_->Create(DelegatePassKey());
  EXPECT_TRUE(manager_->Contains(contents));

  std::unique_ptr<content::WebContents> owned =
      manager_->TakeContents(contents);
  EXPECT_FALSE(manager_->Contains(contents));

  manager_->AdoptContents(std::move(owned));
  EXPECT_TRUE(manager_->Contains(contents));

  manager_->Destroy(contents, DelegatePassKey());
  EXPECT_FALSE(manager_->Contains(contents));
}

TEST_F(HeadlessWebContentsManagerTest, ManagerDestructionDestroysEach) {
  content::WebContents* first = manager_->Create(DelegatePassKey());
  content::WebContents* second = manager_->Create(DelegatePassKey());
  content::WebContentsDestroyedWatcher first_watcher(first);
  content::WebContentsDestroyedWatcher second_watcher(second);

  manager_.reset();

  EXPECT_TRUE(first_watcher.IsDestroyed());
  EXPECT_TRUE(second_watcher.IsDestroyed());
}

}  // namespace
}  // namespace actor
