// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/network_request_toast.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_data_protection {

class NetworkRequestToastAndroidBrowserTest : public AndroidBrowserTest {
 public:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  Profile* profile() {
    return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  }
};

IN_PROC_BROWSER_TEST_F(NetworkRequestToastAndroidBrowserTest,
                       ShowsToastOncePerSession) {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents());
  ASSERT_TRUE(tab);
  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  EXPECT_TRUE(MaybeShowNetworkRequestToast(tab));
  EXPECT_TRUE(HasShownNetworkRequestToast(profile()));

  EXPECT_FALSE(MaybeShowNetworkRequestToast(tab));
  EXPECT_TRUE(HasShownNetworkRequestToast(profile()));
}

IN_PROC_BROWSER_TEST_F(NetworkRequestToastAndroidBrowserTest,
                       HandlesNullInputs) {
  EXPECT_FALSE(HasShownNetworkRequestToast(nullptr));
  EXPECT_FALSE(MaybeShowNetworkRequestToast(nullptr));
}

}  // namespace enterprise_data_protection
