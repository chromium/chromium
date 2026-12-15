// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/vertical_tab_iph_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/safe_castable.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/geometry/rect.h"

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

class VerticalTabIphControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  VerticalTabIphControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~VerticalTabIphControllerTest() override = default;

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
        .WillByDefault(testing::Return(profile()));
    ON_CALL(mock_browser_window_interface_, GetWindow())
        .WillByDefault(testing::Return(nullptr));

    browser_elements_.emplace(mock_browser_window_interface_);
    user_education_.emplace(&mock_browser_window_interface_);
    ON_CALL(*user_education_, MaybeShowFeaturePromo(testing::_))
        .WillByDefault(testing::Return(true));
  }

  void TearDown() override {
    user_education_.reset();
    browser_elements_.reset();
    DeleteContents();
    tab_strip_model_.reset();
    test_tab_strip_model_delegate_.SetBrowserWindowInterface(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  tabs::TabInterface* AddTab() {
    auto contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    content::WebContents* raw_contents = contents.get();
    tab_strip_model_->AppendWebContents(std::move(contents), true);
    return tab_strip_model_->GetTabForWebContents(raw_contents);
  }

  void AddTabs(int count) {
    for (int i = 0; i < count; ++i) {
      AddTab();
    }
  }

  std::unique_ptr<ui::test::TestElement> CreateTrackedTabElement(
      tabs::TabInterface* tab,
      int width) {
    const std::string node_id(
        tabs_api::NodeId::FromTabHandle(tab->GetHandle()).Id());
    auto element = std::make_unique<ui::test::TestElement>(
        kTabElementId, browser_elements_->GetContext(), node_id);
    element->SetScreenBounds(gfx::Rect(0, 0, width, 34));
    element->Show();
    return element;
  }

  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  MockBrowserWindowInterface* browser_window_interface() {
    return &mock_browser_window_interface_;
  }
  MockBrowserUserEducationInterface* user_education() {
    return &*user_education_;
  }

 private:
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  TestTabStripModelDelegate test_tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  ui::UnownedUserDataHost user_data_host_;
  std::optional<TestBrowserElements> browser_elements_;
  std::optional<testing::NiceMock<MockBrowserUserEducationInterface>>
      user_education_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

TEST_F(VerticalTabIphControllerTest, TriggersPromoForShrunkNonViewsTabElement) {
  VerticalTabIphController controller(browser_window_interface());
  EXPECT_EQ(&controller,
            VerticalTabIphController::From(browser_window_interface()));

  const int min_tabs =
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get();
  AddTabs(min_tabs + 1);

  tabs::TabInterface* first_unpinned = tab_strip_model()->GetTabAtIndex(0);
  const int shrunk_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false) / 4;
  ASSERT_GT(shrunk_width, 0);
  auto tab_element = CreateTrackedTabElement(first_unpinned, shrunk_width);

  EXPECT_CALL(*user_education(),
              MaybeShowFeaturePromo(testing::Truly([](const auto& params) {
                return &params.feature.get() ==
                       &feature_engagement::kIPHVerticalTabstripTutorialFeature;
              })))
      .Times(1);

  task_environment()->FastForwardBy(base::Seconds(3));
}

TEST_F(VerticalTabIphControllerTest,
       DoesNotTriggerPromoForFullWidthNonViewsTabElement) {
  VerticalTabIphController controller(browser_window_interface());

  const int min_tabs =
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get();
  AddTabs(min_tabs + 1);

  tabs::TabInterface* first_unpinned = tab_strip_model()->GetTabAtIndex(0);
  const int standard_width =
      TabStyle::Get()->GetStandardWidth(/*is_split=*/false);
  auto tab_element = CreateTrackedTabElement(first_unpinned, standard_width);

  EXPECT_CALL(*user_education(), MaybeShowFeaturePromo(testing::_)).Times(0);

  task_environment()->FastForwardBy(base::Seconds(3));
}

TEST_F(VerticalTabIphControllerTest,
       DoesNotTriggerPromoForZeroWidthNonViewsTabElement) {
  VerticalTabIphController controller(browser_window_interface());

  const int min_tabs =
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get();
  AddTabs(min_tabs + 1);

  tabs::TabInterface* first_unpinned = tab_strip_model()->GetTabAtIndex(0);
  auto tab_element = CreateTrackedTabElement(first_unpinned, /*width=*/0);

  EXPECT_CALL(*user_education(), MaybeShowFeaturePromo(testing::_)).Times(0);

  task_environment()->FastForwardBy(base::Seconds(3));

  // TrackedElementWebUI clamps widths < 1 to 1, which is also treated as
  // unmeasured.
  tab_element->SetScreenBounds(gfx::Rect(0, 0, 1, 34));
  AddTab();
  task_environment()->FastForwardBy(base::Seconds(3));
}

TEST_F(VerticalTabIphControllerTest, DoesNotTriggerPromoWhenAllTabsArePinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      feature_engagement::kIPHVerticalTabstripTutorialFeature,
      {{"x_min_tabs_for_promo", "2"}});

  VerticalTabIphController controller(browser_window_interface());
  AddTabs(3);
  for (int i = 0; i < tab_strip_model()->count(); ++i) {
    tab_strip_model()->SetTabPinned(i, true);
  }

  EXPECT_CALL(*user_education(), MaybeShowFeaturePromo(testing::_)).Times(0);

  task_environment()->FastForwardBy(base::Seconds(3));
}

TEST_F(VerticalTabIphControllerTest,
       DoesNotTriggerPromoWhenVerticalTabsAlreadyUsed) {
  profile()->GetPrefs()->SetBoolean(prefs::kVerticalTabsEnabledFirstTime, true);

  VerticalTabIphController controller(browser_window_interface());
  const int min_tabs =
      feature_engagement::kIPHVerticalTabstripTutorialMinTabsParam.Get();
  AddTabs(min_tabs + 1);

  tabs::TabInterface* first_unpinned = tab_strip_model()->GetTabAtIndex(0);
  auto tab_element = CreateTrackedTabElement(first_unpinned, /*width=*/20);

  EXPECT_CALL(*user_education(), MaybeShowFeaturePromo(testing::_)).Times(0);

  task_environment()->FastForwardBy(base::Seconds(3));
}
