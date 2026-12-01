// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab_group_sync/tab_group_sync_utils.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/saved_tab_groups/public/features.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/restore_type.h"
#include "content/public/test/mock_navigation_handle.h"
#include "net/http/http_request_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"

using testing::Return;

namespace tab_groups {
namespace {

class TestNavigationHandle : public content::MockNavigationHandle {
 public:
  TestNavigationHandle() = default;
  explicit TestNavigationHandle(content::WebContents* web_contents)
      : content::MockNavigationHandle(web_contents) {}

  content::RestoreType GetRestoreType() const override { return restore_type_; }
  bool IsHistory() const override { return is_history_; }

  void set_restore_type(content::RestoreType restore_type) {
    restore_type_ = restore_type;
  }
  void set_is_history(bool is_history) { is_history_ = is_history; }

 private:
  content::RestoreType restore_type_ = content::RestoreType::kNotRestored;
  bool is_history_ = false;
};

class TabGroupSyncUtilsTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    navigation_handle_ = std::make_unique<TestNavigationHandle>(web_contents());
    ON_CALL(*navigation_handle_, GetRequestMethod())
        .WillByDefault(Return(net::HttpRequestHeaders::kGetMethod));
    ON_CALL(*navigation_handle_, HasUserGesture()).WillByDefault(Return(true));
  }

  std::unique_ptr<TestNavigationHandle> navigation_handle_;
};

TEST_F(TabGroupSyncUtilsTest, FragmentChangeIsNotSaveable) {
  navigation_handle_->set_url(GURL("http://www.foo.com#1"));
  navigation_handle_->set_has_committed(true);
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  navigation_handle_->set_is_same_document(true);
  navigation_handle_->set_previous_primary_main_frame_url(
      GURL("http://www.foo.com#2"));
  EXPECT_CALL(*navigation_handle_, ShouldUpdateHistory())
      .WillOnce(Return(true));
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));
}

TEST_F(TabGroupSyncUtilsTest, RestoreNavigationIsNotSaveable) {
  navigation_handle_->set_url(GURL("http://www.foo.com"));
  navigation_handle_->set_has_committed(true);
  navigation_handle_->set_is_renderer_initiated(false);
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  ON_CALL(*navigation_handle_, ShouldUpdateHistory())
      .WillByDefault(Return(true));
  ASSERT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_restore_type(content::RestoreType::kRestored);
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  // Back/forward onto a restored entry remains saveable despite sticky
  // restore/reload entry metadata, unless it redirects.
  navigation_handle_->set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_RELOAD | ui::PAGE_TRANSITION_FORWARD_BACK));
  ON_CALL(*navigation_handle_, GetNavigationEntryOffset())
      .WillByDefault(Return(-1));
  EXPECT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_redirect_chain(
      {GURL("http://www.foo.com"), GURL("http://www.bar.com")});
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));
}

TEST_F(TabGroupSyncUtilsTest,
       NonPrimaryMainFrameAndRendererHistoryNotSaveable) {
  navigation_handle_->set_url(GURL("http://www.foo.com"));
  navigation_handle_->set_has_committed(true);
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  ON_CALL(*navigation_handle_, ShouldUpdateHistory())
      .WillByDefault(Return(true));

  navigation_handle_->set_is_in_primary_main_frame(false);
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));
  navigation_handle_->set_is_in_primary_main_frame(true);

  navigation_handle_->set_is_renderer_initiated(true);
  ASSERT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_is_history(true);
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_is_history(false);
  navigation_handle_->set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FORWARD_BACK));
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));
}

TEST_F(TabGroupSyncUtilsTest, ReloadNavigationIsNotSaveable) {
  navigation_handle_->set_url(GURL("http://www.foo.com"));
  navigation_handle_->set_has_committed(true);
  navigation_handle_->set_is_renderer_initiated(false);
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  ON_CALL(*navigation_handle_, ShouldUpdateHistory())
      .WillByDefault(Return(true));
  ASSERT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  ON_CALL(*navigation_handle_, GetNavigationEntryOffset())
      .WillByDefault(Return(0));
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_RELOAD);
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  // A new-entry navigation with PAGE_TRANSITION_RELOAD (offset != 0) and a
  // back/forward navigation to a previously reloaded entry remain saveable.
  ON_CALL(*navigation_handle_, GetNavigationEntryOffset())
      .WillByDefault(Return(1));
  EXPECT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_RELOAD | ui::PAGE_TRANSITION_FORWARD_BACK));
  ON_CALL(*navigation_handle_, GetNavigationEntryOffset())
      .WillByDefault(Return(-1));
  EXPECT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));

  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  navigation_handle_->set_reload_type(content::ReloadType::NORMAL);
  EXPECT_FALSE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, navigation_handle_.get()));
}

TEST(TabGroupSyncUtilsKillswitchTest, RestoreAndReloadSaveableWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSkipSavingRestoreAndReloadNavigations);

  TestNavigationHandle navigation_handle;
  ON_CALL(navigation_handle, GetRequestMethod())
      .WillByDefault(Return(net::HttpRequestHeaders::kGetMethod));
  ON_CALL(navigation_handle, HasUserGesture()).WillByDefault(Return(true));
  navigation_handle.set_url(GURL("http://www.foo.com"));
  navigation_handle.set_has_committed(true);
  ON_CALL(navigation_handle, ShouldUpdateHistory()).WillByDefault(Return(true));
  ON_CALL(navigation_handle, GetNavigationEntryOffset())
      .WillByDefault(Return(0));

  navigation_handle.set_restore_type(content::RestoreType::kRestored);
  navigation_handle.set_page_transition(ui::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, &navigation_handle));

  navigation_handle.set_restore_type(content::RestoreType::kNotRestored);
  navigation_handle.set_reload_type(content::ReloadType::NORMAL);
  EXPECT_TRUE(TabGroupSyncUtils::IsSaveableNavigation(
      /*is_extension_navigation_allowed=*/true, &navigation_handle));
}

class TabGroupSyncUtilsResponseCodeTest
    : public TabGroupSyncUtilsTest,
      public testing::WithParamInterface<bool> {};

TEST_P(TabGroupSyncUtilsResponseCodeTest, IsSaveableNavigation404) {
  navigation_handle_->set_url(GURL("http://www.foo.com/custom404"));
  navigation_handle_->set_has_committed(true);
  navigation_handle_->set_page_transition(ui::PAGE_TRANSITION_LINK);
  std::string raw_response_headers = "HTTP/1.1 404 Not Found\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  navigation_handle_->set_response_headers(response_headers);

  bool are_404_navigations_included_in_history = GetParam();
  EXPECT_CALL(*navigation_handle_, ShouldUpdateHistory())
      .WillOnce(Return(are_404_navigations_included_in_history));
  EXPECT_EQ(
      TabGroupSyncUtils::IsSaveableNavigation(
          /*is_extension_navigation_allowed=*/true, navigation_handle_.get()),
      are_404_navigations_included_in_history);
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabGroupSyncUtilsResponseCodeTest,
                         ::testing::Bool());

}  // namespace
}  // namespace tab_groups
