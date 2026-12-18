// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_controller.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::_;
using ::testing::Return;

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kOtherExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

class FakeTab {
 public:
  FakeTab(content::BrowserContext* context, std::u16string title, GURL url)
      : web_contents_(
            content::WebContentsTester::CreateTestWebContents(context,
                                                              nullptr)) {
    if (url.is_valid()) {
      auto* tester = content::WebContentsTester::For(web_contents_.get());
      tester->NavigateAndCommit(url);
      if (!title.empty()) {
        web_contents_->UpdateTitleForEntry(
            web_contents_->GetController().GetLastCommittedEntry(), title);
      }
    }
    ON_CALL(tab_, GetContents()).WillByDefault(Return(web_contents_.get()));
    ON_CALL(tab_, RegisterWillDetach(_))
        .WillByDefault([this](tabs::TabInterface::WillDetach callback) {
          return will_detach_callbacks_.Add(std::move(callback));
        });
  }

  void NotifyWillDetach(tabs::TabInterface::DetachReason reason) {
    will_detach_callbacks_.Notify(&tab_, reason);
  }

  tabs::TabHandle handle() const { return tab_.GetHandle(); }

 private:
  std::unique_ptr<content::WebContents> web_contents_;
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      will_detach_callbacks_;
  tabs::MockTabInterface tab_;
};

class AgentSharedTabsChipTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    service_ = std::make_unique<AgentService>(profile_.get());

    Agent agent(kExtensionId);
    agent.title = u"Tabi";
    Agent::Conversation conv_a;
    conv_a.id = "conv-a";
    conv_a.title = u"Trip Planning";
    Agent::Conversation conv_b;
    conv_b.id = "conv-b";
    conv_b.title = u"Code Review";
    Agent::Conversation conv_empty;
    conv_empty.id = "conv-empty";
    conv_empty.title = u"Idle Chat";
    agent.conversations = {std::move(conv_a), std::move(conv_b),
                           std::move(conv_empty)};

    Agent other_agent(kOtherExtensionId);
    other_agent.title = u"Other";
    Agent::Conversation conv_other;
    conv_other.id = "conv-other";
    conv_other.title = u"Other Chat";
    other_agent.conversations = {std::move(conv_other)};

    std::vector<Agent> agents;
    agents.push_back(std::move(agent));
    agents.push_back(std::move(other_agent));
    service_->SetAgentsForTesting(std::move(agents));
  }

  void TearDown() override {
    controller_.reset();
    widget_.reset();
    service_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  FakeTab CreateFakeTab(std::u16string title, GURL url) {
    return FakeTab(profile_.get(), std::move(title), std::move(url));
  }

  AgentSharedTabsChip* CreateChipInWidget(
      std::optional<std::string> active_conversation_id = std::nullopt) {
    controller_.reset();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* chip =
        widget_->SetContentsView(std::make_unique<AgentSharedTabsChip>());
    controller_ = std::make_unique<AgentSharedTabsController>(
        *service_, *chip, kExtensionId, std::move(active_conversation_id));
    widget_->Show();
    widget_->LayoutRootViewIfNecessary();
    return chip;
  }

  std::u16string GetAccessibleName(views::View* view) {
    ui::AXNodeData data;
    view->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.GetString16Attribute(ax::mojom::StringAttribute::kName);
  }

  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<AgentService> service_;
  std::unique_ptr<views::Widget> widget_;
  std::unique_ptr<AgentSharedTabsController> controller_;
};

TEST_F(AgentSharedTabsChipTest, VisibleWithZeroTabsWhenNoSharedTabs) {
  AgentSharedTabsChip* chip = CreateChipInWidget();
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"0 tabs", chip->GetText());
  EXPECT_EQ(u"0 tabs shared with Tabi", GetAccessibleName(chip));
}

TEST_F(AgentSharedTabsChipTest, ActiveConversationScopeAndUnionFallback) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab tab2 = CreateFakeTab(u"Mail", GURL("https://mail.example/"));
  FakeTab tab3 = CreateFakeTab(u"News", GURL("https://news.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());

  Agent::Conversation::Task task_b;
  task_b.title = u"Task B";
  task_b.permissions.allowed_write_tabs.insert(tab2.handle());
  task_b.permissions.allowed_read_tabs.insert(tab3.handle());

  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-b", std::move(task_b)));

  AgentSharedTabsChip* chip = CreateChipInWidget();

  // With no active_conversation_id, falls back to union across all active
  // tasks (3 tabs total).
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"3 tabs", chip->GetText());

  // Scoping to conv-a shows only conv-a's 1 tab.
  controller_->SetPane(kExtensionId, "conv-a");
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"1 tab", chip->GetText());
  EXPECT_EQ(u"1 tab shared with Tabi", GetAccessibleName(chip));

  // Scoping to conv-b shows conv-b's 2 tabs.
  controller_->SetPane(kExtensionId, "conv-b");
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"2 tabs", chip->GetText());

  // Scoping to a conversation with 0 shared tabs shows "0 tabs" (does NOT fall
  // back to the union).
  controller_->SetPane(kExtensionId, "conv-empty");
  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"0 tabs", chip->GetText());

  // Clearing active_conversation_id returns to the union of 3 tabs.
  controller_->SetPane(kExtensionId, std::nullopt);
  EXPECT_EQ(u"3 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest, SetPaneSwitchesAgents) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));

  Agent::Conversation::Task task_other;
  task_other.title = u"Other Task";
  task_other.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kOtherExtensionId, "conv-other",
                                  std::move(task_other)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"0 tabs", chip->GetText());

  controller_->SetPane(kOtherExtensionId, "conv-other");
  EXPECT_EQ(u"1 tab", chip->GetText());
  EXPECT_EQ(u"1 tab shared with Other", GetAccessibleName(chip));
}

TEST_F(AgentSharedTabsChipTest,
       UnionFallbackHidesSubtitleWhenConversationsOverlap) {
  FakeTab shared_tab = CreateFakeTab(u"Docs", GURL("https://docs.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(shared_tab.handle());
  Agent::Conversation::Task task_b;
  task_b.title = u"Task B";
  task_b.permissions.allowed_write_tabs.insert(shared_tab.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-b", std::move(task_b)));

  // Both conversations share the same tab: snapshot should aggregate across
  // both (no single-conversation subtitle).
  const Agent* agent = service_->GetAgent(kExtensionId);
  ASSERT_NE(nullptr, agent);
  AgentSharedTabsSnapshot snapshot = CollectSharedTabs(*agent, std::nullopt);
  ASSERT_EQ(1u, snapshot.tabs.size());
  EXPECT_TRUE(snapshot.tabs[0].can_write);
  EXPECT_EQ(2u, snapshot.tabs[0].conversation_ids.size());
  EXPECT_TRUE(snapshot.conversation_title.empty());
}

TEST_F(AgentSharedTabsChipTest,
       UpdateTaskPermissionsStopTaskAndSingleConversationUnion) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab tab2 = CreateFakeTab(u"Mail", GURL("https://mail.example/"));

  // A tab present in both read and write sets of the same task deduplicates to
  // a single write-capable entry.
  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  task_a.permissions.allowed_write_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  const Agent* agent = service_->GetAgent(kExtensionId);
  ASSERT_NE(nullptr, agent);
  AgentSharedTabsSnapshot union_snapshot =
      CollectSharedTabs(*agent, std::nullopt);
  EXPECT_EQ(u"Trip Planning", union_snapshot.conversation_title);
  ASSERT_EQ(1u, union_snapshot.tabs.size());
  EXPECT_TRUE(union_snapshot.tabs[0].can_write);
  EXPECT_EQ(1u, union_snapshot.tabs[0].conversation_ids.size());

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  EXPECT_EQ(u"1 tab", chip->GetText());

  // Live UpdateTaskPermissions updates the chip count immediately.
  Agent::Conversation::Permissions updated;
  updated.allowed_read_tabs.insert(tab1.handle());
  updated.allowed_write_tabs.insert(tab2.handle());
  ASSERT_TRUE(service_->UpdateTaskPermissions(kExtensionId, "conv-a",
                                              std::move(updated)));
  EXPECT_EQ(u"2 tabs", chip->GetText());

  // StopTask clears the shared tabs back to 0.
  ASSERT_TRUE(service_->StopTask(kExtensionId, "conv-a"));
  EXPECT_EQ(u"0 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest, SharedTabDetachUpdatesChipAcrossWindows) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab tab2 = CreateFakeTab(u"Mail", GURL("https://mail.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  task_a.permissions.allowed_write_tabs.insert(tab2.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"2 tabs", chip->GetText());

  // Moving a tab to another window does not remove it from the chip.
  tab1.NotifyWillDetach(
      tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_EQ(u"2 tabs", chip->GetText());

  // Closing tab1 removes it synchronously before TabHandle::Get() becomes null.
  tab1.NotifyWillDetach(tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(u"1 tab", chip->GetText());

  // Batch-closing tab2 while tab1 is still mid-teardown keeps tab1 excluded.
  tab2.NotifyWillDetach(tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(u"0 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest, UnloadingAgentResetsChip) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"1 tab", chip->GetText());

  service_->SetAgentsForTesting({});
  EXPECT_EQ(u"0 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest,
       DestroyingChipViewBeforeControllerDoesNotCrash) {
  CreateChipInWidget("conv-a");
  widget_.reset();
  controller_->SetPane(kOtherExtensionId, "conv-other");
}

TEST_F(AgentSharedTabsChipTest,
       OriginPreservesHttpSchemeCollapsesWhitespaceAndFallbacks) {
  FakeTab http_tab =
      CreateFakeTab(u"Plain\n\tPage", GURL("http://plain.example/path"));
  FakeTab https_tab =
      CreateFakeTab(u"Secure", GURL("https://secure.example/path"));
  FakeTab blank_tab = CreateFakeTab(u"", GURL());

  Agent agent(kExtensionId);
  agent.title = u"  Tabi\nAgent  ";
  Agent::Conversation conv;
  conv.id = "conv-a";
  conv.title = u"Trip\t\nPlan";
  Agent::Conversation::Task task;
  task.permissions.allowed_read_tabs.insert(http_tab.handle());
  task.permissions.allowed_write_tabs.insert(https_tab.handle());
  task.permissions.allowed_read_tabs.insert(blank_tab.handle());
  conv.active_task = std::move(task);
  agent.conversations.push_back(std::move(conv));

  AgentSharedTabsSnapshot snapshot = CollectSharedTabs(agent, "conv-a");
  EXPECT_EQ(u"Tabi Agent", snapshot.agent_title);
  EXPECT_EQ(u"Trip Plan", snapshot.conversation_title);
  ASSERT_EQ(3u, snapshot.tabs.size());

  auto find_entry = [&](tabs::TabHandle h) -> const AgentSharedTabEntry* {
    auto it = std::ranges::find(snapshot.tabs, h, &AgentSharedTabEntry::tab);
    return it == snapshot.tabs.end() ? nullptr : &*it;
  };
  const AgentSharedTabEntry* http_entry = find_entry(http_tab.handle());
  ASSERT_NE(nullptr, http_entry);
  EXPECT_EQ(u"Plain Page", http_entry->title);
  EXPECT_EQ(u"http://plain.example", http_entry->origin);

  const AgentSharedTabEntry* https_entry = find_entry(https_tab.handle());
  ASSERT_NE(nullptr, https_entry);
  EXPECT_EQ(u"Secure", https_entry->title);
  EXPECT_EQ(u"secure.example", https_entry->origin);

  const AgentSharedTabEntry* blank_entry = find_entry(blank_tab.handle());
  ASSERT_NE(nullptr, blank_entry);
  EXPECT_TRUE(blank_entry->origin.empty());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_DEFAULT_TAB_TITLE),
            blank_entry->title);

  // Empty agent title uses dedicated fallback tooltip without a bare noun.
  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  chip->Update(/*shared_tab_count=*/0, /*agent_title=*/{});
  EXPECT_EQ(u"0 tabs shared with this agent", chip->GetTooltipText());
  EXPECT_EQ(u"0 tabs shared with this agent", GetAccessibleName(chip));
}

}  // namespace
}  // namespace agents
