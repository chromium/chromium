// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_sharing_manager_impl.h"

#include <memory>

#include "base/test/test_future.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace glic {
namespace {

class GlicSharingManagerImplTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
};

TEST_F(GlicSharingManagerImplTest,
       GetContextForActorFromTab_NullWebContentsReturnsTabNotFound) {
  GlicSharingManagerImpl sharing_manager(
      nullptr, static_cast<GlicFocusedBrowserManager*>(nullptr), nullptr,
      &profile_);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(&profile_));
  ON_CALL(mock_tab, GetContents).WillByDefault(testing::Return(nullptr));

  base::test::TestFuture<GlicGetContextResult> future;
  sharing_manager.GetContextForActorFromTab(
      mock_tab.GetHandle(), mojom::TabContextOptions(), future.GetCallback());

  const GlicGetContextResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kTabNotFound);
  EXPECT_EQ(result.error().message, "tab web contents not found");
}

TEST_F(
    GlicSharingManagerImplTest,
    GetContextForActorFromTab_MissingGlicServiceReturnsPageContextNotEligible) {
  GlicSharingManagerImpl sharing_manager(
      nullptr, static_cast<GlicFocusedBrowserManager*>(nullptr), nullptr,
      &profile_);

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  const GURL url("https://example.com/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(wc.get(), url);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(&profile_));
  ON_CALL(mock_tab, GetContents).WillByDefault(testing::Return(wc.get()));
  ON_CALL(mock_tab, GetURL).WillByDefault(testing::Return(url));

  base::test::TestFuture<GlicGetContextResult> future;
  sharing_manager.GetContextForActorFromTab(
      mock_tab.GetHandle(), mojom::TabContextOptions(), future.GetCallback());

  const GlicGetContextResult& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            GlicGetContextFromTabError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message, "enterprise policy checker unavailable");
}

}  // namespace
}  // namespace glic
