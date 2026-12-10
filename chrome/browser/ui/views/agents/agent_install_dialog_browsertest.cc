// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_install_dialog.h"

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace agents {
namespace {

class AgentInstallDialogBrowserTest : public InProcessBrowserTest {
 public:
  AgentInstallDialogBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

 private:
  extensions::ScopedCurrentChannel current_channel_{
      version_info::Channel::CANARY};
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(AgentInstallDialogBrowserTest,
                       ShowsAgentInstallDialogForAgentExtension) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test Agent")
          .SetLocation(extensions::mojom::ManifestLocation::kInternal)
          .SetManifestVersion(3)
          .SetManifestKey("agent", base::DictValue())
          .Build();

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       "AgentInstallDialog");
  base::test::TestFuture<ExtensionInstallPrompt::DoneCallbackPayload> future;

  ExtensionInstallPrompt prompt(
      chrome_test_utils::GetActiveWebContents(this),
      std::make_unique<extensions::InstallPromptData>(
          extensions::InstallPromptData::INSTALL_PROMPT));
  prompt.ShowDialog(future.GetCallback(), extension.get(), /*icon=*/nullptr,
                    ExtensionInstallPrompt::GetDefaultShowDialogCallback());

  views::Widget* widget = waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  widget->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  EXPECT_EQ(future.Get().result, ExtensionInstallPrompt::Result::ACCEPTED);
}

IN_PROC_BROWSER_TEST_F(AgentInstallDialogBrowserTest,
                       ShowsStandardInstallDialogForRegularExtension) {
  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Regular Extension")
          .SetManifestVersion(3)
          .Build();

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       "ExtensionInstallDialogView");
  base::test::TestFuture<ExtensionInstallPrompt::DoneCallbackPayload> future;

  ExtensionInstallPrompt prompt(
      chrome_test_utils::GetActiveWebContents(this),
      std::make_unique<extensions::InstallPromptData>(
          extensions::InstallPromptData::INSTALL_PROMPT));
  prompt.ShowDialog(future.GetCallback(), extension.get(), /*icon=*/nullptr,
                    ExtensionInstallPrompt::GetDefaultShowDialogCallback());

  views::Widget* widget = waiter.WaitIfNeededAndGet();
  ASSERT_NE(widget, nullptr);
  widget->widget_delegate()->AsDialogDelegate()->CancelDialog();

  EXPECT_EQ(future.Get().result, ExtensionInstallPrompt::Result::USER_CANCELED);
}

}  // namespace
}  // namespace agents
