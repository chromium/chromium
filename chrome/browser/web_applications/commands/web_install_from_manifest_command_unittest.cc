// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/web_install_from_manifest_command.h"

#include <memory>

#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_icon_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_screenshot_fetcher.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "url/gurl.h"

namespace web_app {
namespace {

class WebInstallFromManifestCommandTest : public WebAppTest {
 public:
  void SetUp() override {
    WebAppTest::SetUp();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }
};

TEST_F(WebInstallFromManifestCommandTest,
       IconFetchPrimaryPageChangedAbortsWithoutShowingDialog) {
  base::HistogramTester histogram_tester;
  const GURL kRequestingUrl("https://requester.example/index.html");
  const GURL kManifestUrl("https://app.example/manifest.json");
  const GURL kStartUrl("https://app.example/start.html");
  const GURL kManifestId("https://app.example/id");
  const GURL kIconUrl("https://app.example/icon.png");

  NavigateAndCommit(kRequestingUrl);

  using Purpose = blink::mojom::ManifestImageResource_Purpose;
  blink::Manifest manifest =
      blink::Manifest::Builder(kStartUrl, kManifestId,
                               kStartUrl.GetWithoutFilename())
          .SetManifestUrl(kManifestUrl)
          .SetName(u"Web Install App")
          .SetHasValidSpecifiedStartUrl(true)
          .SetHasCustomId(true)
          .SetIcons({CreateSquareImageResource(kIconUrl, 192, {Purpose::ANY})})
          .BuildChecked();
  const webapps::AppId expected_id = GenerateAppIdFromManifest(manifest);

  fake_web_contents_manager()
      .GetOrCreateIconState(kIconUrl)
      .trigger_primary_page_changed_if_fetched = true;

  bool dialog_called = false;
  auto dialog_callback = base::BindLambdaForTesting(
      [&](base::WeakPtr<WebAppScreenshotFetcher>, content::WebContents*,
          std::unique_ptr<WebAppInstallInfo>,
          WebAppInstallationAcceptanceCallback) {
        dialog_called = true;
        ADD_FAILURE() << "Dialog should not be shown on primary page change";
      });

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  provider().command_manager().ScheduleCommand(
      std::make_unique<WebInstallFromManifestCommand>(
          *profile(), std::move(manifest), kManifestUrl,
          web_contents()->GetWeakPtr(),
          web_contents()->GetPrimaryPage().GetWeakPtr(), kRequestingUrl,
          std::move(dialog_callback), future.GetCallback()));
  ASSERT_TRUE(future.Wait());

  EXPECT_FALSE(dialog_called);
  EXPECT_TRUE(future.Get<webapps::AppId>().empty());
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kCancelledDueToMainFrameNavigation);
  EXPECT_FALSE(provider().registrar_unsafe().GetAppById(expected_id));
  histogram_tester.ExpectUniqueSample(
      "WebApp.Icon.DownloadedResultOnCreate",
      IconsDownloadedResult::kPrimaryPageChanged, 1);
}

}  // namespace
}  // namespace web_app
