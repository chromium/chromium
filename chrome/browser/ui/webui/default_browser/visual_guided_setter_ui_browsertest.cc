// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/visual_guided_setter_ui.h"

#include <memory>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_monitor.h"
#include "chrome/browser/default_browser/test_support/fake_shell_delegate.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/default_browser/visual_guided_setter.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

namespace {

class MockPage : public visual_guided_setter::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  void SetErrorState(bool has_error) override {}
  void SetDockedSettingsBounds(const gfx::Rect& bounds) override {}

  mojo::PendingRemote<visual_guided_setter::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

 private:
  mojo::Receiver<visual_guided_setter::mojom::Page> receiver_{this};
};

}  // namespace

class VisualGuidedSetterUIBrowserTest : public InProcessBrowserTest {
 protected:
  VisualGuidedSetterUIBrowserTest() = default;
  ~VisualGuidedSetterUIBrowserTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    global_feature_override_ =
        GlobalFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindLambdaForTesting([&](BrowserProcess& browser_process) {
              auto fake_shell_delegate =
                  std::make_unique<default_browser::FakeShellDelegate>();
              fake_shell_delegate_ = fake_shell_delegate.get();
              return std::make_unique<default_browser::DefaultBrowserManager>(
                  &browser_process, std::move(fake_shell_delegate),
                  base::BindLambdaForTesting(
                      [&]() { return browser()->GetProfile(); }),
                  std::make_unique<
                      default_browser::FakeDefaultBrowserMonitor>());
            }));
  }

  void TearDownOnMainThread() override {
    fake_shell_delegate_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  raw_ptr<default_browser::FakeShellDelegate> fake_shell_delegate_ = nullptr;

 private:
  ui::UserDataFactory::ScopedOverride global_feature_override_;
};

IN_PROC_BROWSER_TEST_F(VisualGuidedSetterUIBrowserTest, LoadPageAndCallMojo) {
  GURL url(std::string("chrome://") +
           chrome::kChromeUIDefaultBrowserVisualGuidedSetterHost);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  ASSERT_TRUE(fake_shell_delegate_);
  // Wait for the loaded WebUI page's own DOMContentLoaded -> SetAnchorRect ->
  // LaunchSettings Mojo chain (sent via BrowserInterfaceBroker, which is
  // unassociated with LocalFrameHost::DidStopLoading) before rebinding the
  // singleton PageHandlerFactory/PageHandler on `controller`.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_shell_delegate_->show_system_ui_call_count() >= 1;
  }));
  EXPECT_EQ(fake_shell_delegate_->show_system_ui_call_count(), 1);

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  content::WebUI* web_ui = web_contents->GetWebUI();
  ASSERT_TRUE(web_ui);

  VisualGuidedSetterUI* controller =
      web_ui->GetController()->GetAs<VisualGuidedSetterUI>();
  ASSERT_TRUE(controller);

  mojo::Remote<visual_guided_setter::mojom::PageHandlerFactory> factory;
  controller->BindInterface(factory.BindNewPipeAndPassReceiver());

  MockPage page;
  mojo::Remote<visual_guided_setter::mojom::PageHandler> handler;

  factory->CreatePageHandler(page.BindAndGetRemote(),
                             handler.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  EXPECT_TRUE(handler.is_connected());

  handler->SetAnchorRect(gfx::Rect(10, 20, 600, 360));
  handler.FlushForTesting();
  EXPECT_EQ(fake_shell_delegate_->show_system_ui_call_count(), 2);

  handler->OpenSettings();
  handler.FlushForTesting();
  EXPECT_EQ(fake_shell_delegate_->show_system_ui_call_count(), 3);
}
