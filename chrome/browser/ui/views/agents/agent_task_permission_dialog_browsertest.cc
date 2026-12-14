// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/tab_interface.h"
#include "components/version_info/channel.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/test/test_extension_dir.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

void CollectComboboxes(views::View* view, std::vector<views::Combobox*>& out) {
  if (auto* combobox = views::AsViewClass<views::Combobox>(view)) {
    out.push_back(combobox);
  }
  for (views::View* child : view->children()) {
    CollectComboboxes(child, out);
  }
}

void CollectLabelTexts(const views::View* view,
                       std::vector<std::u16string>& texts) {
  if (const auto* label = views::AsViewClass<views::Label>(view)) {
    texts.emplace_back(label->GetText());
  }
  for (const views::View* child : view->children()) {
    CollectLabelTexts(child, texts);
  }
}

class AgentTaskPermissionDialogBrowserTest
    : public extensions::ExtensionApiTest {
 public:
  AgentTaskPermissionDialogBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

 protected:
  const extensions::Extension* LoadAgentExtension() {
    test_dir_.WriteManifest(R"({
      "name": "Agent test",
      "manifest_version": 3,
      "version": "0.1",
      "background": {"service_worker": "background.js"},
      "agent": {}
    })");
    test_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    return LoadExtension(test_dir_.UnpackedPath());
  }

  base::Value CallAgentFunction(const extensions::ExtensionId& extension_id,
                                const std::string& function,
                                const std::string& args_js) {
    return ExecuteScriptInBackgroundPage(
        extension_id, base::StringPrintf(
                          R"(
              (async () => {
                try {
                  await chrome.agent.%s(%s);
                  chrome.test.sendScriptResult('ok');
                } catch (error) {
                  chrome.test.sendScriptResult(error.message);
                }
              })();
            )",
                          function.c_str(), args_js.c_str()));
  }

  enum class DialogAction { kAccept, kCancel, kClose };

  // Registers an observer that performs `action` on the next
  // `AgentTaskPermissionDialog` shown, sets `*dialog_shown` to true,
  // optionally captures its rendered label text into `*dialog_text`, and
  // optionally runs `before_action` on the widget before accepting/canceling.
  std::unique_ptr<views::AnyWidgetObserver> ObserveNextPermissionDialog(
      DialogAction action,
      bool* dialog_shown,
      std::string* dialog_text = nullptr,
      base::OnceCallback<void(views::Widget*)> before_action = {}) {
    auto observer = std::make_unique<views::AnyWidgetObserver>(
        views::test::AnyWidgetTestPasskey{});
    auto shared_before =
        std::make_shared<base::OnceCallback<void(views::Widget*)>>(
            std::move(before_action));
    observer->set_shown_callback(
        base::BindLambdaForTesting([action, dialog_shown, dialog_text,
                                    shared_before](views::Widget* widget) {
          if (widget->GetName() != "AgentTaskPermissionDialog") {
            return;
          }
          *dialog_shown = true;
          if (dialog_text) {
            std::vector<std::u16string> texts;
            CollectLabelTexts(widget->GetRootView(), texts);
            *dialog_text = base::UTF16ToUTF8(base::JoinString(texts, u"\n"));
          }
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(
                  [](base::WeakPtr<views::Widget> weak_widget,
                     DialogAction dialog_action,
                     base::OnceCallback<void(views::Widget*)> pre_action) {
                    ASSERT_TRUE(weak_widget);
                    if (pre_action) {
                      std::move(pre_action).Run(weak_widget.get());
                    }
                    switch (dialog_action) {
                      case DialogAction::kAccept:
                        weak_widget->widget_delegate()
                            ->AsDialogDelegate()
                            ->AcceptDialog();
                        break;
                      case DialogAction::kCancel:
                        weak_widget->widget_delegate()
                            ->AsDialogDelegate()
                            ->CancelDialog();
                        break;
                      case DialogAction::kClose:
                        weak_widget->CloseWithReason(
                            views::Widget::ClosedReason::kCloseButtonClicked);
                        break;
                    }
                  },
                  widget->GetWeakPtr(), action, std::move(*shared_before)));
        }));
    return observer;
  }

  const Agent* GetAgent(const extensions::ExtensionId& extension_id) {
    AgentService* service = AgentServiceFactory::GetForProfile(profile());
    return service ? service->GetAgent(extension_id) : nullptr;
  }

 private:
  extensions::ScopedCurrentChannel current_channel_{
      version_info::Channel::STABLE};
  base::test::ScopedFeatureList feature_list_;
  extensions::TestExtensionDir test_dir_;
};

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       StartTaskPromptsAndCommitsOnAllow) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  content::WebContents* tab_contents = GetActiveWebContents();
  ASSERT_NE(nullptr, tab_contents);
  const int tab_id = extensions::ExtensionTabUtil::GetTabId(tab_contents);
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(tab_contents);
  ASSERT_NE(nullptr, tab);
  const tabs::TabHandle tab_handle = tab->GetHandle();

  bool dialog_shown = false;
  std::string dialog_text;
  auto observer = ObserveNextPermissionDialog(DialogAction::kAccept,
                                              &dialog_shown, &dialog_text);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(R"('c1', {
                          title: 'Book flight',
                          description: 'Find morning flights',
                          permissions: {
                            allowedWriteTabs: [%d],
                            allowedOrigins: ['https://example.com']
                          }
                        })",
                                                       tab_id)));
  EXPECT_TRUE(dialog_shown);
  EXPECT_THAT(dialog_text, HasSubstr("Book flight"));
  EXPECT_THAT(dialog_text, HasSubstr("Find morning flights"));
  EXPECT_THAT(dialog_text, HasSubstr("https://example.com"));

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"Book flight", agent->conversations[0].active_task->title);
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_write_tabs,
      ElementsAre(tab_handle));
  EXPECT_THAT(agent->conversations[0].active_task->permissions.allowed_origins,
              ElementsAre(url::Origin::Create(GURL("https://example.com"))));
}

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       StartTaskPromptsAndRejectsOnDenyOrClose) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  {
    bool dialog_shown = false;
    auto observer =
        ObserveNextPermissionDialog(DialogAction::kCancel, &dialog_shown);
    EXPECT_EQ("Permission denied.",
              CallAgentFunction(extension->id(), "startTask",
                                "'c1', {title: 'Book flight', permissions: "
                                "{allowedOrigins: ['https://example.com']}}"));
    EXPECT_TRUE(dialog_shown);
  }

  {
    bool dialog_shown = false;
    auto observer =
        ObserveNextPermissionDialog(DialogAction::kClose, &dialog_shown);
    EXPECT_EQ("Permission denied.",
              CallAgentFunction(extension->id(), "startTask",
                                "'c1', {title: 'Book flight', permissions: "
                                "{allowedOrigins: ['https://example.com']}}"));
    EXPECT_TRUE(dialog_shown);
  }

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());
  EXPECT_EQ(std::nullopt, agent->conversations[0].active_task);
}

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       SetTaskPermissionsPromptsOnAllowAndDeny) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  service->SetAutoApprovePermissions(true);
  EXPECT_EQ("ok", CallAgentFunction(
                      extension->id(), "startTask",
                      "'c1', {title: 'Book flight', permissions: "
                      "{allowedOrigins: ['https://initial.example']}}"));
  service->SetAutoApprovePermissions(false);

  // Denying leaves the existing task permissions unchanged.
  {
    bool dialog_shown = false;
    std::string dialog_text;
    auto observer = ObserveNextPermissionDialog(DialogAction::kCancel,
                                                &dialog_shown, &dialog_text);
    EXPECT_EQ("Permission denied.",
              CallAgentFunction(
                  extension->id(), "setTaskPermissions",
                  "'c1', {allowedOrigins: ['https://denied.example']}"));
    EXPECT_TRUE(dialog_shown);
    EXPECT_THAT(dialog_text, HasSubstr("Book flight"));
    EXPECT_THAT(dialog_text, HasSubstr("https://denied.example"));
  }

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_origins,
      ElementsAre(url::Origin::Create(GURL("https://initial.example"))));

  // Allowing replaces the task permissions.
  {
    bool dialog_shown = false;
    std::string dialog_text;
    auto observer = ObserveNextPermissionDialog(DialogAction::kAccept,
                                                &dialog_shown, &dialog_text);
    EXPECT_EQ("ok", CallAgentFunction(
                        extension->id(), "setTaskPermissions",
                        "'c1', {allowedOrigins: ['https://updated.example']}"));
    EXPECT_TRUE(dialog_shown);
    EXPECT_THAT(dialog_text, HasSubstr("Book flight"));
    EXPECT_THAT(dialog_text, HasSubstr("https://updated.example"));
  }

  agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_origins,
      ElementsAre(url::Origin::Create(GURL("https://updated.example"))));
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_read_tabs,
      IsEmpty());
}

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       StartTaskAppliesNarrowedPermissionResult) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  content::WebContents* tab_contents = GetActiveWebContents();
  ASSERT_NE(nullptr, tab_contents);
  const int tab_id = extensions::ExtensionTabUtil::GetTabId(tab_contents);
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(tab_contents);
  ASSERT_NE(nullptr, tab);
  const tabs::TabHandle tab_handle = tab->GetHandle();

  bool prompt_called = false;
  auto override_prompt =
      SetPermissionPromptCallbackForTesting(base::BindLambdaForTesting(
          [&prompt_called, tab_handle](AgentTaskPermissionRequest request,
                                       AgentTaskPermissionCallback callback) {
            prompt_called = true;
            ASSERT_EQ(1u, request.write_tabs.size());
            EXPECT_EQ(tab_handle, request.write_tabs[0].handle);

            AgentTaskPermissionResult result;
            result.decision = AgentTaskPermissionDecision::kAllowed;
            result.allowed_read_tabs.insert(tab_handle);
            std::move(callback).Run(std::move(result));
          }));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(R"('c1', {
                          title: 'Book flight',
                          permissions: {allowedWriteTabs: [%d]}
                        })",
                                                       tab_id)));
  EXPECT_TRUE(prompt_called);

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_write_tabs,
      IsEmpty());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_read_tabs,
      ElementsAre(tab_handle));
}

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       StartTaskHonorsPerTabAccessDowngradeInDialog) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  content::WebContents* tab_contents = GetActiveWebContents();
  ASSERT_NE(nullptr, tab_contents);
  const int tab_id = extensions::ExtensionTabUtil::GetTabId(tab_contents);
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(tab_contents);
  ASSERT_NE(nullptr, tab);
  const tabs::TabHandle tab_handle = tab->GetHandle();

  bool dialog_shown = false;
  auto observer = ObserveNextPermissionDialog(
      DialogAction::kAccept, &dialog_shown, /*dialog_text=*/nullptr,
      base::BindOnce([](views::Widget* widget) {
        std::vector<views::Combobox*> comboboxes;
        CollectComboboxes(widget->GetRootView(), comboboxes);
        ASSERT_EQ(1u, comboboxes.size());
        // Downgrade from Read & write (1) to Read only (0).
        EXPECT_EQ(1u, comboboxes[0]->GetSelectedIndex());
        comboboxes[0]->SetSelectedRow(0u);
      }));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    base::StringPrintf(R"('c1', {
                          title: 'Book flight',
                          permissions: {allowedWriteTabs: [%d]}
                        })",
                                                       tab_id)));
  EXPECT_TRUE(dialog_shown);

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_write_tabs,
      IsEmpty());
  EXPECT_THAT(
      agent->conversations[0].active_task->permissions.allowed_read_tabs,
      ElementsAre(tab_handle));
}

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       EmptyPermissionsAutoApproveWithoutPrompt) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Trip', status: 'ongoing', lastActivityTime: 1000}
  ])"));

  bool prompt_called = false;
  auto override_prompt =
      SetPermissionPromptCallbackForTesting(base::BindLambdaForTesting(
          [&prompt_called](AgentTaskPermissionRequest request,
                           AgentTaskPermissionCallback callback) {
            prompt_called = true;
            AgentTaskPermissionResult result;
            result.decision = AgentTaskPermissionDecision::kAllowed;
            std::move(callback).Run(std::move(result));
          }));

  // Starting a task with no permissions auto-approves without prompting.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask",
                                    "'c1', {title: 'Book flight'}"));
  EXPECT_FALSE(prompt_called);

  const Agent* agent = GetAgent(extension->id());
  ASSERT_NE(nullptr, agent);
  ASSERT_EQ(1u, agent->conversations.size());
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_EQ(u"Book flight", agent->conversations[0].active_task->title);
  EXPECT_TRUE(agent->conversations[0].active_task->permissions.IsEmpty());

  // Granting a non-empty permission still prompts.
  EXPECT_EQ("ok", CallAgentFunction(
                      extension->id(), "setTaskPermissions",
                      "'c1', {allowedOrigins: ['https://example.com']}"));
  EXPECT_TRUE(prompt_called);
  EXPECT_THAT(agent->conversations[0].active_task->permissions.allowed_origins,
              ElementsAre(url::Origin::Create(GURL("https://example.com"))));

  // Clearing permissions via setTaskPermissions auto-approves without
  // prompting.
  prompt_called = false;
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions",
                                    "'c1', {}"));
  EXPECT_FALSE(prompt_called);
  EXPECT_TRUE(agent->conversations[0].active_task->permissions.IsEmpty());
}

}  // namespace
}  // namespace agents
