// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/app_service_test.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_icon_generator.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "content/public/test/browser_test.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/image/image_skia.h"
#include "url/gurl.h"

namespace web_app {

class WebAppIconManagerBrowserTest : public WebAppBrowserTestBase {
 public:
  WebAppIconManagerBrowserTest() = default;
  WebAppIconManagerBrowserTest(const WebAppIconManagerBrowserTest&) = delete;
  WebAppIconManagerBrowserTest& operator=(const WebAppIconManagerBrowserTest&) =
      delete;

  ~WebAppIconManagerBrowserTest() override = default;

  void SetUpOnMainThread() override {
    Profile* profile = browser()->GetProfile();
    app_service_test_.SetUp(profile);
    web_app::test::WaitUntilReady(WebAppProvider::GetForTest(profile));
    WebAppBrowserTestBase::SetUpOnMainThread();
  }

 protected:
  apps::AppServiceTest& app_service_test() { return app_service_test_; }

  webapps::AppId InstallApp(
      const std::vector<std::pair<SquareSizePx, SkColor>>& icons) {
    const GURL start_url = embedded_https_test_server().GetURL(
        "/banners/no_manifest_test_page.html");
    std::unique_ptr<WebAppInstallInfo> install_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    install_info->scope = start_url.GetWithoutFilename();
    install_info->title = u"App Name";
    install_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
    for (const auto& [size, color] : icons) {
      SkBitmap bitmap;
      bitmap.allocN32Pixels(size, size, true);
      bitmap.eraseColor(color);
      install_info->icon_bitmaps.any[size] = std::move(bitmap);
    }

    webapps::AppId app_id;
    base::RunLoop run_loop;
    auto* provider = WebAppProvider::GetForTest(browser()->GetProfile());
    provider->scheduler().InstallFromInfoNoIntegrationForTesting(
        std::move(install_info),
        /*overwrite_existing_manifest_fields=*/false,
        webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
        base::BindLambdaForTesting(
            [&app_id, &run_loop](const webapps::AppId& installed_app_id,
                                 webapps::InstallResultCode code) {
              EXPECT_EQ(webapps::InstallResultCode::kSuccessNewInstall, code);
              app_id = installed_app_id;
              run_loop.Quit();
            }));
    run_loop.Run();
    return app_id;
  }

 private:
  apps::AppServiceTest app_service_test_;
};

IN_PROC_BROWSER_TEST_F(WebAppIconManagerBrowserTest, SingleIcon) {
  webapps::AppId app_id = InstallApp({{icon_size::k32, SK_ColorBLUE}});

  base::RunLoop run_loop;
  WebAppBrowserController::SetIconLoadCallbackForTesting(
      run_loop.QuitClosure());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  run_loop.Run();

  gfx::ImageSkia app_icon = web_app::AppBrowserController::From(app_browser)
                                ->GetWindowIcon()
                                .Rasterize(nullptr);

#if BUILDFLAG(IS_CHROMEOS)
  gfx::ImageSkia image_skia =
      app_service_test().LoadAppIconBlocking(app_id, kWebAppIconSmall);
  EXPECT_TRUE(app_service_test().AreIconImageEqual(image_skia, app_icon));
#else
  const SkBitmap* bitmap = app_icon.bitmap();
  EXPECT_EQ(SK_ColorBLUE, bitmap->getColor(0, 0));
  EXPECT_EQ(32, bitmap->width());
  EXPECT_EQ(32, bitmap->height());
#endif
}

#if BUILDFLAG(IS_LINUX)
// The window manager gets a larger icon than the one shown in the frame.
IN_PROC_BROWSER_TEST_F(WebAppIconManagerBrowserTest, LargeWindowAppIcon) {
  webapps::AppId app_id = InstallApp(
      {{icon_size::k32, SK_ColorBLUE}, {icon_size::k256, SK_ColorRED}});
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  auto* controller = web_app::AppBrowserController::From(app_browser);

  ASSERT_TRUE(base::test::RunUntil([&] {
    return controller->GetWindowAppIcon().Rasterize(nullptr).width() ==
           kLauncherIconSize;
  }));
  const gfx::ImageSkia app_icon =
      controller->GetWindowAppIcon().Rasterize(nullptr);
  EXPECT_EQ(SK_ColorRED, app_icon.bitmap()->getColor(0, 0));
  EXPECT_EQ(kLauncherIconSize, app_icon.height());

  ASSERT_TRUE(base::test::RunUntil([&] {
    return controller->GetWindowIcon().Rasterize(nullptr).width() ==
           icon_size::k32;
  }));
  EXPECT_EQ(
      SK_ColorBLUE,
      controller->GetWindowIcon().Rasterize(nullptr).bitmap()->getColor(0, 0));
}
#endif  // BUILDFLAG(IS_LINUX)

}  // namespace web_app
