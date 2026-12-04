// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/commands/install_app_from_verified_manifest_command.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/fake_web_contents_manager.h"
#include "chrome/browser/web_applications/test/web_app_icon_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "components/webapps/browser/features.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/web_contents/web_app_url_loader.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/blink/public/mojom/manifest/manifest_manager.mojom.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace web_app {
namespace {

class FakeManifestManager : public blink::mojom::ManifestManager {
 public:
  explicit FakeManifestManager(blink::Manifest manifest)
      : manifest_(std::move(manifest)) {}
  ~FakeManifestManager() override = default;

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<blink::mojom::ManifestManager>(
        std::move(handle)));
  }

  void RequestManifest(RequestManifestCallback callback) override {
    std::move(callback).Run(
        blink::mojom::ManifestRequestResult::kUnexpectedFailure, GURL(),
        std::nullopt);
  }

  void RequestManifestAndErrors(
      RequestManifestAndErrorsCallback callback) override {
    std::move(callback).Run(
        base::unexpected(blink::mojom::RequestManifestError::New(
            blink::mojom::ManifestRequestResult::kUnexpectedFailure,
            std::vector<blink::mojom::ManifestErrorPtr>())));
  }

  void RequestManifestDebugInfo(
      RequestManifestDebugInfoCallback callback) override {
    std::move(callback).Run(GURL(), std::nullopt,
                            blink::mojom::ManifestDebugInfo::New());
  }

  void ParseManifestFromString(
      const GURL& document_url,
      const GURL& manifest_url,
      const std::string& manifest_contents,
      ParseManifestFromStringCallback callback) override {
    std::move(callback).Run(manifest_);
  }

 private:
  blink::Manifest manifest_;
  mojo::Receiver<blink::mojom::ManifestManager> receiver_{this};
};

class InstallAppFromVerifiedManifestCommandUnitTest : public WebAppTest {
 public:
  InstallAppFromVerifiedManifestCommandUnitTest() {
    disable_throttle_.InitAndDisableFeature(
        webapps::features::kWebAppSharedWebContentsNavigationThrottle);
  }

  void SetUp() override {
    WebAppTest::SetUp();
    test::AwaitStartWebAppProviderAndSubsystems(profile());
  }

 private:
  base::test::ScopedFeatureList disable_throttle_;
};

TEST_F(InstallAppFromVerifiedManifestCommandUnitTest,
       IconFetchPrimaryPageChangedAbortsCleanly) {
  base::HistogramTester histogram_tester;
  const GURL kDocumentUrl("https://app.example/index.html");
  const GURL kManifestUrl("https://app.example/manifest.json");
  const GURL kIconUrl("https://googleusercontent.com/icon.png");

  using Purpose = blink::mojom::ManifestImageResource_Purpose;
  blink::Manifest manifest =
      blink::Manifest::Builder(kDocumentUrl, kDocumentUrl,
                               kDocumentUrl.GetWithoutFilename())
          .SetManifestUrl(kManifestUrl)
          .SetName(u"Verified App")
          .SetHasValidSpecifiedStartUrl(true)
          .SetIcons({CreateSquareImageResource(kIconUrl, 192, {Purpose::ANY})})
          .BuildChecked();
  const webapps::AppId expected_id = GenerateAppIdFromManifest(manifest);

  FakeManifestManager fake_manifest_manager(manifest);
  content::GlobalRenderFrameHostId bound_rfh_id;
  absl::Cleanup clear_manifest_manager_binder = [this, &bound_rfh_id]() {
    fake_web_contents_manager().TrackLoadUrlCalls(base::DoNothing());
    if (content::RenderFrameHost* rfh =
            content::RenderFrameHost::FromID(bound_rfh_id)) {
      service_manager::InterfaceProvider::TestApi(rfh->GetRemoteInterfaces())
          .ClearBinderForName(blink::mojom::ManifestManager::Name_);
    }
  };
  fake_web_contents_manager()
      .GetOrCreatePageState(GURL(url::kAboutBlankURL))
      .url_load_result = webapps::WebAppUrlLoaderResult::kUrlLoaded;
  fake_web_contents_manager().TrackLoadUrlCalls(base::BindLambdaForTesting(
      [&](content::NavigationController::LoadURLParams& load_url_params,
          content::WebContents* contents,
          webapps::WebAppUrlLoader::UrlComparison) {
        if (load_url_params.url == GURL(url::kAboutBlankURL)) {
          content::NavigationSimulator::NavigateAndCommitFromBrowser(
              contents, GURL(url::kAboutBlankURL));
          content::RenderFrameHost* rfh = contents->GetPrimaryMainFrame();
          bound_rfh_id = rfh->GetGlobalId();
          service_manager::InterfaceProvider::TestApi test_api(
              rfh->GetRemoteInterfaces());
          test_api.SetBinderForName(
              blink::mojom::ManifestManager::Name_,
              base::BindRepeating(&FakeManifestManager::Bind,
                                  base::Unretained(&fake_manifest_manager)));
        }
      }));
  fake_web_contents_manager()
      .GetOrCreateIconState(kIconUrl)
      .trigger_primary_page_changed_if_fetched = true;

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      future;
  provider().command_manager().ScheduleCommand(
      std::make_unique<InstallAppFromVerifiedManifestCommand>(
          webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON, kDocumentUrl,
          kManifestUrl, /*verified_manifest_contents=*/"{}", expected_id,
          /*is_diy_app=*/false, /*install_params=*/std::nullopt,
          future.GetCallback()));
  ASSERT_TRUE(future.Wait());

  EXPECT_TRUE(future.Get<webapps::AppId>().empty());
  EXPECT_EQ(future.Get<webapps::InstallResultCode>(),
            webapps::InstallResultCode::kCancelledDueToMainFrameNavigation);
  EXPECT_FALSE(provider().registrar_unsafe().GetAppById(expected_id));
  histogram_tester.ExpectUniqueSample(
      "WebApp.Icon.DownloadedResultOnCreate",
      IconsDownloadedResult::kPrimaryPageChanged, 1);
  provider().command_manager().AwaitAllCommandsCompleteForTesting();
}

}  // namespace
}  // namespace web_app
