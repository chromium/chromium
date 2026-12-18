// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <vector>

#include "base/check_deref.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "content/public/test/browser_test.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#if BUILDFLAG(IS_ANDROID)
#include "components/search/ntp_features.h"
#endif

namespace {

std::unique_ptr<KeyedService> BuildMockAimServiceEligibilityServiceInstance(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  std::unique_ptr<MockAimEligibilityService> mock_aim_eligibility_service =
      std::make_unique<MockAimEligibilityService>(
          CHECK_DEREF(profile->GetPrefs()), /*template_url_service=*/nullptr,
          /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);

  ON_CALL(*mock_aim_eligibility_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_eligibility_service, IsAimLocallyEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_eligibility_service, IsServerEligibilityEnabled())
      .WillByDefault(testing::Return(true));

  return std::move(mock_aim_eligibility_service);
}

}  // namespace

class NewTabPageMochaFocusTest : public WebUIMochaFocusTest {
 protected:
  NewTabPageMochaFocusTest() {
    set_test_loader_host(chrome::kChromeUINewTabPageHost);
  }
};

class NewTabPageFocusTest : public NewTabPageMochaFocusTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    NewTabPageMochaFocusTest::SetUpBrowserContextKeyedServices(context);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindOnce(BuildMockAimServiceEligibilityServiceInstance));
  }

 protected:
  NewTabPageFocusTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        ntp_composebox::kNtpComposebox, ntp_realbox::kNtpRealboxNext};
#if BUILDFLAG(IS_ANDROID)
    // Customization buttons on the WebUI NTP are feature-flagged on Android.
    enabled_features.push_back(ntp_features::kNtpCustomizeWebUiAndroid);
#endif
    scoped_feature_list_.InitWithFeatures(enabled_features,
                                          /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(NewTabPageFocusTest, DoodleShareDialogFocus) {
  RunTest("new_tab_page/doodle_share_dialog_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(NewTabPageFocusTest, AppFocus) {
  RunTest("new_tab_page/app_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(NewTabPageFocusTest, SearchboxFocus) {
  RunTest("new_tab_page/searchbox_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(NewTabPageMochaFocusTest, LeftHandSideFocus) {
  RunTest("new_tab_page/left_hand_side_focus_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(NewTabPageMochaFocusTest, LhsBrandmarkFocus) {
  RunTest("new_tab_page/lhs_brandmark_focus_test.js", "mocha.run()");
}
