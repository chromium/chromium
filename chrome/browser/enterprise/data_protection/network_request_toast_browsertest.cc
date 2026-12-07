// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/network_request_toast.h"

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/widget/widget.h"

namespace enterprise_data_protection {

using NetworkRequestToastBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(NetworkRequestToastBrowserTest,
                       ShowsToastOncePerSession) {
  auto* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  EXPECT_FALSE(toast_controller->IsShowingToast());
  EXPECT_FALSE(HasShownNetworkRequestToast(browser()->GetProfile()));

  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  EXPECT_TRUE(MaybeShowNetworkRequestToast(tab));
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer);
  EXPECT_TRUE(HasShownNetworkRequestToast(browser()->GetProfile()));

  toast_controller->GetToastWidgetForTesting()->CloseNow();
  EXPECT_FALSE(toast_controller->IsShowingToast());

  EXPECT_FALSE(MaybeShowNetworkRequestToast(tab));
  EXPECT_FALSE(toast_controller->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(NetworkRequestToastBrowserTest,
                       ShowsToastIndependentlyPerProfile) {
  tabs::TabInterface* regular_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(regular_tab);
  EXPECT_TRUE(MaybeShowNetworkRequestToast(regular_tab));
  EXPECT_TRUE(HasShownNetworkRequestToast(browser()->GetProfile()));

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  auto* incognito_toast_controller = ToastController::From(incognito_browser);
  ASSERT_TRUE(incognito_toast_controller);
  EXPECT_FALSE(incognito_toast_controller->IsShowingToast());
  EXPECT_FALSE(HasShownNetworkRequestToast(incognito_browser->GetProfile()));

  tabs::TabInterface* incognito_tab =
      incognito_browser->GetActiveTabInterface();
  ASSERT_TRUE(incognito_tab);
  EXPECT_TRUE(MaybeShowNetworkRequestToast(incognito_tab));
  EXPECT_TRUE(incognito_toast_controller->IsShowingToast());
  EXPECT_EQ(incognito_toast_controller->GetCurrentToastId(),
            ToastId::kEnterpriseNetworkRequestMonitoringDisclaimer);
  EXPECT_TRUE(HasShownNetworkRequestToast(incognito_browser->GetProfile()));
}

IN_PROC_BROWSER_TEST_F(NetworkRequestToastBrowserTest, HandlesNullInputs) {
  EXPECT_FALSE(HasShownNetworkRequestToast(nullptr));
  EXPECT_FALSE(MaybeShowNetworkRequestToast(nullptr));
}

}  // namespace enterprise_data_protection
