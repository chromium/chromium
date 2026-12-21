// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/split_view_iph_controller.h"

#include <memory>
#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gtest_util.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/test/mock_feature_promo_controller.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/safe_castable.h"
#include "url/gurl.h"

namespace {

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()

  explicit TestBrowserElements(BrowserWindowInterface& browser)
      : BrowserElements(browser),
        context_(ui::ElementContext::CreateFakeContextForTesting(this)) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

}  // namespace

class SplitViewIphControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    test_tab_strip_model_delegate_.SetBrowserWindowInterface(
        &mock_browser_window_interface_);
    tab_strip_model_ = std::make_unique<TabStripModel>(
        &test_tab_strip_model_delegate_, profile());

    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(::testing::Return(profile()));
    ON_CALL(mock_browser_window_interface_, GetActiveTabInterface())
        .WillByDefault([this]() { return tab_strip_model_->GetActiveTab(); });
    ON_CALL(mock_browser_window_interface_, GetWindow())
        .WillByDefault(::testing::Return(nullptr));
    browser_elements_.emplace(mock_browser_window_interface_);
    user_education_.emplace(&mock_browser_window_interface_);
    ON_CALL(*user_education_, MaybeShowFeaturePromo(testing::_))
        .WillByDefault([](user_education::FeaturePromoParams params) {
          return user_education::FeaturePromoResult::Success();
        });
  }

  void TearDown() override {
    user_education_.reset();
    browser_elements_.reset();
    DeleteContents();
    tab_strip_model_.reset();
    test_tab_strip_model_delegate_.SetBrowserWindowInterface(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  ui::ElementContext element_context() {
    return browser_elements_->GetContext();
  }

  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  MockBrowserWindowInterface* browser_window_interface() {
    return &mock_browser_window_interface_;
  }

  std::unique_ptr<content::WebContents> CreateWebContents() {
    return content::WebContentsTester::CreateTestWebContents(profile(),
                                                             nullptr);
  }

  tabs::TabInterface* AddTab(TabStripModel* tab_strip_model = nullptr,
                             std::optional<GURL> url = std::nullopt) {
    std::unique_ptr<content::WebContents> contents_unique_ptr =
        CreateWebContents();
    content::WebContentsTester::For(contents_unique_ptr.get())
        ->NavigateAndCommit(url.has_value() ? url.value()
                                            : GURL("http://test_url"));
    content::WebContents* content_ptr = contents_unique_ptr.get();
    if (!tab_strip_model) {
      tab_strip_model = tab_strip_model_.get();
    }
    tab_strip_model->AppendWebContents(std::move(contents_unique_ptr), true);
    return tab_strip_model->GetTabForWebContents(content_ptr);
  }

  MockBrowserUserEducationInterface* user_education() {
    return static_cast<MockBrowserUserEducationInterface*>(
        BrowserUserEducationInterface::From(browser_window_interface()));
  }

  // Verifies that if any feature promos are shown, they are not for `feature`.
  // During tests we may show other feature promos such as for top/bottom
  // splits.
  void ExpectFeaturePromoNotShown(const base::Feature& feature) {
    EXPECT_CALL(*user_education(), MaybeShowFeaturePromo(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(
        *user_education(),
        MaybeShowFeaturePromo(testing::Truly([&feature](const auto& params) {
          return &params.feature.get() == &feature;
        })))
        .Times(0);
  }

 private:
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  TestTabStripModelDelegate test_tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  ui::UnownedUserDataHost user_data_host_;
  ui::UserDataFactory::ScopedOverride user_ed_override_;
  std::optional<TestBrowserElements> browser_elements_;
  std::optional<MockBrowserUserEducationInterface> user_education_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

TEST_F(SplitViewIphControllerTest, InitialStateEmpty) {
  SplitViewIphController iph_controller{browser_window_interface()};
  EXPECT_EQ(iph_controller.get_recent_tabs_size(), 0);
  EXPECT_EQ(iph_controller.get_tab_switch_count(), 0);
}

TEST_F(SplitViewIphControllerTest, RemoveAllTabs) {
  SplitViewIphController iphController{browser_window_interface()};

  AddTab(tab_strip_model(), GURL("test_tab_1"));
  AddTab(tab_strip_model(), GURL("test_tab_2"));

  EXPECT_EQ(iphController.get_recent_tabs_size(), 2);

  tab_strip_model()->CloseAllTabs();
  // All tabs are closed and removed from recent_tabs_.
  EXPECT_EQ(iphController.get_recent_tabs_size(), 0);
}

TEST_F(SplitViewIphControllerTest,
       ClosingActiveTabsDoesNotDuplicateOrLeaveDanglingTab) {
  SplitViewIphController iph_controller{browser_window_interface()};

  tabs::TabInterface* tab_1 = AddTab(tab_strip_model(), GURL("test_tab_1"));
  tabs::TabInterface* tab_2 = AddTab(tab_strip_model(), GURL("test_tab_2"));
  tabs::TabInterface* tab_3 = AddTab(tab_strip_model(), GURL("test_tab_3"));

  tab_strip_model()->SelectTabAt(1);  // Activate tab 2
  tab_strip_model()->SelectTabAt(
      0);  // Activate tab 1 -> recent_tabs_ is [tab 1, tab 2]

  EXPECT_EQ(iph_controller.get_recent_tabs_size(), 2);
  EXPECT_EQ(iph_controller.recent_tabs_for_testing()[0], tab_1);
  EXPECT_EQ(iph_controller.recent_tabs_for_testing()[1], tab_2);

  // Close active tab 1 (index 0) so tab 2 becomes active.
  // Tab 2 should not be duplicated in recent_tabs_.
  tab_strip_model()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(iph_controller.get_recent_tabs_size(), 1);
  EXPECT_EQ(iph_controller.recent_tabs_for_testing()[0], tab_2);

  // Close active tab 2 (now index 0) so tab 3 becomes active.
  // Tab 2 should be completely removed, leaving only tab 3.
  tab_strip_model()->CloseWebContentsAt(0, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(iph_controller.get_recent_tabs_size(), 1);
  EXPECT_EQ(iph_controller.recent_tabs_for_testing()[0], tab_3);
}

TEST_F(SplitViewIphControllerTest, ClosingTabDoesNotIncrementTabSwitchCount) {
  SplitViewIphController iph_controller{browser_window_interface()};

  AddTab(tab_strip_model(), GURL("test_tab_1"));
  AddTab(tab_strip_model(), GURL("test_tab_2"));

  EXPECT_EQ(iph_controller.get_tab_switch_count(), 0);

  // Close active tab 2 (index 1) so tab 1 becomes active.
  // Closing a tab should not increment tab_switch_count_.
  tab_strip_model()->CloseWebContentsAt(1, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(iph_controller.get_tab_switch_count(), 0);
}

TEST_F(SplitViewIphControllerTest, AddMoreThanTwoTabs) {
  SplitViewIphController iphController{browser_window_interface()};

  AddTab(tab_strip_model(), GURL("test_tab_1"));
  AddTab(tab_strip_model(), GURL("test_tab_2"));

  EXPECT_EQ(iphController.get_recent_tabs_size(), 2);

  AddTab(tab_strip_model(), GURL("test_tab_3"));
  AddTab(tab_strip_model(), GURL("test_tab_4"));
  AddTab(tab_strip_model(), GURL("test_tab_5"));

  EXPECT_EQ(iphController.get_recent_tabs_size(), 2);
}

TEST_F(SplitViewIphControllerTest, SelectingDifferentTabs) {
  SplitViewIphController iphController{browser_window_interface()};

  AddTab(tab_strip_model(), GURL("test_tab_1"));
  AddTab(tab_strip_model(), GURL("test_tab_2"));

  EXPECT_EQ(iphController.get_recent_tabs_size(), 2);

  AddTab(tab_strip_model(), GURL("test_tab_3"));
  AddTab(tab_strip_model(), GURL("test_tab_4"));
  AddTab(tab_strip_model(), GURL("test_tab_5"));

  EXPECT_EQ(iphController.get_recent_tabs_size(), 2);

  // First two tab switches will be a new set of tabs, so tab_switch_count will
  // not be incremented.
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);

  EXPECT_EQ(iphController.get_tab_switch_count(), 4);
}

TEST_F(SplitViewIphControllerTest, NoPromoWhenSwitchingTabsWhenAlreadyPinned) {
  SplitViewIphController iphController{browser_window_interface()};

  // Set the pinning preference to true.
  browser_window_interface()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kPinSplitTabButton, true);

  AddTab(tab_strip_model(), GURL("test_tab_1"));
  AddTab(tab_strip_model(), GURL("test_tab_2"));

  ExpectFeaturePromoNotShown(
      feature_engagement::kIPHSideBySideTabSwitchFeature);

  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);

  EXPECT_GE(iphController.get_tab_switch_count(), 3);
}

TEST_F(SplitViewIphControllerTest, NoPromoWhenSplitCreatedWhenAlreadyPinned) {
  SplitViewIphController iphController{browser_window_interface()};

  // Set the pinning preference to true.
  browser_window_interface()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kPinSplitTabButton, true);

  AddTab(tab_strip_model(), GURL("test_url_1"));
  AddTab(tab_strip_model(), GURL("test_url_2"));

  ExpectFeaturePromoNotShown(feature_engagement::kIPHSideBySidePinnableFeature);

  tab_strip_model()->AddToNewSplit(
      {0}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);
}

TEST_F(SplitViewIphControllerTest,
       GetTabSwitchIPHAnchorResolvesNonViewsTabElement) {
  SplitViewIphController iph_controller{browser_window_interface()};
  EXPECT_EQ(nullptr, iph_controller.GetTabSwitchIPHAnchor());

  tabs::TabInterface* tab_1 = AddTab(tab_strip_model(), GURL("http://tab1"));
  tabs::TabInterface* tab_2 = AddTab(tab_strip_model(), GURL("http://tab2"));

  // Without tracked elements registered, returns nullptr safely.
  EXPECT_EQ(nullptr, iph_controller.GetTabSwitchIPHAnchor());

  const std::string tab_1_id(
      tabs_api::NodeId::FromTabHandle(tab_1->GetHandle()).Id());
  const std::string tab_2_id(
      tabs_api::NodeId::FromTabHandle(tab_2->GetHandle()).Id());
  ui::test::TestElement el_1(kTabElementId, element_context(), tab_1_id);
  ui::test::TestElement el_2(kTabElementId, element_context(), tab_2_id);
  el_1.Show();
  el_2.Show();

  // tab_2 is active, so inactive recent tab is tab_1.
  EXPECT_EQ(&el_1, iph_controller.GetTabSwitchIPHAnchor());

  // Switch to tab_1; inactive recent tab should now be tab_2.
  tab_strip_model()->SelectTabAt(0);
  EXPECT_EQ(&el_2, iph_controller.GetTabSwitchIPHAnchor());
}

TEST_F(SplitViewIphControllerTest, NoPromoWhenSwitchingBetweenSplitTabs) {
  SplitViewIphController iph_controller(browser_window_interface());

  AddTab(tab_strip_model(), GURL("http://tab1"));
  AddTab(tab_strip_model(), GURL("http://tab2"));
  tab_strip_model()->AddToNewSplit(
      {0}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  ExpectFeaturePromoNotShown(
      feature_engagement::kIPHSideBySideTabSwitchFeature);

  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(1);

  EXPECT_GE(iph_controller.get_tab_switch_count(), 3);
}

TEST_F(SplitViewIphControllerTest,
       NoPromoWhenSwitchingBetweenSplitAndNonSplitTab) {
  SplitViewIphController iph_controller(browser_window_interface());

  AddTab(tab_strip_model(), GURL("http://tab1"));
  AddTab(tab_strip_model(), GURL("http://tab2"));
  AddTab(tab_strip_model(), GURL("http://tab3"));
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  ExpectFeaturePromoNotShown(
      feature_engagement::kIPHSideBySideTabSwitchFeature);

  // Switch repeatedly between a split tab (index 0) and a non-split tab (2).
  tab_strip_model()->SelectTabAt(2);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(2);
  tab_strip_model()->SelectTabAt(0);
  tab_strip_model()->SelectTabAt(2);

  EXPECT_GE(iph_controller.get_tab_switch_count(), 3);
}
