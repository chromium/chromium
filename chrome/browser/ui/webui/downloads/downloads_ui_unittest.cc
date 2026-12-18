// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/downloads/downloads_ui.h"

#include <memory>

#include "build/build_config.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/downloads/downloads.mojom.h"
#include "chrome/browser/ui/webui/downloads/mock_downloads_page.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <vector>

#include "base/android/device_info.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

class DownloadsUITest : public testing::Test {
 public:
  DownloadsUITest() = default;
  ~DownloadsUITest() override = default;

  Profile* profile() { return &profile_; }

 protected:
#if BUILDFLAG(IS_ANDROID)
  DownloadsUITest(const std::vector<base::test::FeatureRef>& enabled_features,
                  const std::vector<base::test::FeatureRef>& disabled_features)
      : scoped_feature_list_(enabled_features, disabled_features) {}
#endif  // BUILDFLAG(IS_ANDROID)

  // testing::Test:
  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::reset_is_desktop_for_testing();
#endif  // BUILDFLAG(IS_ANDROID)
  }

#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_enabler_;
  TestingProfile profile_;
};

TEST_F(DownloadsUITest, InstantiationAndBindPageHandler) {
  for (Profile* target_profile : {profile(), profile()->GetPrimaryOTRProfile(
                                                 /*create_if_needed=*/true)}) {
    // TestingBrowserProcess::download_status_updater() is null in unit tests,
    // and DownloadCoreServiceImpl::GetDownloadManagerDelegate() dereferences
    // it.
    DownloadCoreServiceFactory::GetInstance()->SetTestingFactory(
        target_profile, BrowserContextKeyedServiceFactory::TestingFactory());
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(target_profile));
    content::TestWebUI web_ui;
    web_ui.set_web_contents(web_contents.get());

    DownloadsUI downloads_ui(&web_ui);
    mojo::Remote<downloads::mojom::PageHandlerFactory> factory_remote;
    downloads_ui.BindInterface(factory_remote.BindNewPipeAndPassReceiver());

    testing::NiceMock<MockPage> page;
    mojo::Remote<downloads::mojom::PageHandler> handler_remote;
    factory_remote->CreatePageHandler(
        page.BindAndGetRemote(), handler_remote.BindNewPipeAndPassReceiver());
    factory_remote.FlushForTesting();
    handler_remote->GetDownloads({});
    handler_remote.FlushForTesting();
    EXPECT_TRUE(handler_remote.is_connected());
  }
}

#if BUILDFLAG(IS_ANDROID)
class DownloadsUIDesktopWebUiEnabledTest : public DownloadsUITest {
 protected:
  DownloadsUIDesktopWebUiEnabledTest()
      : DownloadsUITest({chrome::android::kAndroidDesktopWebUiDownloads}, {}) {}
};

class DownloadsUIDesktopWebUiDisabledTest : public DownloadsUITest {
 protected:
  DownloadsUIDesktopWebUiDisabledTest()
      : DownloadsUITest({}, {chrome::android::kAndroidDesktopWebUiDownloads}) {}
};

TEST_F(DownloadsUIDesktopWebUiEnabledTest, WebUIConfigEnabledOnlyOnDesktop) {
  DownloadsUIConfig config;
  base::android::device_info::set_is_desktop_for_testing(false);
  EXPECT_FALSE(config.IsWebUIEnabled(profile()));

  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_TRUE(config.IsWebUIEnabled(profile()));
  EXPECT_TRUE(config.IsWebUIEnabled(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

TEST_F(DownloadsUIDesktopWebUiDisabledTest, WebUIConfigDisabledOnDesktop) {
  DownloadsUIConfig config;
  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_FALSE(config.IsWebUIEnabled(profile()));
}
#else
TEST_F(DownloadsUITest, WebUIConfigEnabledByDefaultOnDesktop) {
  DownloadsUIConfig config;
  EXPECT_TRUE(config.IsWebUIEnabled(profile()));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
