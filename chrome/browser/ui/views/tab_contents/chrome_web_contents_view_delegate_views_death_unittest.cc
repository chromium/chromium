// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/ui/tab_contents/chrome_web_contents_view_delegate.h"
#include "chrome/test/base/testing_browser_process_death_test_mixin.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/renderer_context_menu/context_menu_delegate.h"
#include "components/renderer_context_menu/render_view_context_menu_base.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/buildflags.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class DestroyingContextMenu : public RenderViewContextMenuBase {
 public:
  DestroyingContextMenu(content::RenderFrameHost& render_frame_host,
                        const content::ContextMenuParams& params,
                        base::OnceClosure on_show)
      : RenderViewContextMenuBase(render_frame_host, params),
        on_show_(std::move(on_show)) {}

  void Show() override { std::move(on_show_).Run(); }

  // RenderViewContextMenuProxy:
  void AddSpellCheckServiceItem(bool is_checked) override {}
  void AddAccessibilityLabelsServiceItem(bool is_checked) override {}

 protected:
  void RecordUsedItem(int id) override {}
  void RecordShownItem(int id, bool is_submenu) override {}
#if BUILDFLAG(ENABLE_PLUGINS)
  void HandleAuthorizeAllPlugins() override {}
#endif
  void NotifyMenuShown() override {}

 private:
  base::OnceClosure on_show_;
};

// Creating a `TestingProfile` in a death-test subprocess fails on ChromeOS
// because `TimezoneSettingsStubImpl` initializes before ICU.
class ChromeWebContentsViewDelegateViewsDeathTest
    : public chrome_test_utils::TestingBrowserProcessDeathTestMixin,
      public testing::Test {};

}  // namespace

TEST_F(ChromeWebContentsViewDelegateViewsDeathTest,
       ShowMenuPreventsWebContentsDestruction) {
  // Build the task environment and profile inside the death-test subprocess so
  // the parent process avoids startup/teardown cost and `WebAppMetrics`
  // teardown issues from the null `AppServiceProxyFactory` override below.
  EXPECT_CHECK_DEATH_WITH(
      [] {
        content::BrowserTaskEnvironment task_environment;
        content::RenderViewHostTestEnabler rvh_test_enabler;
        TestingProfile::Builder profile_builder;
        // GTest skips `ChromeUnitTestSuiteInitializer::OnTestStart()` in
        // death-test subprocesses, so `PublisherHostFactory` is not registered.
        profile_builder.AddTestingFactory(
            apps::AppServiceProxyFactory::GetInstance(),
            BrowserContextKeyedServiceFactory::TestingFactory());
        std::unique_ptr<TestingProfile> profile = profile_builder.Build();
        std::unique_ptr<content::WebContents> web_contents =
            content::WebContentsTester::CreateTestWebContents(profile.get(),
                                                              nullptr);
        std::unique_ptr<content::WebContentsViewDelegate> delegate_view =
            CreateWebContentsViewDelegate(web_contents.get());
        ContextMenuDelegate* menu_delegate =
            ContextMenuDelegate::FromWebContents(web_contents.get());
        ASSERT_TRUE(menu_delegate);

        const content::ContextMenuParams params;
        auto menu = std::make_unique<DestroyingContextMenu>(
            *web_contents->GetPrimaryMainFrame(), params,
            base::BindLambdaForTesting([&] { web_contents.reset(); }));
        menu_delegate->ShowMenu(std::move(menu));
      }(),
      "prevent_destruction_");
}
