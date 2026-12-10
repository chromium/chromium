// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_install_dialog.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "extensions/browser/extension_install_prompt_client.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace agents {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

class RecordingPromptObserver
    : public extensions::ExtensionInstallPromptClient::Observer {
 public:
  void OnDialogOpened() override {}
  void OnDialogAccepted() override { ++accepted_count_; }
  void OnDialogCanceled() override { ++canceled_count_; }

  int accepted_count() const { return accepted_count_; }
  int canceled_count() const { return canceled_count_; }

 private:
  int accepted_count_ = 0;
  int canceled_count_ = 0;
};

void CollectLabelTexts(const views::View* view,
                       std::vector<std::u16string>& texts) {
  if (const auto* label = views::AsViewClass<views::Label>(view)) {
    texts.emplace_back(label->GetText());
  }
  for (const views::View* child : view->children()) {
    CollectLabelTexts(child, texts);
  }
}

class AgentInstallDialogTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
    ChromeViewsTestBase::SetUp();
    parent_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                         views::Widget::InitParams::TYPE_WINDOW);
    parent_widget_->Show();
  }

  void TearDown() override {
    parent_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  scoped_refptr<const extensions::Extension> BuildAgentExtension(
      const std::string& name = "Test Agent") {
    return extensions::ExtensionBuilder(name)
        .SetManifestVersion(3)
        .SetManifestKey("agent", base::DictValue())
        .Build();
  }

  scoped_refptr<const extensions::Extension> BuildRegularExtension(
      const std::string& name = "Regular") {
    return extensions::ExtensionBuilder(name).SetManifestVersion(3).Build();
  }

  std::unique_ptr<extensions::InstallPromptData> CreatePrompt(
      const extensions::Extension* extension,
      extensions::InstallPromptData::PromptType type =
          extensions::InstallPromptData::INSTALL_PROMPT) {
    auto prompt = std::make_unique<extensions::InstallPromptData>(type);
    prompt->set_extension(extension);
    return prompt;
  }

  void ShowDialog(std::unique_ptr<extensions::InstallPromptData> prompt) {
    prompt->AddObserver(&observer_);
    auto host = views::BubbleDialogModelHost::CreateModal(
        CreateAgentInstallDialogModel(
            base::BindOnce(&AgentInstallDialogTest::OnDone,
                           base::Unretained(this)),
            std::move(prompt)),
        ui::mojom::ModalType::kWindow);
    dialog_delegate_ = host.get();
    dialog_widget_ = views::DialogDelegate::CreateDialogWidget(
        std::move(host), GetContext(), parent_widget_->GetNativeView());
    dialog_widget_->Show();
  }

  void AcceptDialogAndWait() {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
    views::DialogDelegate* delegate = std::exchange(dialog_delegate_, nullptr);
    dialog_widget_ = nullptr;
    delegate->AcceptDialog();
    waiter.Wait();
  }

  void CancelDialogAndWait() {
    views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
    views::DialogDelegate* delegate = std::exchange(dialog_delegate_, nullptr);
    dialog_widget_ = nullptr;
    delegate->CancelDialog();
    waiter.Wait();
  }

  void CloseDialogNow() {
    views::Widget* widget = std::exchange(dialog_widget_, nullptr);
    dialog_delegate_ = nullptr;
    if (widget) {
      widget->CloseNow();
    }
  }

  std::vector<std::u16string> GetDialogLabelTexts() const {
    std::vector<std::u16string> texts;
    CollectLabelTexts(dialog_widget_->GetRootView(), texts);
    return texts;
  }

  void OnDone(
      extensions::ExtensionInstallPromptClient::DoneCallbackPayload payload) {
    results_.push_back(payload.result);
  }

  extensions::ScopedCurrentChannel current_channel_{
      version_info::Channel::CANARY};
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<views::Widget> parent_widget_;
  raw_ptr<views::Widget> dialog_widget_ = nullptr;
  raw_ptr<views::DialogDelegate> dialog_delegate_ = nullptr;
  RecordingPromptObserver observer_;
  std::vector<extensions::ExtensionInstallPromptClient::Result> results_;
};

TEST_F(AgentInstallDialogTest, ShouldShowOnlyForAgentInstallPrompt) {
  auto agent = BuildAgentExtension();
  auto regular = BuildRegularExtension();

  EXPECT_TRUE(ShouldShowAgentInstallDialog(*CreatePrompt(agent.get())));
  EXPECT_FALSE(ShouldShowAgentInstallDialog(*CreatePrompt(regular.get())));
  EXPECT_FALSE(ShouldShowAgentInstallDialog(*CreatePrompt(
      agent.get(), extensions::InstallPromptData::RE_ENABLE_PROMPT)));
  EXPECT_FALSE(ShouldShowAgentInstallDialog(*CreatePrompt(
      agent.get(), extensions::InstallPromptData::PERMISSIONS_PROMPT)));

  auto parent_approval = CreatePrompt(agent.get());
  parent_approval->set_requires_parent_permission(true);
  EXPECT_FALSE(ShouldShowAgentInstallDialog(*parent_approval));

  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(features::kAgents);
  EXPECT_FALSE(ShouldShowAgentInstallDialog(*CreatePrompt(agent.get())));
}

TEST_F(AgentInstallDialogTest, InstallButtonAcceptsAndNotifiesObserverOnce) {
  auto agent = BuildAgentExtension();
  ShowDialog(CreatePrompt(agent.get()));

  AcceptDialogAndWait();

  EXPECT_THAT(
      results_,
      ElementsAre(extensions::ExtensionInstallPromptClient::Result::ACCEPTED));
  EXPECT_EQ(observer_.accepted_count(), 1);
  EXPECT_EQ(observer_.canceled_count(), 0);
}

TEST_F(AgentInstallDialogTest, CancelButtonCancelsAndNotifiesObserverOnce) {
  auto agent = BuildAgentExtension();
  ShowDialog(CreatePrompt(agent.get()));

  CancelDialogAndWait();

  EXPECT_THAT(
      results_,
      ElementsAre(
          extensions::ExtensionInstallPromptClient::Result::USER_CANCELED));
  EXPECT_EQ(observer_.accepted_count(), 0);
  EXPECT_EQ(observer_.canceled_count(), 1);
}

TEST_F(AgentInstallDialogTest, ClosingParentWindowFailsClosed) {
  auto agent = BuildAgentExtension();
  ShowDialog(CreatePrompt(agent.get()));
  views::test::WidgetDestroyedWaiter waiter(dialog_widget_);
  dialog_widget_ = nullptr;
  dialog_delegate_ = nullptr;
  EXPECT_THAT(results_, IsEmpty());

  parent_widget_.reset();
  waiter.Wait();

  EXPECT_THAT(
      results_,
      ElementsAre(
          extensions::ExtensionInstallPromptClient::Result::USER_CANCELED));
  EXPECT_EQ(observer_.accepted_count(), 0);
  EXPECT_EQ(observer_.canceled_count(), 1);
}

TEST_F(AgentInstallDialogTest, DefaultButtonIsCancel) {
  auto agent = BuildAgentExtension();
  ShowDialog(CreatePrompt(agent.get()));

  EXPECT_EQ(dialog_delegate_->GetDefaultDialogButton(),
            static_cast<int>(ui::mojom::DialogButton::kCancel));

  CloseDialogNow();
}

TEST_F(AgentInstallDialogTest, ShowsTruncatedAgentNameAndBodyText) {
  const std::string long_name(kMaxAgentInstallNameLength * 4, 'x');
  auto agent = BuildAgentExtension(long_name);
  ShowDialog(CreatePrompt(agent.get()));

  const std::vector<std::u16string> texts = GetDialogLabelTexts();
  const std::string all_text =
      base::UTF16ToUTF8(base::JoinString(texts, u"\n"));
  EXPECT_THAT(all_text, HasSubstr("manage or remove this agent"));
  EXPECT_THAT(all_text, Not(HasSubstr(long_name)));
  EXPECT_THAT(all_text,
              HasSubstr(std::string(kMaxAgentInstallNameLength - 1, 'x')));

  CloseDialogNow();
}

}  // namespace
}  // namespace agents
