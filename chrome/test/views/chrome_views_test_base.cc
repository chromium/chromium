// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/views/chrome_views_test_base.h"

#include <memory>
#include <utility>

#include "build/build_config.h"
#include "chrome/browser/ui/color/chrome_color_mixers.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"
#include "chrome/test/views/chrome_test_widget.h"
#include "components/color/color_mixers.h"
#include "content/public/test/browser_task_environment.h"
#include "ui/color/color_provider_manager.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/test/ash_test_helper.h"
#include "ash/test/ash_test_views_delegate.h"
#include "chrome/test/base/testing_browser_process.h"
#include "ui/views/test/views_test_helper.h"
#endif

namespace {

#if BUILDFLAG(IS_CHROMEOS)
// ViewsTestHelper implementation for ChromeOS Ash tests using LocalState of
// TestingBrowserProcess.
class ChromeViewsAshTestHelper final : public views::ViewsTestHelper {
 public:
  explicit ChromeViewsAshTestHelper(
      std::unique_ptr<views::TestViewsDelegate> views_delegate)
      : ViewsTestHelper(views_delegate
                            ? std::move(views_delegate)
                            : std::make_unique<ash::AshTestViewsDelegate>()) {
    ash_test_helper_.SetUp(
        {.users = ash::AshTestHelper::InitParams::DefaultUsers(),
         // TODO(crbug.com/473653626): Migrate to AshTestHelper::LogIn().
         // Many tests create their own UserManager before SetUp(), so
         // UserSessionTestEnvironment is not available.
         .use_legacy_login = true,
         .local_state = TestingBrowserProcess::GetGlobal()->local_state()});
  }
  ChromeViewsAshTestHelper(const ChromeViewsAshTestHelper&) = delete;
  ChromeViewsAshTestHelper& operator=(const ChromeViewsAshTestHelper&) = delete;
  ~ChromeViewsAshTestHelper() override { ash_test_helper_.TearDown(); }

  // views::ViewsTestHelper:
  gfx::NativeWindow GetContext() override {
    return ash_test_helper_.GetContext();
  }

 private:
  ash::AshTestHelper ash_test_helper_;
};
#endif

}  // namespace

ChromeViewsTestBase::ChromeViewsTestBase()
    : views::ViewsTestBase(std::unique_ptr<base::test::TaskEnvironment>(
          std::make_unique<content::BrowserTaskEnvironment>(
              content::BrowserTaskEnvironment::MainThreadType::UI,
              content::BrowserTaskEnvironment::TimeSource::MOCK_TIME))) {}

ChromeViewsTestBase::~ChromeViewsTestBase() = default;

void ChromeViewsTestBase::SetUp() {
  views::ViewsTestBase::SetUp();

  // This is similar to overriding `CreateTestViewsDelegate()` to return a
  // `ChromeTestViewsDelegate`; however, this allows the framework to provide
  // whatever `TestViewsDelegate` subclass it likes as a base.
  test_views_delegate()->set_layout_provider(
      ChromeLayoutProvider::CreateLayoutProvider());

  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(color::AddComponentsColorMixers));
  ui::ColorProviderManager::Get().AppendColorProviderInitializer(
      base::BindRepeating(AddChromeColorMixers));

  // Disable navigation in the WebUI preload manager to prevent check failures
  // within the graphics and sandbox layers. These layers are not initialized in
  // views unittests.
  WebUIContentsPreloadManager::GetInstance()->DisableNavigationForTesting();
}

void ChromeViewsTestBase::TearDown() {
  WebUIContentsPreloadManager::GetInstance()->ReenableNavigationForTesting();

  ui::ColorProviderManager::ResetForTesting();

  views::ViewsTestBase::TearDown();
}

std::unique_ptr<views::Widget> ChromeViewsTestBase::AllocateTestWidget() {
  return std::make_unique<ChromeTestWidget>();
}

#if BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<views::ViewsTestHelper>
ChromeViewsTestBase::CreateViewsTestHelper(
    std::unique_ptr<views::TestViewsDelegate> views_delegate) {
  return std::make_unique<ChromeViewsAshTestHelper>(std::move(views_delegate));
}
#endif
