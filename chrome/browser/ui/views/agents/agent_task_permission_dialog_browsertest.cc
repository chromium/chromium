// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/extensions/api/side_panel/side_panel_api.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/tab_interface.h"
#include "components/version_info/channel.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_function.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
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
using ::testing::Not;
using ::testing::UnorderedElementsAre;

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

IN_PROC_BROWSER_TEST_F(AgentTaskPermissionDialogBrowserTest,
                       OriginPromptingSkippingAndProvenanceCarryover) {
  const extensions::Extension* extension = LoadAgentExtension();
  ASSERT_TRUE(extension);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_TRUE(prefs::AddAlwaysAllowedOrigin(
      profile()->GetPrefs(),
      url::Origin::Create(GURL("https://always-allowed.example"))));

  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setConversations", R"([
    {id: 'c1', title: 'Origin prompt test', status: 'ongoing',
     lastActivityTime: 1000}
  ])"));

  auto get_allowed_origins = [&]() {
    return ExecuteScriptInBackgroundPage(extension->id(), R"(
      (async () => {
        try {
          const origins = await chrome.agent.getTaskAllowedOrigins('c1');
          chrome.test.sendScriptResult(
              origins.map(entry => `${entry.origin}=${entry.grantedBy}`)
                  .join(','));
        } catch (error) {
          chrome.test.sendScriptResult('error:' + (error.message || error));
        }
      })();
    )");
  };

  int prompt_count = 0;
  std::vector<url::Origin> last_prompted_origins;
  AgentTaskPermissionDecision next_decision =
      AgentTaskPermissionDecision::kAllowed;
  auto override_prompt = SetPermissionPromptCallbackForTesting(
      base::BindLambdaForTesting([&](AgentTaskPermissionRequest request,
                                     AgentTaskPermissionCallback callback) {
        ++prompt_count;
        last_prompted_origins = request.allowed_origins;
        AgentTaskPermissionResult result;
        result.decision = next_decision;
        std::move(callback).Run(std::move(result));
      }));

  // 1) Starting a task requesting only an always-allowed origin skips the
  // prompt and records `user` provenance.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {
      title: 'Browse',
      permissions: {allowedOrigins: ['https://always-allowed.example']}
    }
  )"));
  EXPECT_EQ(0, prompt_count);
  EXPECT_EQ("https://always-allowed.example=user", get_allowed_origins());

  // 2) Adding a new origin via setTaskPermissions prompts ONLY for the new
  // origin (skipping always-allowed) and records `user` provenance on approval.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions", R"(
    'c1', {
      allowedOrigins: [
        'https://always-allowed.example',
        'https://prompted.example'
      ]
    }
  )"));
  EXPECT_EQ(1, prompt_count);
  EXPECT_THAT(
      last_prompted_origins,
      ElementsAre(url::Origin::Create(GURL("https://prompted.example"))));
  EXPECT_EQ("https://always-allowed.example=user,https://prompted.example=user",
            get_allowed_origins());

  // 3) Grant non-user task origins and verify setTaskPermissions carries over
  // their sources on both promptless updates and prompted updates.
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      extension->id(), "c1",
      url::Origin::Create(GURL("https://agent-granted.example")),
      OriginPermissionSource::kAgent));
  ASSERT_TRUE(service->GrantTaskOriginPermission(
      extension->id(), "c1",
      url::Origin::Create(GURL("https://chrome-granted.example")),
      OriginPermissionSource::kChrome));

  // Promptless setTaskPermissions keeping existing origins preserves sources.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions", R"(
    'c1', {
      allowedOrigins: [
        'https://always-allowed.example',
        'https://prompted.example',
        'https://agent-granted.example',
        'https://chrome-granted.example'
      ]
    }
  )"));
  EXPECT_EQ(1, prompt_count);
  EXPECT_EQ(
      "https://agent-granted.example=agent,"
      "https://always-allowed.example=user,"
      "https://chrome-granted.example=chrome,"
      "https://prompted.example=user",
      get_allowed_origins());

  // Prompted setTaskPermissions keeping existing origins + adding a new origin
  // prompts only for the new origin, preserves existing sources, and marks the
  // newly approved origin as `user`.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "setTaskPermissions", R"(
    'c1', {
      allowedOrigins: [
        'https://always-allowed.example',
        'https://prompted.example',
        'https://agent-granted.example',
        'https://chrome-granted.example',
        'https://prompted-2.example'
      ]
    }
  )"));
  EXPECT_EQ(2, prompt_count);
  EXPECT_THAT(
      last_prompted_origins,
      ElementsAre(url::Origin::Create(GURL("https://prompted-2.example"))));
  EXPECT_EQ(
      "https://agent-granted.example=agent,"
      "https://always-allowed.example=user,"
      "https://chrome-granted.example=chrome,"
      "https://prompted-2.example=user,"
      "https://prompted.example=user",
      get_allowed_origins());

  // Denying a prompt rejects the update and preserves existing origins/sources.
  next_decision = AgentTaskPermissionDecision::kDenied;
  EXPECT_EQ("Permission denied.",
            CallAgentFunction(extension->id(), "setTaskPermissions", R"(
    'c1', {
      allowedOrigins: [
        'https://always-allowed.example',
        'https://denied.example'
      ]
    }
  )"));
  EXPECT_EQ(3, prompt_count);
  EXPECT_THAT(last_prompted_origins,
              ElementsAre(url::Origin::Create(GURL("https://denied.example"))));
  EXPECT_EQ(
      "https://agent-granted.example=agent,"
      "https://always-allowed.example=user,"
      "https://chrome-granted.example=chrome,"
      "https://prompted-2.example=user,"
      "https://prompted.example=user",
      get_allowed_origins());

  // 4) Starting a fresh task with both an always-allowed origin and a new
  // origin prompts only for the new origin and assigns `user` to both.
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "stopTask", "'c1'"));
  next_decision = AgentTaskPermissionDecision::kAllowed;
  EXPECT_EQ("ok", CallAgentFunction(extension->id(), "startTask", R"(
    'c1', {
      title: 'Fresh task',
      permissions: {
        allowedOrigins: [
          'https://always-allowed.example',
          'https://fresh-prompted.example'
        ]
      }
    }
  )"));
  EXPECT_EQ(4, prompt_count);
  EXPECT_THAT(
      last_prompted_origins,
      ElementsAre(url::Origin::Create(GURL("https://fresh-prompted.example"))));
  EXPECT_EQ(
      "https://always-allowed.example=user,"
      "https://fresh-prompted.example=user",
      get_allowed_origins());
}

class AgentSidePanelPermissionBrowserTest
    : public AgentTaskPermissionDialogBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    AgentTaskPermissionDialogBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    SidePanelUI::From(browser())->DisableAnimationsForTesting();
  }

  const extensions::Extension* LoadAgent(bool with_default_path = false,
                                         bool allow_in_incognito = false) {
    auto dir = std::make_unique<extensions::TestExtensionDir>();
    dir->WriteManifest(base::StringPrintf(
        R"({"name": "Agent", "manifest_version": 3, "version": "0.1",
            "permissions": ["sidePanel"],
            "background": {"service_worker": "background.js"},
            "agent": {}%s})",
        with_default_path ? R"(, "side_panel": {"default_path": "panel.html"})"
                          : ""));
    dir->WriteFile(FILE_PATH_LITERAL("background.js"), "");
    dir->WriteFile(FILE_PATH_LITERAL("panel.html"), "<!doctype html>panel");
    const extensions::Extension* ext = LoadExtension(
        dir->UnpackedPath(), {.allow_in_incognito = allow_in_incognito});
    dirs_.push_back(std::move(dir));
    if (ext) {
      EXPECT_EQ("ok", CallAgentFunction(
                          ext->id(), "setConversations",
                          "[{id: 'c1', title: 'Trip', status: 'ongoing', "
                          "lastActivityTime: 1000}]"));
    }
    return ext;
  }

  void RunSidePanelFunction(scoped_refptr<ExtensionFunction> fn,
                            const extensions::Extension& ext,
                            const std::string& args_json) {
    fn->set_extension(&ext);
    fn->set_user_gesture(true);
    ASSERT_TRUE(
        extensions::api_test_utils::RunFunction(fn, args_json, profile()))
        << fn->GetError();
  }

  void OpenContextualPanel(const extensions::Extension& ext, int tab_id) {
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelSetOptionsFunction>(), ext,
        base::StringPrintf(
            R"([{"tabId":%d,"path":"panel.html","enabled":true}])", tab_id)));
    ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
        base::MakeRefCounted<extensions::SidePanelOpenFunction>(), ext,
        base::StringPrintf(R"([{"tabId":%d}])", tab_id)));
    ASSERT_TRUE(IsPanelShowing(ext, /*for_tab=*/true));
  }

  bool IsPanelShowing(const extensions::Extension& ext, bool for_tab) {
    return SidePanelUI::From(browser())->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kExtension, ext.id()), for_tab);
  }

  void ClosePanel() {
    SidePanelUI::From(browser())->Close(
        SidePanelEntryHideReason::kSidePanelClosed,
        /*suppress_animations=*/true);
  }

  tabs::TabInterface* OpenTab(const GURL& url) {
    content::RenderFrameHost* rfh = NavigateToURLInNewTab(url);
    return rfh ? tabs::TabInterface::GetFromContents(
                     content::WebContents::FromRenderFrameHost(rfh))
               : nullptr;
  }

  void ActivateTab(tabs::TabInterface* tab) {
    TabStripModel* tab_strip = browser()->GetTabStripModel();
    tab_strip->ActivateTabAt(tab_strip->GetIndexOfTab(tab));
  }

  static int TabId(tabs::TabInterface* tab) {
    return extensions::ExtensionTabUtil::GetTabId(tab->GetContents());
  }

  base::Value StartTask(const extensions::ExtensionId& id,
                        const std::string& perms_js) {
    return CallAgentFunction(
        id, "startTask",
        base::StringPrintf("'c1', {title: 'Task', permissions: %s}",
                           perms_js.c_str()));
  }

  base::Value SetPermissions(const extensions::ExtensionId& id,
                             const std::string& perms_js) {
    return CallAgentFunction(id, "setTaskPermissions", "'c1', " + perms_js);
  }

  const std::optional<Agent::Conversation::Task>& ActiveTask(
      const extensions::ExtensionId& id) {
    return GetAgent(id)->conversations[0].active_task;
  }

  base::AutoReset<AgentTaskPermissionPromptCallback> DenyPrompts(
      int* count,
      std::optional<AgentTaskPermissionRequest>* captured = nullptr) {
    return SetPermissionPromptCallbackForTesting(base::BindLambdaForTesting(
        [count, captured](AgentTaskPermissionRequest request,
                          AgentTaskPermissionCallback callback) {
          ++(*count);
          if (captured) {
            *captured = std::move(request);
          }
          AgentTaskPermissionResult result;
          result.decision = AgentTaskPermissionDecision::kDenied;
          std::move(callback).Run(std::move(result));
        }));
  }

  std::vector<std::unique_ptr<extensions::TestExtensionDir>> dirs_;
};

// Verifies that requests for the active tab showing the agent's tab-scoped side
// panel skip the prompt, while allowedOrigins still prompts.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       AutoApprovesActiveTab) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const url::Origin origin_a = url::Origin::Create(url_a);

  tabs::TabInterface* tab =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), url_a));
  const int tab_id = TabId(tab);
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent, tab_id));

  int prompts = 0;
  std::optional<AgentTaskPermissionRequest> captured;
  auto deny = DenyPrompts(&prompts, &captured);

  // Read-only stays read-only.
  EXPECT_EQ("ok",
            StartTask(agent->id(),
                      base::StringPrintf("{allowedReadTabs: [%d]}", tab_id)));
  ASSERT_TRUE(ActiveTask(agent->id()).has_value());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              ElementsAre(tab->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              IsEmpty());

  // Write access skips the prompt in both APIs.
  EXPECT_EQ("ok", SetPermissions(
                      agent->id(),
                      base::StringPrintf(
                          "{allowedReadTabs: [%d], allowedWriteTabs: [%d]}",
                          tab_id, tab_id)));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab->GetHandle()));

  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));
  EXPECT_EQ("ok",
            StartTask(agent->id(),
                      base::StringPrintf("{allowedWriteTabs: [%d]}", tab_id)));
  EXPECT_EQ(0, prompts);

  // allowedOrigins still prompts, even for the active tab's own origin.
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));
  EXPECT_EQ("Permission denied.",
            StartTask(agent->id(), base::StringPrintf(
                                       "{allowedWriteTabs: [%d], "
                                       "allowedOrigins: ['%s']}",
                                       tab_id, origin_a.Serialize().c_str())));
  EXPECT_EQ(1, prompts);
  ASSERT_TRUE(captured.has_value());
  EXPECT_THAT(captured->write_tabs, IsEmpty());
  EXPECT_THAT(captured->allowed_origins, ElementsAre(origin_a));
}

// Verifies that the prompt is still shown for window-scoped or closed panels,
// inactive or other-window tabs, other agents, and non-HTTP(S) or opaque pages.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       PromptsWhenTabDoesNotQualify) {
  const extensions::Extension* agent1 = LoadAgent(/*with_default_path=*/true);
  const extensions::Extension* agent2 = LoadAgent();
  ASSERT_TRUE(agent1);
  ASSERT_TRUE(agent2);

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 =
      OpenTab(embedded_test_server()->GetURL("b.test", "/title1.html"));
  ASSERT_TRUE(tab2);

  BrowserWindowInterface* other_browser = CreateBrowser(profile());
  tabs::TabInterface* tab3 = other_browser->GetActiveTabInterface();
  ASSERT_TRUE(content::NavigateToURL(
      tab3->GetContents(),
      embedded_test_server()->GetURL("c.test", "/title1.html")));
  ActivateTab(tab1);

  int prompts = 0;
  auto deny = DenyPrompts(&prompts);
  auto expect_prompted = [&](const extensions::Extension* agent,
                             tabs::TabInterface* tab) {
    const int before = prompts;
    EXPECT_EQ(
        "Permission denied.",
        StartTask(agent->id(),
                  base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab))));
    EXPECT_EQ(before + 1, prompts);
  };

  // Window-scoped panel.
  ASSERT_NO_FATAL_FAILURE(RunSidePanelFunction(
      base::MakeRefCounted<extensions::SidePanelOpenFunction>(), *agent1,
      base::StringPrintf(
          R"([{"windowId":%d}])",
          extensions::ExtensionTabUtil::GetWindowId(browser()))));
  ASSERT_TRUE(IsPanelShowing(*agent1, /*for_tab=*/false));
  expect_prompted(agent1, tab1);

  // Background tab, other window, and another agent.
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent1, TabId(tab1)));
  expect_prompted(agent1, tab2);
  expect_prompted(agent1, tab3);
  expect_prompted(agent2, tab1);

  // Switching to tab2 falls back to the window-scoped panel.
  ActivateTab(tab2);
  ASSERT_TRUE(IsPanelShowing(*agent1, /*for_tab=*/false));
  expect_prompted(agent1, tab2);
  expect_prompted(agent1, tab1);

  // Switching back restores tab1's tab-scoped panel.
  ActivateTab(tab1);
  ASSERT_TRUE(IsPanelShowing(*agent1, /*for_tab=*/true));
  const int before = prompts;
  EXPECT_EQ("ok", StartTask(agent1->id(),
                            base::StringPrintf("{allowedWriteTabs: [%d]}",
                                               TabId(tab1))));
  EXPECT_EQ(before, prompts);
  EXPECT_EQ("ok", CallAgentFunction(agent1->id(), "stopTask", "'c1'"));

  // Non-HTTP(S) and opaque-origin pages.
  ASSERT_TRUE(
      content::NavigateToURL(tab1->GetContents(), GURL("chrome://version/")));
  expect_prompted(agent1, tab1);

  ASSERT_TRUE(content::NavigateToURL(
      tab1->GetContents(),
      embedded_test_server()->GetURL(
          "a.test", "/set-header?Content-Security-Policy: sandbox")));
  ASSERT_TRUE(tab1->GetContents()
                  ->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
  ASSERT_TRUE(IsPanelShowing(*agent1, /*for_tab=*/true));
  expect_prompted(agent1, tab1);

  // Closed panel.
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  ClosePanel();
  expect_prompted(agent1, tab1);
}

// Verifies that mixed requests prompt only for non-qualifying permissions and
// merge skipped tabs back on approval.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       MixedRequestPromptsForDeltaAndMerges) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");
  const GURL url_c = embedded_test_server()->GetURL("c.test", "/title1.html");
  const url::Origin origin_b = url::Origin::Create(url_b);
  const url::Origin origin_c = url::Origin::Create(url_c);

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  ASSERT_TRUE(tab2);
  ActivateTab(tab1);
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent, TabId(tab1)));

  const std::string mixed = base::StringPrintf(
      "{allowedReadTabs: [%d], allowedWriteTabs: [%d, %d], "
      "allowedOrigins: ['%s']}",
      TabId(tab1), TabId(tab1), TabId(tab2), origin_b.Serialize().c_str());

  // Prompting omits tab1 and leaves no active task on denial.
  {
    int prompts = 0;
    std::optional<AgentTaskPermissionRequest> captured;
    auto deny = DenyPrompts(&prompts, &captured);
    EXPECT_EQ("Permission denied.", StartTask(agent->id(), mixed));
    EXPECT_EQ(1, prompts);
    ASSERT_TRUE(captured.has_value());
    EXPECT_THAT(captured->read_tabs, IsEmpty());
    ASSERT_EQ(1u, captured->write_tabs.size());
    EXPECT_EQ(tab2->GetHandle(), captured->write_tabs[0].handle);
    EXPECT_THAT(captured->allowed_origins, ElementsAre(origin_b));
    EXPECT_EQ(std::nullopt, ActiveTask(agent->id()));
  }

  // Allowing with tab2 downgraded to read-only merges tab1 back as write.
  {
    auto allow =
        SetPermissionPromptCallbackForTesting(base::BindLambdaForTesting(
            [tab2](AgentTaskPermissionRequest, AgentTaskPermissionCallback cb) {
              AgentTaskPermissionResult result;
              result.decision = AgentTaskPermissionDecision::kAllowed;
              result.allowed_read_tabs.insert(tab2->GetHandle());
              std::move(cb).Run(std::move(result));
            }));
    EXPECT_EQ("ok", StartTask(agent->id(), mixed));
  }
  ASSERT_TRUE(ActiveTask(agent->id()).has_value());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab1->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              ElementsAre(tab2->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              ElementsAre(origin_b));

  // The real dialog omits tab1 when prompting for a new origin.
  {
    bool shown = false;
    std::string text;
    auto observer =
        ObserveNextPermissionDialog(DialogAction::kAccept, &shown, &text);
    EXPECT_EQ("ok",
              SetPermissions(agent->id(),
                             base::StringPrintf("{allowedWriteTabs: [%d], "
                                                "allowedOrigins: ['%s']}",
                                                TabId(tab1),
                                                origin_c.Serialize().c_str())));
    EXPECT_TRUE(shown);
    EXPECT_THAT(text, HasSubstr("c.test"));
    EXPECT_THAT(text, Not(HasSubstr("a.test")));
  }
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab1->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              IsEmpty());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              ElementsAre(origin_c));

  // Denying a mixed update (upgrading tab2 from persisted read to write) leaves
  // existing permissions unchanged.
  {
    int prompts = 0;
    auto deny = DenyPrompts(&prompts);
    EXPECT_EQ("Permission denied.",
              SetPermissions(agent->id(),
                             base::StringPrintf("{allowedWriteTabs: [%d, %d]}",
                                                TabId(tab1), TabId(tab2))));
    EXPECT_EQ(1, prompts);
    EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
                ElementsAre(origin_c));
  }
}

// Verifies that skipped tabs are re-checked when an async prompt resolves,
// while prompted tabs the user left unchecked stay excluded.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       RechecksSkippedPermissionsOnResolve) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");
  const url::Origin origin_b = url::Origin::Create(url_b);

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  ASSERT_TRUE(tab2);
  ActivateTab(tab1);
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent, TabId(tab1)));

  base::test::TestFuture<AgentTaskPermissionRequest,
                         AgentTaskPermissionCallback>
      prompt_future;
  auto override_prompt = SetPermissionPromptCallbackForTesting(
      prompt_future.GetRepeatingCallback());

  auto run_and_allow = [&](const char* fn, const std::string& args,
                           auto&& while_open) {
    ExtensionTestMessageListener listener;
    ASSERT_TRUE(ExecuteScriptInBackgroundPageNoWait(
        agent->id(),
        base::StringPrintf(
            "chrome.agent.%s(%s).then(() => chrome.test.sendMessage('ok'), "
            "e => chrome.test.sendMessage(e.message));",
            fn, args.c_str())));
    auto [request, callback] = prompt_future.Take();
    while_open(request);
    AgentTaskPermissionResult result;
    result.decision = AgentTaskPermissionDecision::kAllowed;
    std::move(callback).Run(std::move(result));
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ("ok", listener.message());
  };

  const std::string tab1_and_origin =
      base::StringPrintf("{allowedWriteTabs: [%d], allowedOrigins: ['%s']}",
                         TabId(tab1), origin_b.Serialize().c_str());

  // Closing the panel drops the skipped tab.
  ASSERT_NO_FATAL_FAILURE(run_and_allow(
      "startTask",
      "'c1', {title: 'Task', permissions: " + tab1_and_origin + "}",
      [&](const AgentTaskPermissionRequest& request) {
        EXPECT_THAT(request.write_tabs, IsEmpty());
        EXPECT_THAT(request.allowed_origins, ElementsAre(origin_b));
        ClosePanel();
      }));
  ASSERT_TRUE(ActiveTask(agent->id()).has_value());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              IsEmpty());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              ElementsAre(origin_b));

  // Navigating to a non-HTTP(S) page while the prompt is open drops the tab.
  const url::Origin origin_c =
      url::Origin::Create(embedded_test_server()->GetURL("c.test", "/"));
  ASSERT_NO_FATAL_FAILURE(OpenContextualPanel(*agent, TabId(tab1)));
  ASSERT_NO_FATAL_FAILURE(run_and_allow(
      "setTaskPermissions",
      base::StringPrintf("'c1', {allowedWriteTabs: [%d], "
                         "allowedOrigins: ['%s']}",
                         TabId(tab1), origin_c.Serialize().c_str()),
      [&](const AgentTaskPermissionRequest& request) {
        EXPECT_THAT(request.write_tabs, IsEmpty());
        EXPECT_THAT(request.allowed_origins, ElementsAre(origin_c));
        ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(),
                                           GURL("chrome://version/")));
      }));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              IsEmpty());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              ElementsAre(origin_c));

  // A prompted tab the user leaves unchecked stays excluded even if its side
  // panel opens before the prompt resolves.
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));
  ASSERT_NO_FATAL_FAILURE(
      run_and_allow("startTask",
                    base::StringPrintf("'c1', {title: 'Task', permissions: "
                                       "{allowedWriteTabs: [%d, %d]}}",
                                       TabId(tab1), TabId(tab2)),
                    [&](const AgentTaskPermissionRequest&) {
                      ActivateTab(tab2);
                      OpenContextualPanel(*agent, TabId(tab2));
                    }));
  ASSERT_TRUE(ActiveTask(agent->id()).has_value());
  EXPECT_TRUE(ActiveTask(agent->id())->permissions.IsEmpty());
}

// Verifies that `setTaskPermissions()` re-checks live task permissions and tab
// liveness when an async prompt resolves, so revoked or closed grants are not
// restored and a stopped task fails.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       SetTaskPermissionsRechecksExistingGrantsOnResolve) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");
  const GURL url_c = embedded_test_server()->GetURL("c.test", "/title1.html");
  const url::Origin origin_a = url::Origin::Create(url_a);
  const url::Origin origin_b = url::Origin::Create(url_b);
  const url::Origin origin_c = url::Origin::Create(url_c);

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  tabs::TabInterface* tab3 = OpenTab(url_c);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(tab3);
  const tabs::TabHandle tab2_handle = tab2->GetHandle();
  const tabs::TabHandle tab3_handle = tab3->GetHandle();

  service->SetAutoApprovePermissions(true);
  EXPECT_EQ("ok", StartTask(agent->id(),
                            base::StringPrintf(
                                "{allowedWriteTabs: [%d, %d], allowedReadTabs: "
                                "[%d], allowedOrigins: ['%s', '%s']}",
                                TabId(tab1), TabId(tab3), TabId(tab2),
                                origin_a.Serialize().c_str(),
                                origin_b.Serialize().c_str())));
  service->SetAutoApprovePermissions(false);

  base::test::TestFuture<AgentTaskPermissionRequest,
                         AgentTaskPermissionCallback>
      prompt_future;
  auto override_prompt = SetPermissionPromptCallbackForTesting(
      prompt_future.GetRepeatingCallback());

  auto run_and_allow = [&](const std::string& perms_js, auto&& while_open,
                           const std::string& expected) {
    ExtensionTestMessageListener listener;
    ASSERT_TRUE(ExecuteScriptInBackgroundPageNoWait(
        agent->id(),
        base::StringPrintf("chrome.agent.setTaskPermissions('c1', %s).then("
                           "() => chrome.test.sendMessage('ok'), "
                           "e => chrome.test.sendMessage(e.message));",
                           perms_js.c_str())));
    auto [request, callback] = prompt_future.Take();
    while_open(request);
    AgentTaskPermissionResult result;
    result.decision = AgentTaskPermissionDecision::kAllowed;
    std::move(callback).Run(std::move(result));
    ASSERT_TRUE(listener.WaitUntilSatisfied());
    EXPECT_EQ(expected, listener.message());
  };

  // Revoke `tab1` and `origin_a` and close `tab3` while the prompt for
  // `origin_c` is open.
  ASSERT_NO_FATAL_FAILURE(run_and_allow(
      base::StringPrintf(
          "{allowedWriteTabs: [%d, %d], allowedReadTabs: [%d], "
          "allowedOrigins: ['%s', '%s', '%s']}",
          TabId(tab1), TabId(tab3), TabId(tab2), origin_a.Serialize().c_str(),
          origin_b.Serialize().c_str(), origin_c.Serialize().c_str()),
      [&](const AgentTaskPermissionRequest& request) {
        EXPECT_THAT(request.write_tabs, IsEmpty());
        EXPECT_THAT(request.read_tabs, IsEmpty());
        EXPECT_THAT(request.allowed_origins, ElementsAre(origin_c));

        Agent::Conversation::Permissions narrowed;
        narrowed.allowed_write_tabs = {tab3_handle};
        narrowed.allowed_read_tabs = {tab2_handle};
        narrowed.allowed_origins = {origin_b};
        ASSERT_TRUE(service->UpdateTaskPermissions(agent->id(), "c1",
                                                   std::move(narrowed)));

        std::exchange(tab3, nullptr)->Close();
        ASSERT_EQ(nullptr, tab3_handle.Get());
      },
      "ok"));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              IsEmpty());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              ElementsAre(tab2_handle));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              UnorderedElementsAre(origin_b, origin_c));

  // Stopping the task while the prompt is open rejects the update.
  ASSERT_NO_FATAL_FAILURE(run_and_allow(
      base::StringPrintf("{allowedOrigins: ['%s']}",
                         origin_a.Serialize().c_str()),
      [&](const AgentTaskPermissionRequest&) {
        ASSERT_TRUE(service->StopTask(agent->id(), "c1"));
      },
      "Conversation has no active task: c1."));
  EXPECT_EQ(std::nullopt, ActiveTask(agent->id()));
}

class AgentCreatedTabPermissionBrowserTest
    : public AgentSidePanelPermissionBrowserTest {
 protected:
  tabs::TabInterface* CreateTabViaApi(const extensions::Extension& ext,
                                      const std::string& props_json,
                                      bool include_incognito = false) {
    auto fn = base::MakeRefCounted<extensions::TabsCreateFunction>();
    fn->set_extension(&ext);
    fn->set_has_callback(true);
    std::optional<base::Value> result =
        extensions::api_test_utils::RunFunctionAndReturnSingleResult(
            fn, "[" + props_json + "]", profile(),
            include_incognito
                ? extensions::api_test_utils::FunctionMode::kIncognito
                : extensions::api_test_utils::FunctionMode::kNone);
    if (!result || !result->is_dict()) {
      ADD_FAILURE() << "tabs.create failed: " << fn->GetError();
      return nullptr;
    }
    std::optional<int> tab_id = result->GetDict().FindInt("id");
    if (!tab_id) {
      ADD_FAILURE() << "tabs.create returned no id";
      return nullptr;
    }
    content::WebContents* contents = nullptr;
    if (!extensions::ExtensionTabUtil::GetTabById(
            *tab_id, profile(), include_incognito, &contents)) {
      ADD_FAILURE() << "GetTabById failed for " << *tab_id;
      return nullptr;
    }
    return tabs::TabInterface::MaybeGetFromContents(contents);
  }

  void UpdateTabUrlViaApi(const extensions::Extension& ext,
                          int tab_id,
                          const GURL& url) {
    auto fn = base::MakeRefCounted<extensions::TabsUpdateFunction>();
    fn->set_extension(&ext);
    ASSERT_TRUE(extensions::api_test_utils::RunFunction(
        fn,
        base::StringPrintf(R"([%d, {"url": "%s"}])", tab_id,
                           url.spec().c_str()),
        profile()))
        << fn->GetError();
  }
};

// Verifies that a background `about:blank` tab opened via `chrome.tabs.create`
// skips the permission prompt immediately, after commit, and after navigating
// via `chrome.tabs.update`.
IN_PROC_BROWSER_TEST_F(AgentCreatedTabPermissionBrowserTest,
                       AutoApprovesAboutBlankTab) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  int prompts = 0;
  auto deny = DenyPrompts(&prompts);

  base::Value created_tab_id = ExecuteScriptInBackgroundPage(agent->id(), R"(
        (async () => {
          try {
            const tab = await chrome.tabs.create(
                {url: 'about:blank', active: false});
            await chrome.agent.startTask('c1', {
              title: 'Task',
              permissions: {allowedWriteTabs: [tab.id]},
            });
            chrome.test.sendScriptResult(tab.id);
          } catch (error) {
            chrome.test.sendScriptResult(error.message);
          }
        })();
      )");
  ASSERT_TRUE(created_tab_id.is_int()) << created_tab_id;
  const int tab_id = created_tab_id.GetInt();

  content::WebContents* contents = nullptr;
  ASSERT_TRUE(extensions::ExtensionTabUtil::GetTabById(
      tab_id, profile(), /*include_incognito=*/false, &contents));
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(contents);
  EXPECT_FALSE(tab->IsActivated());
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent->id(), tab->GetHandle()));
  ASSERT_TRUE(ActiveTask(agent->id()).has_value());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab->GetHandle()));

  ASSERT_TRUE(content::WaitForLoadStop(contents));
  EXPECT_TRUE(
      contents->GetPrimaryMainFrame()->GetLastCommittedURL().IsAboutBlank());
  // Clear first so `setTaskPermissions` exercises implicit authorization rather
  // than the already-granted fast path.
  EXPECT_EQ("ok", SetPermissions(agent->id(), "{}"));
  EXPECT_EQ("ok", SetPermissions(
                      agent->id(),
                      base::StringPrintf("{allowedWriteTabs: [%d]}", tab_id)));

  // `chrome.tabs.update` preserves the agent-created marker.
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  ASSERT_NO_FATAL_FAILURE(UpdateTabUrlViaApi(*agent, tab_id, url_a));
  ASSERT_TRUE(content::WaitForLoadStop(contents));
  EXPECT_EQ(url_a, contents->GetLastCommittedURL());
  EXPECT_TRUE(service->IsTabCreatedByAgent(agent->id(), tab->GetHandle()));
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));
  EXPECT_EQ("ok",
            StartTask(agent->id(),
                      base::StringPrintf("{allowedWriteTabs: [%d]}", tab_id)));
  EXPECT_EQ(0, prompts);
}

// Verifies that HTTP(S) tabs, omitted-URL (`chrome://newtab/`) tabs,
// user-opened `about:blank` tabs, and incognito tabs from a spanning agent are
// not recorded.
IN_PROC_BROWSER_TEST_F(AgentCreatedTabPermissionBrowserTest,
                       SkipsNonBlankAndIncognitoTabs) {
  const extensions::Extension* agent =
      LoadAgent(/*with_default_path=*/false, /*allow_in_incognito=*/true);
  ASSERT_TRUE(agent);
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  int prompts = 0;
  auto deny = DenyPrompts(&prompts);
  auto expect_not_recorded_and_prompted = [&](tabs::TabInterface* tab) {
    ASSERT_TRUE(tab);
    EXPECT_FALSE(service->IsTabCreatedByAgent(agent->id(), tab->GetHandle()));
    const int before = prompts;
    EXPECT_EQ(
        "Permission denied.",
        StartTask(agent->id(),
                  base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab))));
    EXPECT_EQ(before + 1, prompts);
  };

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  expect_not_recorded_and_prompted(CreateTabViaApi(
      *agent, base::StringPrintf(R"({"url": "%s", "active": false})",
                                 url_a.spec().c_str())));
  expect_not_recorded_and_prompted(
      CreateTabViaApi(*agent, R"({"active": false})"));
  expect_not_recorded_and_prompted(OpenTab(GURL("about:blank")));

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  tabs::TabInterface* incognito_blank = CreateTabViaApi(
      *agent,
      base::StringPrintf(
          R"({"url": "about:blank", "windowId": %d})",
          extensions::ExtensionTabUtil::GetWindowId(incognito_browser)),
      /*include_incognito=*/true);
  ASSERT_TRUE(incognito_blank);
  EXPECT_FALSE(
      service->IsTabCreatedByAgent(agent->id(), incognito_blank->GetHandle()));
}

// Verifies that an agent-created tab on the initial empty document (before
// `about:blank` commits) is authorized until a non-blank navigation is pending.
IN_PROC_BROWSER_TEST_F(AgentCreatedTabPermissionBrowserTest,
                       UncommittedInitialBlankNavigation) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  auto owned_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  content::WebContents* contents = owned_contents.get();
  browser()->GetTabStripModel()->AppendWebContents(std::move(owned_contents),
                                                   /*foreground=*/false);
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(contents);
  service->RecordAgentCreatedTab(agent->id(), tab->GetHandle());

  ASSERT_TRUE(
      contents->GetPrimaryMainFrame()->GetLastCommittedURL().is_empty());
  ASSERT_TRUE(contents->GetController().IsInitialBlankNavigation());
  ASSERT_EQ(nullptr, contents->GetController().GetPendingEntry());

  int prompts = 0;
  auto deny = DenyPrompts(&prompts);
  const std::string write_tab =
      base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab));

  EXPECT_EQ("ok", StartTask(agent->id(), write_tab));
  EXPECT_EQ(0, prompts);
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  content::TestNavigationManager nav_manager(contents, url_a);
  ASSERT_NO_FATAL_FAILURE(UpdateTabUrlViaApi(*agent, TabId(tab), url_a));
  ASSERT_TRUE(nav_manager.WaitForRequestStart());
  ASSERT_TRUE(
      contents->GetPrimaryMainFrame()->GetLastCommittedURL().is_empty());
  ASSERT_NE(nullptr, contents->GetController().GetPendingEntry());

  EXPECT_EQ("Permission denied.", StartTask(agent->id(), write_tab));
  EXPECT_EQ(1, prompts);

  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  EXPECT_EQ("ok", StartTask(agent->id(), write_tab));
  EXPECT_EQ(1, prompts);
}

// Verifies that `setTaskPermissions()` prompts only for newly added permissions
// and read-to-write upgrades, while preserving removals, write-to-read
// downgrades, and unchecked upgrade prompts.
IN_PROC_BROWSER_TEST_F(AgentCreatedTabPermissionBrowserTest,
                       SetTaskPermissionsPromptsOnlyForDelta) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");
  const GURL url_c = embedded_test_server()->GetURL("c.test", "/title1.html");
  const url::Origin origin_a = url::Origin::Create(url_a);
  const url::Origin origin_b = url::Origin::Create(url_b);

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  tabs::TabInterface* tab3 = OpenTab(url_c);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(tab3);

  service->SetAutoApprovePermissions(true);
  EXPECT_EQ("ok", StartTask(agent->id(),
                            base::StringPrintf(
                                "{allowedWriteTabs: [%d], allowedReadTabs: "
                                "[%d], allowedOrigins: ['%s']}",
                                TabId(tab1), TabId(tab2),
                                origin_a.Serialize().c_str())));
  service->SetAutoApprovePermissions(false);

  {
    int prompts = 0;
    auto deny = DenyPrompts(&prompts);

    // Re-requesting the exact same permissions skips the prompt.
    EXPECT_EQ("ok",
              SetPermissions(
                  agent->id(),
                  base::StringPrintf(
                      "{allowedWriteTabs: [%d], allowedReadTabs: [%d], "
                      "allowedOrigins: ['%s']}",
                      TabId(tab1), TabId(tab2), origin_a.Serialize().c_str())));

    // Adding an agent-created `about:blank` tab does not re-prompt for the
    // inactive granted tabs or the already-granted origin.
    tabs::TabInterface* blank =
        CreateTabViaApi(*agent, R"({"url": "about:blank", "active": false})");
    ASSERT_TRUE(blank);
    EXPECT_EQ("ok", SetPermissions(
                        agent->id(),
                        base::StringPrintf(
                            "{allowedWriteTabs: [%d, %d], allowedReadTabs: "
                            "[%d], allowedOrigins: ['%s']}",
                            TabId(tab1), TabId(blank), TabId(tab2),
                            origin_a.Serialize().c_str())));
    EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
                UnorderedElementsAre(tab1->GetHandle(), blank->GetHandle()));

    // Downgrading write to read and dropping `blank` also skip the prompt.
    EXPECT_EQ("ok",
              SetPermissions(agent->id(),
                             base::StringPrintf("{allowedReadTabs: [%d, %d], "
                                                "allowedOrigins: ['%s']}",
                                                TabId(tab1), TabId(tab2),
                                                origin_a.Serialize().c_str())));
    EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
                IsEmpty());
    EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
                UnorderedElementsAre(tab1->GetHandle(), tab2->GetHandle()));
    EXPECT_EQ(0, prompts);
  }

  // Upgrading `tab1` from read to write and adding `tab3` and `origin_b`
  // prompts only for the delta, then merges kept grants back on approval.
  {
    int prompts = 0;
    std::optional<AgentTaskPermissionRequest> captured;
    auto allow = SetPermissionPromptCallbackForTesting(
        base::BindLambdaForTesting([&](AgentTaskPermissionRequest request,
                                       AgentTaskPermissionCallback callback) {
          ++prompts;
          captured = std::move(request);
          AgentTaskPermissionResult result;
          result.decision = AgentTaskPermissionDecision::kAllowed;
          result.allowed_write_tabs.insert(tab1->GetHandle());
          result.allowed_read_tabs.insert(tab3->GetHandle());
          std::move(callback).Run(std::move(result));
        }));
    EXPECT_EQ(
        "ok",
        SetPermissions(
            agent->id(),
            base::StringPrintf(
                "{allowedWriteTabs: [%d], allowedReadTabs: [%d, %d], "
                "allowedOrigins: ['%s', '%s']}",
                TabId(tab1), TabId(tab2), TabId(tab3),
                origin_a.Serialize().c_str(), origin_b.Serialize().c_str())));
    EXPECT_EQ(1, prompts);
    ASSERT_TRUE(captured.has_value());
    ASSERT_EQ(1u, captured->write_tabs.size());
    EXPECT_EQ(tab1->GetHandle(), captured->write_tabs[0].handle);
    ASSERT_EQ(1u, captured->read_tabs.size());
    EXPECT_EQ(tab3->GetHandle(), captured->read_tabs[0].handle);
    EXPECT_THAT(captured->allowed_origins, ElementsAre(origin_b));
  }
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab1->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              UnorderedElementsAre(tab2->GetHandle(), tab3->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              UnorderedElementsAre(origin_a, origin_b));

  // Unchecking a prompted read-to-write upgrade excludes `tab2` even if it was
  // also listed in `allowedReadTabs`, and omitted items (`tab3`, `origin_a`)
  // are removed.
  {
    int prompts = 0;
    std::optional<AgentTaskPermissionRequest> captured;
    auto allow_unchecked = SetPermissionPromptCallbackForTesting(
        base::BindLambdaForTesting([&](AgentTaskPermissionRequest request,
                                       AgentTaskPermissionCallback callback) {
          ++prompts;
          captured = std::move(request);
          AgentTaskPermissionResult result;
          result.decision = AgentTaskPermissionDecision::kAllowed;
          std::move(callback).Run(std::move(result));
        }));
    EXPECT_EQ("ok",
              SetPermissions(
                  agent->id(),
                  base::StringPrintf(
                      "{allowedWriteTabs: [%d, %d], allowedReadTabs: [%d], "
                      "allowedOrigins: ['%s']}",
                      TabId(tab1), TabId(tab2), TabId(tab2),
                      origin_b.Serialize().c_str())));
    EXPECT_EQ(1, prompts);
    ASSERT_TRUE(captured.has_value());
    ASSERT_EQ(1u, captured->write_tabs.size());
    EXPECT_EQ(tab2->GetHandle(), captured->write_tabs[0].handle);
    EXPECT_THAT(captured->read_tabs, IsEmpty());
    EXPECT_THAT(captured->allowed_origins, IsEmpty());
  }
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_write_tabs,
              ElementsAre(tab1->GetHandle()));
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_read_tabs,
              IsEmpty());
  EXPECT_THAT(ActiveTask(agent->id())->permissions.allowed_origins,
              ElementsAre(origin_b));
}

// Verifies that `chrome.agent` co-browse panes auto-approve `startTask()` only
// for user-authorized tabs (e.g. via `chat_about_tab`), do not auto-approve
// extra tabs added via `bindToTabs()`, and revoke implicit authorization on
// cross-origin navigation or pane close.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       CobrowsePaneAutoApprovesAuthorizedTabOnly) {
  SidePanelUI::From(browser())->SetNoDelaysForTesting(true);

  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  ASSERT_TRUE(tab2);
  ActivateTab(tab1);

  int prompts = 0;
  auto deny = DenyPrompts(&prompts);

  // 1) Programmatic createPane without user gesture or `chat_about_tab` does
  // not auto-approve tab1.
  const base::Value programmatic_pane_val = ExecuteScriptInBackgroundPage(
      agent->id(),
      base::StringPrintf(
          "chrome.agent.panes.createPane({url: 'panel.html', mode: 'cobrowse', "
          "targetTabs: [%d]}).then(p => "
          "chrome.test.sendScriptResult(p.paneId));",
          TabId(tab1)));
  ASSERT_TRUE(programmatic_pane_val.is_string());
  const std::string programmatic_pane_id = programmatic_pane_val.GetString();
  ASSERT_FALSE(programmatic_pane_id.empty());
  EXPECT_EQ(
      "Permission denied.",
      StartTask(agent->id(),
                base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab1))));
  EXPECT_EQ(1, prompts);
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "panes.closePane",
                                    "'" + programmatic_pane_id + "'"));

  // 2) After `chat_about_tab` on tab1, creating a co-browse pane on tab1
  // auto-approves `startTask()` for tab1 with zero prompts.
  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);
  ASSERT_TRUE(service->NotifyFlyoutAction(
      agent->id(), {.type = AgentService::FlyoutAction::Type::kChatAboutTab,
                    .tab_id = TabId(tab1)}));
  const base::Value authorized_pane_val = ExecuteScriptInBackgroundPage(
      agent->id(),
      base::StringPrintf(
          "chrome.agent.panes.createPane({url: 'panel.html', mode: 'cobrowse', "
          "targetTabs: [%d]}).then(p => "
          "chrome.test.sendScriptResult(p.paneId));",
          TabId(tab1)));
  ASSERT_TRUE(authorized_pane_val.is_string());
  const std::string authorized_pane_id = authorized_pane_val.GetString();
  ASSERT_FALSE(authorized_pane_id.empty());
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));

  EXPECT_EQ("ok", StartTask(agent->id(),
                            base::StringPrintf("{allowedWriteTabs: [%d]}",
                                               TabId(tab1))));
  EXPECT_EQ(1, prompts);
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));

  // 3) Adding tab2 via `bindToTabs()` does NOT auto-authorize tab2, even when
  // tab2 is active and showing the co-browse pane.
  EXPECT_EQ("ok",
            CallAgentFunction(
                agent->id(), "panes.bindToTabs",
                base::StringPrintf("'%s', [%d, %d]", authorized_pane_id.c_str(),
                                   TabId(tab1), TabId(tab2))));
  ActivateTab(tab2);
  ASSERT_TRUE(SidePanelUI::From(browser())->IsSidePanelEntryShowing(
      SidePanelEntryKey(SidePanelEntryId::kAgentPane)));
  EXPECT_EQ(
      "Permission denied.",
      StartTask(agent->id(),
                base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab2))));
  EXPECT_EQ(2, prompts);

  // Switching back to tab1 still auto-approves tab1.
  ActivateTab(tab1);
  EXPECT_EQ("ok", StartTask(agent->id(),
                            base::StringPrintf("{allowedWriteTabs: [%d]}",
                                               TabId(tab1))));
  EXPECT_EQ(2, prompts);
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "stopTask", "'c1'"));

  // 4) Navigating tab1 cross-origin invalidates implicit authorization.
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_b));
  EXPECT_EQ(
      "Permission denied.",
      StartTask(agent->id(),
                base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab1))));
  EXPECT_EQ(3, prompts);

  // 5) Closing the pane revokes implicit authorization even back on url_a.
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  EXPECT_EQ("ok", CallAgentFunction(agent->id(), "panes.closePane",
                                    "'" + authorized_pane_id + "'"));
  EXPECT_EQ(
      "Permission denied.",
      StartTask(agent->id(),
                base::StringPrintf("{allowedWriteTabs: [%d]}", TabId(tab1))));
  EXPECT_EQ(4, prompts);
}

// Verifies `chrome.agent.tasks.startTask()` and `setTaskPermissions()`
// permission dialog flows: `startTask()` denial creates no active task,
// `setTaskPermissions()` denial withholds only the declined prompted tabs while
// still applying removals and non-prompted deltas, concurrent revocations /
// self-critic origin grants while a dialog is open are preserved (no
// stale-snapshot clobber), partial approval reports unchecked tabs in
// `notGranted`, and same-item add/remove + write->read downgrades skip
// re-prompting.
IN_PROC_BROWSER_TEST_F(AgentSidePanelPermissionBrowserTest,
                       AgentTasksDialogFlowDenyPartialAndConcurrentChanges) {
  const extensions::Extension* agent = LoadAgent();
  ASSERT_TRUE(agent);
  const GURL url_a = embedded_test_server()->GetURL("a.test", "/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("b.test", "/title1.html");
  const GURL url_c = embedded_test_server()->GetURL("c.test", "/title1.html");

  tabs::TabInterface* tab1 =
      tabs::TabInterface::GetFromContents(GetActiveWebContents());
  ASSERT_TRUE(content::NavigateToURL(tab1->GetContents(), url_a));
  tabs::TabInterface* tab2 = OpenTab(url_b);
  tabs::TabInterface* tab3 = OpenTab(url_c);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(tab3);

  AgentService* service = AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  auto call_tasks_json = [&](const std::string& method,
                             const std::string& args_js) -> base::Value {
    return ExecuteScriptInBackgroundPage(
        agent->id(), base::StringPrintf(
                         "(async () => {"
                         "  try {"
                         "    const res = await chrome.agent.tasks.%s(%s);"
                         "    chrome.test.sendScriptResult(res ?? 'ok');"
                         "  } catch (e) {"
                         "    chrome.test.sendScriptResult('ERR:' + e.message);"
                         "  }"
                         "})();",
                         method.c_str(), args_js.c_str()));
  };

  // 1) User denying startTask returns status "denied_by_user" and creates no
  // active task.
  {
    int prompts = 0;
    auto deny = DenyPrompts(&prompts);
    base::Value res = call_tasks_json(
        "startTask",
        base::StringPrintf(
            "'v4-t1', {title: 'Work', permissions: {allowedWriteTabs: [%d], "
            "allowedOrigins: ['https://orig-a.example']}}",
            TabId(tab1)));
    ASSERT_TRUE(res.is_dict()) << res;
    EXPECT_EQ("denied_by_user", *res.GetDict().FindString("status"));
    EXPECT_EQ(1, prompts);
    EXPECT_TRUE(service->GetActiveTasks(agent->id()).empty());
  }

  // 2) Approving startTask grants tab1 and orig-a.
  {
    auto allow = SetPermissionPromptCallbackForTesting(
        base::BindLambdaForTesting([&](AgentTaskPermissionRequest request,
                                       AgentTaskPermissionCallback callback) {
          AgentTaskPermissionResult result;
          result.decision = AgentTaskPermissionDecision::kAllowed;
          result.allowed_write_tabs.insert(tab1->GetHandle());
          std::move(callback).Run(std::move(result));
        }));
    base::Value res = call_tasks_json(
        "startTask",
        base::StringPrintf(
            "'v4-t1', {title: 'Work', permissions: {allowedWriteTabs: [%d], "
            "allowedOrigins: ['https://orig-a.example']}}",
            TabId(tab1)));
    ASSERT_TRUE(res.is_dict()) << res;
    EXPECT_EQ("started", *res.GetDict().FindString("status"));
  }

  // 3) User denying setTaskPermissions withholds only the declined prompted tab
  // while still applying removals and non-prompted origins.
  {
    int prompts = 0;
    auto deny = DenyPrompts(&prompts);
    base::Value res = call_tasks_json(
        "setTaskPermissions",
        base::StringPrintf("'v4-t1', {remove: {allowedWriteTabs: [%d]}, "
                           "add: {allowedWriteTabs: [%d], "
                           "allowedOrigins: ['https://orig-b.example']}}",
                           TabId(tab1), TabId(tab2)));
    ASSERT_TRUE(res.is_dict()) << res;
    EXPECT_EQ(1, prompts);
    const base::ListValue* not_granted_write =
        res.GetDict().FindListByDottedPath("notGranted.allowedWriteTabs");
    ASSERT_TRUE(not_granted_write);
    ASSERT_EQ(1u, not_granted_write->size());
    EXPECT_EQ(TabId(tab2), (*not_granted_write)[0].GetInt());
    auto snap = service->GetTaskPermissionsSnapshot(agent->id(), "v4-t1");
    ASSERT_TRUE(snap.has_value());
    EXPECT_THAT(snap->allowed_write_tabs, IsEmpty());
    // Neither origin has user/enterprise trust yet, so the v4 snapshot omits
    // them while `GetTaskAllowedOrigins()` confirms `orig-b` was still added as
    // a `kAgent` fast-path entry.
    EXPECT_THAT(snap->allowed_origins, IsEmpty());
    auto all_origins = service->GetTaskAllowedOrigins(agent->id(), "v4-t1");
    ASSERT_TRUE(all_origins.has_value());
    EXPECT_THAT(
        *all_origins,
        testing::UnorderedElementsAre(
            testing::Field(&AllowedOriginEntry::origin,
                           url::Origin::Create(GURL("https://orig-a.example"))),
            testing::Field(
                &AllowedOriginEntry::origin,
                url::Origin::Create(GURL("https://orig-b.example")))));

    // Restore tab1 and orig-a.example (tab1's persisted grant from step 2
    // remains) so step 4 can test concurrent revocation while prompting for
    // tab2 and tab3.
    Agent::Conversation::Permissions restored;
    restored.allowed_write_tabs.insert(tab1->GetHandle());
    restored.allowed_origins.insert(
        url::Origin::Create(GURL("https://orig-a.example")));
    ASSERT_TRUE(service->UpdateTaskPermissions(agent->id(), "v4-t1",
                                               std::move(restored)));
  }

  // 4) Concurrent tab revocation and self-critic origin grant while the dialog
  // is open are preserved on approval, and partial approval puts unchecked tab3
  // in `notGranted`.
  {
    const url::Origin critic_origin =
        url::Origin::Create(GURL("https://critic.example"));
    auto concurrent_partial = SetPermissionPromptCallbackForTesting(
        base::BindLambdaForTesting([&](AgentTaskPermissionRequest request,
                                       AgentTaskPermissionCallback callback) {
          // Simulate user revoking tab1 and self-critic granting critic.example
          // while the dialog is open.
          Agent::Conversation::Permissions revoked;
          revoked.allowed_origins.insert(
              url::Origin::Create(GURL("https://orig-a.example")));
          ASSERT_TRUE(service->UpdateTaskPermissions(agent->id(), "v4-t1",
                                                     std::move(revoked)));
          service->RevokePersistedTabPermission(agent->id(), tab1->GetHandle());
          ASSERT_TRUE(service->GrantTaskOriginPermission(
              agent->id(), "v4-t1", critic_origin,
              OriginPermissionSource::kAgent));

          // Approve only tab2, leaving tab3 unchecked.
          AgentTaskPermissionResult result;
          result.decision = AgentTaskPermissionDecision::kAllowed;
          result.allowed_write_tabs.insert(tab2->GetHandle());
          std::move(callback).Run(std::move(result));
        }));
    base::Value res = call_tasks_json(
        "setTaskPermissions",
        base::StringPrintf("'v4-t1', {add: {allowedWriteTabs: [%d, %d, %d], "
                           "allowedOrigins: ['https://orig-b.example']}}",
                           TabId(tab1), TabId(tab2), TabId(tab3)));
    ASSERT_TRUE(res.is_dict()) << res;
    const base::ListValue* not_granted_write =
        res.GetDict().FindListByDottedPath("notGranted.allowedWriteTabs");
    ASSERT_TRUE(not_granted_write);
    std::vector<int> not_granted_write_ids;
    for (const base::Value& entry : *not_granted_write) {
      ASSERT_TRUE(entry.is_int());
      not_granted_write_ids.push_back(entry.GetInt());
    }
    EXPECT_THAT(not_granted_write_ids,
                UnorderedElementsAre(TabId(tab1), TabId(tab3)));

    auto snap = service->GetTaskPermissionsSnapshot(agent->id(), "v4-t1");
    ASSERT_TRUE(snap.has_value());
    // tab1 was NOT resurrected; tab2 was approved; tab3 stayed withheld.
    EXPECT_THAT(snap->allowed_write_tabs, ElementsAre(tab2->GetHandle()));
    // Only user-trusted `orig-a.example` appears in the v4 snapshot;
    // `critic.example` and `orig-b.example` remain on the task as `kAgent`.
    EXPECT_THAT(
        snap->allowed_origins,
        ElementsAre(url::Origin::Create(GURL("https://orig-a.example"))));
    auto all_origins = service->GetTaskAllowedOrigins(agent->id(), "v4-t1");
    ASSERT_TRUE(all_origins.has_value());
    EXPECT_THAT(
        *all_origins,
        testing::UnorderedElementsAre(
            testing::Field(&AllowedOriginEntry::origin,
                           url::Origin::Create(GURL("https://critic.example"))),
            testing::Field(&AllowedOriginEntry::origin,
                           url::Origin::Create(GURL("https://orig-a.example"))),
            testing::Field(
                &AllowedOriginEntry::origin,
                url::Origin::Create(GURL("https://orig-b.example")))));
  }

  // 5) Downgrading tab2 from write->read (after revoking its persisted grant
  // so `ApplyPermissionsDelta()` must validate live permissions before applying
  // removals) and listing both a `kUser` origin (`orig-a.example`) and a
  // `kAgent` origin (`critic.example`) in both add and remove succeeds without
  // prompting and preserves each origin's provenance.
  {
    service->RevokePersistedTabPermission(agent->id(), tab2->GetHandle());
    int prompts = 0;
    auto deny = DenyPrompts(&prompts);
    base::Value res = call_tasks_json(
        "setTaskPermissions",
        base::StringPrintf("'v4-t1', {remove: {allowedWriteTabs: [%d], "
                           "allowedOrigins: ['https://orig-a.example', "
                           "'https://critic.example']}, "
                           "add: {allowedReadTabs: [%d], "
                           "allowedOrigins: ['https://orig-a.example', "
                           "'https://critic.example']}}",
                           TabId(tab2), TabId(tab2)));
    ASSERT_TRUE(res.is_dict()) << res;
    EXPECT_EQ(0, prompts);
    auto snap = service->GetTaskPermissionsSnapshot(agent->id(), "v4-t1");
    ASSERT_TRUE(snap.has_value());
    EXPECT_THAT(snap->allowed_write_tabs, IsEmpty());
    EXPECT_THAT(snap->allowed_read_tabs, ElementsAre(tab2->GetHandle()));
    EXPECT_THAT(
        snap->allowed_origins,
        ElementsAre(url::Origin::Create(GURL("https://orig-a.example"))));
    auto all_origins = service->GetTaskAllowedOrigins(agent->id(), "v4-t1");
    ASSERT_TRUE(all_origins.has_value());
    EXPECT_THAT(
        *all_origins,
        testing::IsSupersetOf({
            testing::AllOf(testing::Field(&AllowedOriginEntry::origin,
                                          url::Origin::Create(
                                              GURL("https://orig-a.example"))),
                           testing::Field(&AllowedOriginEntry::granted_by,
                                          OriginPermissionSource::kUser)),
            testing::AllOf(testing::Field(&AllowedOriginEntry::origin,
                                          url::Origin::Create(
                                              GURL("https://critic.example"))),
                           testing::Field(&AllowedOriginEntry::granted_by,
                                          OriginPermissionSource::kAgent)),
        }));

    // Same-level tab add/remove also skips re-prompting without a persisted
    // grant.
    base::Value same_tab_res = call_tasks_json(
        "setTaskPermissions",
        base::StringPrintf("'v4-t1', {remove: {allowedReadTabs: [%d]}, "
                           "add: {allowedReadTabs: [%d]}}",
                           TabId(tab2), TabId(tab2)));
    ASSERT_TRUE(same_tab_res.is_dict()) << same_tab_res;
    EXPECT_EQ(0, prompts);
    snap = service->GetTaskPermissionsSnapshot(agent->id(), "v4-t1");
    ASSERT_TRUE(snap.has_value());
    EXPECT_THAT(snap->allowed_read_tabs, ElementsAre(tab2->GetHandle()));
  }

  EXPECT_EQ("ok", call_tasks_json("stopTask", "'v4-t1'"));
}

}  // namespace
}  // namespace agents
