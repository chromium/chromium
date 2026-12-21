// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TEST_TAB_STRIP_BROWSER_TEST_MIXIN_H_
#define CHROME_BROWSER_UI_VIEWS_TEST_TAB_STRIP_BROWSER_TEST_MIXIN_H_

#include <concepts>
#include <string>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_service_feature.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/views/view_utils.h"

inline std::string TabStripOrientationToString(
    const testing::TestParamInfo<TabStripOrientation>& info) {
  switch (info.param) {
    case TabStripOrientation::kVertical:
      return "Vertical";
    case TabStripOrientation::kHorizontal:
      return "Horizontal";
  }
}

// Template to be used as a mixin class for unified tab strip tests extending
// InProcessBrowserTest. Enables `tabs::kTabStripUnification` by default and
// starts in horizontal mode unless `GetInitialOrientation()` is overridden.
template <typename T>
  requires(std::derived_from<T, InProcessBrowserTest>)
class TabStripBrowserTestMixin : public T {
 public:
  template <class... Args>
  explicit TabStripBrowserTestMixin(Args&&... args)
      : T(std::forward<Args>(args)...) {}

  ~TabStripBrowserTestMixin() override = default;

  TabStripBrowserTestMixin(const TabStripBrowserTestMixin&) = delete;
  TabStripBrowserTestMixin& operator=(const TabStripBrowserTestMixin&) = delete;

  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(GetEnabledFeatures(),
                                                       GetDisabledFeatures());
    T::SetUp();
  }

  void TearDown() override {
    T::TearDown();
    scoped_feature_list_.Reset();
  }

  void SetUpOnMainThread() override {
    if (GetInitialOrientation() == TabStripOrientation::kVertical) {
      EnterVerticalTabsMode();
    }
    T::SetUpOnMainThread();
  }

  virtual TabStripOrientation GetInitialOrientation() const {
    return TabStripOrientation::kHorizontal;
  }

  TabStripModel* tab_strip_model() { return T::browser()->GetTabStripModel(); }

  tabs::VerticalTabStripStateController* vertical_tab_strip_state_controller() {
    return tabs::VerticalTabStripStateController::From(T::browser());
  }

  TabStripCollectionController* tab_strip_collection_controller() {
    auto* region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(T::browser())->tab_strip_view());
    return region_view ? region_view->GetTabStripCollectionController()
                       : nullptr;
  }

  TabHoverCardController* hover_card_controller() {
    if (TabStripCollectionController* controller =
            tab_strip_collection_controller()) {
      return controller->GetHoverCardController();
    }
    return nullptr;
  }

  void EnterVerticalTabsMode() {
    vertical_tab_strip_state_controller()->SetVerticalTabsEnabled(true);
    T::RunScheduledLayouts();
  }

  void ExitVerticalTabsMode() {
    vertical_tab_strip_state_controller()->SetVerticalTabsEnabled(false);
    T::RunScheduledLayouts();
  }

  void FinishAnimationsAndLayout() {
    tab_strip_collection_controller()
        ->animation_coordinator()
        .StopAllAnimationsForTesting();
    T::RunScheduledLayouts();
  }

  tabs_api::TabStripService* tab_strip_service() {
    return TabStripServiceFeature::From(T::browser())->GetTabStripService();
  }

  virtual const std::vector<base::test::FeatureRefAndParams>
  GetEnabledFeatures() {
    return {{tabs::kTabStripUnification, {}}};
  }

  virtual const std::vector<base::test::FeatureRef> GetDisabledFeatures() {
    return {};
  }

  RootTabCollectionNode* root_node() {
    auto* region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(T::browser())->tab_strip_view());
    return region_view ? region_view->root_node_for_testing() : nullptr;
  }

  TabCollectionNode* unpinned_collection_node() {
    return root_node()->GetChildNodeOfType(TabCollectionNode::Type::UNPINNED);
  }

  TabCollectionNode* pinned_collection_node() {
    return root_node()->GetChildNodeOfType(TabCollectionNode::Type::PINNED);
  }

  void AppendPinnedTab() {
    std::unique_ptr<content::WebContents> contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(T::browser()->GetProfile()));
    tab_strip_model()->InsertWebContentsAt(
        tab_strip_model()->count(), std::move(contents),
        ADD_INHERIT_OPENER | ADD_ACTIVE | ADD_PINNED);
  }

  void AppendTab() {
    NavigateToURLWithDisposition(
        T::browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  void AppendSplitTab() {
    AppendTab();
    const int index1 = tab_strip_model()->active_index();
    AppendTab();
    const int index2 = tab_strip_model()->active_index();

    tab_strip_model()->ActivateTabAt(
        index1, TabStripUserGestureDetails(
                    TabStripUserGestureDetails::GestureType::kOther));

    tab_strip_model()->AddToNewSplit(
        {index2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TEST_TAB_STRIP_BROWSER_TEST_MIXIN_H_
