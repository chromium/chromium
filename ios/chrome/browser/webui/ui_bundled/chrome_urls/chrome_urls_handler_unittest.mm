// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webui/ui_bundled/chrome_urls/chrome_urls_handler.h"

#import <memory>
#import <string_view>

#import "base/test/test_future.h"
#import "components/prefs/pref_service.h"
#import "components/webui/chrome_urls/mojom/chrome_urls.mojom.h"
#import "components/webui/chrome_urls/pref_names.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "mojo/public/cpp/bindings/remote.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

const chrome_urls::mojom::WebuiUrlInfo* FindUrlInfoByHost(
    const chrome_urls::mojom::ChromeUrlsData& data,
    std::string_view host) {
  for (const auto& info : data.webui_urls) {
    if (info->url.GetHost() == host) {
      return info.get();
    }
  }
  return nullptr;
}

class ChromeUrlsHandlerTest : public PlatformTest {
 protected:
  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
  }

  void TearDown() override {
    profile_.reset();
    PlatformTest::TearDown();
  }

  chrome_urls::mojom::ChromeUrlsDataPtr FetchUrls(ProfileIOS* profile) {
    mojo::Remote<chrome_urls::mojom::PageHandler> remote;
    chrome_urls::ChromeUrlsHandler handler(remote.BindNewPipeAndPassReceiver(),
                                           profile);
    base::test::TestFuture<chrome_urls::mojom::ChromeUrlsDataPtr> future;
    remote->GetUrls(future.GetCallback());
    return future.Take();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
};

// Tests that chrome://metrics-internals is marked internal and enabled for a
// regular profile, but disabled for off-the-record and null profiles.
TEST_F(ChromeUrlsHandlerTest, MetricsInternalsEnabledOnlyForRegularProfile) {
  GetApplicationContext()->GetLocalState()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);

  chrome_urls::mojom::ChromeUrlsDataPtr regular_data =
      FetchUrls(profile_.get());
  ASSERT_TRUE(regular_data);
  EXPECT_TRUE(regular_data->internal_debugging_uis_enabled);
  const chrome_urls::mojom::WebuiUrlInfo* regular_metrics =
      FindUrlInfoByHost(*regular_data, kChromeUIMetricsInternalsHost);
  ASSERT_NE(regular_metrics, nullptr);
  EXPECT_TRUE(regular_metrics->internal);
  EXPECT_TRUE(regular_metrics->enabled);

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_NE(otr_profile, nullptr);
  chrome_urls::mojom::ChromeUrlsDataPtr otr_data = FetchUrls(otr_profile);
  ASSERT_TRUE(otr_data);
  const chrome_urls::mojom::WebuiUrlInfo* otr_metrics =
      FindUrlInfoByHost(*otr_data, kChromeUIMetricsInternalsHost);
  ASSERT_NE(otr_metrics, nullptr);
  EXPECT_TRUE(otr_metrics->internal);
  EXPECT_FALSE(otr_metrics->enabled);

  const chrome_urls::mojom::WebuiUrlInfo* otr_version =
      FindUrlInfoByHost(*otr_data, kChromeUIVersionHost);
  ASSERT_NE(otr_version, nullptr);
  EXPECT_FALSE(otr_version->internal);
  EXPECT_TRUE(otr_version->enabled);

  chrome_urls::mojom::ChromeUrlsDataPtr null_profile_data = FetchUrls(nullptr);
  ASSERT_TRUE(null_profile_data);
  const chrome_urls::mojom::WebuiUrlInfo* null_metrics =
      FindUrlInfoByHost(*null_profile_data, kChromeUIMetricsInternalsHost);
  ASSERT_NE(null_metrics, nullptr);
  EXPECT_TRUE(null_metrics->internal);
  EXPECT_FALSE(null_metrics->enabled);
}

}  // namespace
