// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/containers/fixed_flat_map.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager_impl.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"

using testing::_;
using testing::Return;

namespace glic {

namespace {

constexpr auto kUrlToTitleMap =
    base::MakeFixedFlatMap<std::string_view, std::string_view>({
        {"/why-cats-are-liquid", "The Physics of Feline Fluid Dynamics"},
        {"/sentient-toaster-manual", "My Toaster Is Evil: A User's Guide"},
    });

}  // namespace

class GlicPinnedTabManagerWithOverrides : public GlicPinnedTabManagerImpl {
 public:
  using GlicPinnedTabManagerImpl::GlicPinnedTabManagerImpl;
  MOCK_METHOD(bool,
              IsBrowserValidForSharing,
              (BrowserWindowInterface*),
              (override));
  MOCK_METHOD(bool, HasEngagedGlicSurface, (), (override));
};

class GlicPinnedTabManagerBrowserTest : public GlicBrowserTest {
 public:
  GlicPinnedTabManagerBrowserTest() {
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&GlicPinnedTabManagerBrowserTest::HandleRequest,
                            base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();

    pinned_tab_manager_ = std::make_unique<GlicPinnedTabManagerWithOverrides>(
        GetProfile(), /*glic_instance=*/nullptr,
        /*web_tab_delegate=*/nullptr);
    ON_CALL(*pinned_tab_manager_, IsBrowserValidForSharing(_))
        .WillByDefault(Return(true));
    ON_CALL(*pinned_tab_manager_, HasEngagedGlicSurface())
        .WillByDefault(Return(false));
  }

  void TearDownOnMainThread() override {
    pinned_tab_manager_.reset();
    GlicBrowserTest::TearDownOnMainThread();
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    auto it = kUrlToTitleMap.find(request.relative_url);
    if (it == kUrlToTitleMap.end()) {
      return nullptr;
    }
    auto title = it->second;

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<html><head><title>" + std::string(title) +
                          "</title></head><body></body></html>");
    return response;
  }

  std::unique_ptr<GlicPinnedTabManagerWithOverrides> pinned_tab_manager_;
};

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest, PinTabs) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  base::test::TestFuture<tabs::TabInterface*, bool> pin_status_future;
  auto subscription = pinned_tab_manager_->AddTabPinningStatusChangedCallback(
      pin_status_future.GetRepeatingCallback());

  // Pin a tab and verify it was pinned.
  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));
  EXPECT_EQ(1u, pinned_tab_manager_->GetNumPinnedTabs());

  // Check that the callback was called with pinned=true.
  {
    auto [result_interface, result_pinned] = pin_status_future.Get();
    EXPECT_EQ(tab_interface, result_interface);
    EXPECT_TRUE(result_pinned);
  }
}

// Ensure that a pinned tab can be dragged out to another window without
// crashing.
IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       DragPinnedTabsToNewWindow) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));

  BrowserWindowInterface* new_window = CreateBrowserWindow(GetProfile());
  ASSERT_TRUE(new_window);

  GetTabListInterface()->MoveTabToWindow(tab_handle, new_window->GetSessionID(),
                                         /*destination_index=*/0);
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest, unpinTabs) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  // Pin a tab and verify it was pinned.
  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));
  EXPECT_EQ(1u, pinned_tab_manager_->GetNumPinnedTabs());

  base::test::TestFuture<tabs::TabInterface*, bool> pin_status_future;
  auto subscription = pinned_tab_manager_->AddTabPinningStatusChangedCallback(
      pin_status_future.GetRepeatingCallback());

  // Unpin the tab and verify it was unpinned.
  EXPECT_TRUE(
      pinned_tab_manager_->UnpinTabs({tab_handle}, GlicUnpinTrigger::kUnknown));
  EXPECT_FALSE(pinned_tab_manager_->IsTabPinned(tab_handle));
  EXPECT_EQ(0u, pinned_tab_manager_->GetNumPinnedTabs());

  // Check that the callback was called with pinned=false.
  {
    auto [result_interface, result_pinned] = pin_status_future.Get();
    EXPECT_EQ(tab_interface, result_interface);
    EXPECT_FALSE(result_pinned);
  }
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       UnpinTabOnTabDestroyed) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  // Pin a tab and verify it was pinned.
  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));
  EXPECT_EQ(1u, pinned_tab_manager_->GetNumPinnedTabs());

  base::test::TestFuture<tabs::TabInterface*, bool> pin_status_future;
  auto subscription = pinned_tab_manager_->AddTabPinningStatusChangedCallback(
      pin_status_future.GetRepeatingCallback());

  // Close all tabs, which should destroy them.
  for (tabs::TabInterface* tab : GetTabListInterface()->GetAllTabs()) {
    GetTabListInterface()->CloseTab(tab->GetHandle());
  }

  // Check that the callback was called with pinned=false.
  {
    auto [result_interface, result_pinned] = pin_status_future.Get();
    EXPECT_EQ(tab_interface, result_interface);
    EXPECT_FALSE(result_pinned);
  }

  // Verify the tab was unpinned.
  EXPECT_FALSE(pinned_tab_manager_->IsTabPinned(tab_handle));
  EXPECT_EQ(0u, pinned_tab_manager_->GetNumPinnedTabs());
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       VerifyPinnedStatePersistsOnRestore) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));

  // Switch to another tab to ensure the pinned tab is in the background.
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab_interface);

  // Discard the pinned tab to simulate a situation where it needs to be
  // restored.
  content::WebContents* discarded_contents =
      GetTabListInterface()->DiscardTab(tab_handle);
  ASSERT_TRUE(discarded_contents);
  EXPECT_TRUE(discarded_contents->WasDiscarded());

  // Activate the tab to trigger a restore (reload).
  GetTabListInterface()->ActivateTab(tab_handle);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab_interface);
  content::WaitForLoadStop(tab_interface->GetContents());

  // Verify the tab remains pinned.
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       VerifyUnpinningOnBackgroundOriginChange) {
  tabs::TabInterface* tab_interface = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab_interface);
  const tabs::TabHandle tab_handle = tab_interface->GetHandle();

  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab_handle));

  // Switch to another tab to ensure the pinned tab is in the background.
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab_interface);

  // Navigate the pinned tab to a different origin.
  GURL new_origin_url("data:text/html,<html><body>New Origin</body></html>");
  {
    content::NavigationController::LoadURLParams params(new_origin_url);
    params.transition_type = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
    tab_interface->GetContents()->GetController().LoadURLWithParams(params);
    content::WaitForLoadStop(tab_interface->GetContents());
  }

  // Verify the tab is unpinned.
  EXPECT_FALSE(pinned_tab_manager_->IsTabPinned(tab_handle));
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       TabPinnedForSharingMetrics) {
  base::HistogramTester histogram_tester;
  tabs::TabInterface* tab1 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  tabs::TabInterface* tab2 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));

  pinned_tab_manager_->SetMaxPinnedTabs(1);

  EXPECT_TRUE(pinned_tab_manager_->PinTabs({tab1->GetHandle()},
                                           GlicPinTrigger::kUnknown));
  EXPECT_FALSE(pinned_tab_manager_->PinTabs({tab2->GetHandle()},
                                            GlicPinTrigger::kUnknown));

  histogram_tester.ExpectBucketCount(
      "Glic.Sharing.TabPinnedForSharing",
      GlicTabPinnedForSharingResult::kPinTabForSharingSucceeded, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Sharing.TabPinnedForSharing",
      GlicTabPinnedForSharingResult::kPinTabForSharingFailedTooManyTabs, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Sharing.TabPinnedForSharing",
      GlicTabPinnedForSharingResult::kPinTabForSharingFailedNotValidForSharing,
      0);

  // Increase max pinned tabs so invalid tab check is reached.
  pinned_tab_manager_->SetMaxPinnedTabs(2);
  EXPECT_FALSE(pinned_tab_manager_->PinTabs({tabs::TabHandle::Null()},
                                            GlicPinTrigger::kUnknown));
  histogram_tester.ExpectBucketCount(
      "Glic.Sharing.TabPinnedForSharing",
      GlicTabPinnedForSharingResult::kPinTabForSharingFailedNotValidForSharing,
      1);
}

IN_PROC_BROWSER_TEST_F(GlicPinnedTabManagerBrowserTest,
                       TabVisibilityChangeUpdatesPinnedTabData) {
  tabs::TabInterface* tab1 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(tab1);
  const tabs::TabHandle tab1_handle = tab1->GetHandle();

  EXPECT_TRUE(
      pinned_tab_manager_->PinTabs({tab1_handle}, GlicPinTrigger::kUnknown));
  EXPECT_TRUE(pinned_tab_manager_->IsTabPinned(tab1_handle));

  base::test::TestFuture<mojom::TabDataPtr> tab_data_future;
  auto subscription = pinned_tab_manager_->AddPinnedTabDataChangedCallback(
      base::BindLambdaForTesting([&](const TabDataChange& change) {
        if (change.causes.Has(TabDataChangeCause::kVisibility) &&
            change.tab_data) {
          tab_data_future.SetValue(change.tab_data.Clone());
        }
      }));

  // Switch to another tab to hide the pinned tab.
  tabs::TabInterface* tab2 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  ASSERT_TRUE(tab2);
  EXPECT_NE(GetTabListInterface()->GetActiveTab(), tab1);

  {
    mojom::TabDataPtr tab_data = tab_data_future.Take();
    ASSERT_TRUE(tab_data);
    EXPECT_EQ(tab_data->is_observable, false);
    EXPECT_EQ(tab_data->is_active_in_window, false);
  }

  // Re-activate the pinned tab and verify the posted visibility update reads
  // finalized tab state.
  GetTabListInterface()->ActivateTab(tab1_handle);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), tab1);

  {
    mojom::TabDataPtr tab_data = tab_data_future.Take();
    ASSERT_TRUE(tab_data);
    EXPECT_EQ(tab_data->is_observable, true);
    EXPECT_EQ(tab_data->is_active_in_window, true);
  }
}

}  // namespace glic
