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
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_bubble_view.h"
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
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/mouse_constants.h"
#include "ui/views/paint_info.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kOtherExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

// Recursively paints `view` and any nested layer-backed subtrees (such as
// `ScrollView`'s viewport) so `Label::PaintText()` runs across the full bubble,
// returning the number of non-empty labels painted.
int PaintViewTree(views::View* view,
                  bool is_paint_root = true,
                  bool parent_painted = false) {
  if (!view->GetVisible()) {
    return 0;
  }
  const bool is_layer_root = view->layer() != nullptr;
  bool painted = parent_painted;
  if (is_paint_root || is_layer_root) {
    const gfx::Size size = is_layer_root ? view->layer()->size() : view->size();
    painted = !size.IsEmpty() &&
              (!is_layer_root || view->layer()->ShouldSchedulePaint());
    if (painted) {
      SkBitmap bitmap;
      ui::CanvasPainter painter(&bitmap, size, /*device_scale_factor=*/1.0f,
                                SK_ColorTRANSPARENT,
                                /*is_pixel_canvas=*/false);
      view->Paint(
          views::PaintInfo::CreateRootPaintInfo(painter.context(), size));
    }
  }
  int painted_labels = 0;
  if (painted) {
    if (const auto* label = views::AsViewClass<views::Label>(view);
        label && !label->GetText().empty() &&
        !label->GetContentsBounds().IsEmpty()) {
      ++painted_labels;
    }
  }
  for (views::View* child : view->children()) {
    painted_labels += PaintViewTree(child, /*is_paint_root=*/false, painted);
  }
  return painted_labels;
}

class FakeBaseWindow : public ui::BaseWindow {
 public:
  bool IsActive() const override { return false; }
  bool IsMaximized() const override { return false; }
  bool IsMinimized() const override { return false; }
  bool IsFullscreen() const override { return false; }
  gfx::NativeWindow GetNativeWindow() const override {
    return gfx::NativeWindow();
  }
  gfx::Rect GetRestoredBounds() const override { return gfx::Rect(); }
  ui::mojom::WindowShowState GetRestoredState() const override {
    return ui::mojom::WindowShowState::kDefault;
  }
  gfx::Rect GetBounds() const override { return gfx::Rect(); }
  void Show() override {}
  void ShowInactive() override {}
  void Hide() override {}
  bool IsVisible() const override { return true; }
  void SetBounds(const gfx::Rect& bounds) override {}
  void Close() override {}
  void Activate() override { ++activate_count_; }
  void Deactivate() override {}
  void Maximize() override {}
  void Minimize() override {}
  void Restore() override {}
  void FlashFrame(bool flash) override {}
  ui::ZOrderLevel GetZOrderLevel() const override {
    return ui::ZOrderLevel::kNormal;
  }
  void SetZOrderLevel(ui::ZOrderLevel order) override {}

  int activate_count() const { return activate_count_; }

 private:
  int activate_count_ = 0;
};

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
    ON_CALL(tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    ON_CALL(tab_, RegisterWillDetach(_))
        .WillByDefault([this](tabs::TabInterface::WillDetach callback) {
          return will_detach_callbacks_.Add(std::move(callback));
        });
    ON_CALL(tab_, RegisterWillDiscardContents(_))
        .WillByDefault(
            [this](tabs::TabInterface::WillDiscardContentsCallback callback) {
              return will_discard_callbacks_.Add(std::move(callback));
            });
  }

  void AttachTabUIHelper() {
    tab_ui_helper_ = std::make_unique<TabUIHelper>(tab_);
  }

  void NavigateAndSetTitle(const GURL& url, const std::u16string& title) {
    auto* tester = content::WebContentsTester::For(web_contents_.get());
    tester->NavigateAndCommit(url);
    web_contents_->UpdateTitleForEntry(
        web_contents_->GetController().GetLastCommittedEntry(), title);
  }

  void NotifyWillDetach(tabs::TabInterface::DetachReason reason) {
    will_detach_callbacks_.Notify(&tab_, reason);
  }

  tabs::TabHandle handle() const { return tab_.GetHandle(); }

 private:
  std::unique_ptr<content::WebContents> web_contents_;
  ui::UnownedUserDataHost user_data_host_;
  base::RepeatingCallbackList<void(tabs::TabInterface*,
                                   tabs::TabInterface::DetachReason)>
      will_detach_callbacks_;
  base::RepeatingCallbackList<
      void(tabs::TabInterface*, content::WebContents*, content::WebContents*)>
      will_discard_callbacks_;
  tabs::MockTabInterface tab_;
  std::unique_ptr<TabUIHelper> tab_ui_helper_;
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

  views::MdTextButton* FindStopButton(views::View* row) {
    for (views::View* child : row->children()) {
      if (auto* button = views::AsViewClass<views::MdTextButton>(child)) {
        return button;
      }
    }
    return nullptr;
  }

  views::Button* FindTabRowButton(views::View* row) {
    for (views::View* child : row->children()) {
      auto* button = views::AsViewClass<views::Button>(child);
      if (button && !views::IsViewClass<views::MdTextButton>(child)) {
        return button;
      }
    }
    return nullptr;
  }

  void ClickChip(AgentSharedTabsChip* chip) {
    const gfx::Point center = chip->GetLocalBounds().CenterPoint();
    ui::MouseEvent press(ui::EventType::kMousePressed, center, center,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    chip->OnMousePressed(press);
  }

  std::u16string GetAccessibleName(views::View* view) {
    ui::AXNodeData data;
    view->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.GetString16Attribute(ax::mojom::StringAttribute::kName);
  }

  bool HasAccessibleState(views::View* view, ax::mojom::State state) {
    ui::AXNodeData data;
    view->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.HasState(state);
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

  // Clicking the chip while 0 tabs are shared opens the bubble with an empty
  // state label.
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());
  auto* empty_label = views::AsViewClass<views::Label>(list->children()[0]);
  ASSERT_NE(nullptr, empty_label);
  EXPECT_EQ(u"No tabs shared right now", empty_label->GetText());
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

TEST_F(AgentSharedTabsChipTest,
       SetPaneUpdatesOpenBubbleOnConversationSwitchAndClosesOnAgentSwitch) {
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
  Agent::Conversation::Task task_other;
  task_other.title = u"Other Task";
  task_other.permissions.allowed_read_tabs.insert(tab1.handle());

  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-b", std::move(task_b)));
  ASSERT_TRUE(service_->StartTask(kOtherExtensionId, "conv-other",
                                  std::move(task_other)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  EXPECT_EQ(u"Trip Planning", bubble->GetSubtitle());
  EXPECT_EQ(1u, bubble->tab_list_container_for_testing()->children().size());

  // Switching conversations within the same agent updates the open bubble in
  // place.
  controller_->SetPane(kExtensionId, "conv-b");
  EXPECT_EQ(bubble, controller_->bubble_for_testing());
  EXPECT_EQ(u"2 tabs", chip->GetText());
  EXPECT_EQ(u"Code Review", bubble->GetSubtitle());
  EXPECT_EQ(2u, bubble->tab_list_container_for_testing()->children().size());

  // Switching to a different agent closes the bubble and updates the chip.
  controller_->SetPane(kOtherExtensionId, "conv-other");
  EXPECT_EQ(nullptr, controller_->bubble_for_testing());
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

  AgentSharedTabsChip* chip = CreateChipInWidget();
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  EXPECT_TRUE(bubble->GetSubtitle().empty());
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

  Agent::Conversation::Permissions updated;
  updated.allowed_read_tabs.insert(tab1.handle());
  updated.allowed_write_tabs.insert(tab2.handle());
  ASSERT_TRUE(service_->UpdateTaskPermissions(kExtensionId, "conv-a",
                                              std::move(updated)));
  EXPECT_EQ(u"2 tabs", chip->GetText());

  ASSERT_TRUE(service_->StopTask(kExtensionId, "conv-a"));
  EXPECT_EQ(u"0 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest,
       SharedTabDetachUpdatesChipAndBubbleAcrossWindows) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab tab2 = CreateFakeTab(u"Mail", GURL("https://mail.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  task_a.permissions.allowed_write_tabs.insert(tab2.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"2 tabs", chip->GetText());

  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(2u, list->children().size());

  // Moving a tab to another window does not remove it from the chip or bubble.
  tab1.NotifyWillDetach(
      tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  EXPECT_EQ(u"2 tabs", chip->GetText());
  EXPECT_EQ(2u, list->children().size());

  // Closing tab1 removes it synchronously before TabHandle::Get() becomes null.
  tab1.NotifyWillDetach(tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(u"1 tab", chip->GetText());
  EXPECT_EQ(1u, list->children().size());

  // Batch-closing tab2 while tab1 is still mid-teardown keeps tab1 excluded.
  tab2.NotifyWillDetach(tabs::TabInterface::DetachReason::kDelete);
  EXPECT_EQ(u"0 tabs", chip->GetText());
  ASSERT_EQ(1u, list->children().size());
  auto* empty_label = views::AsViewClass<views::Label>(list->children()[0]);
  ASSERT_NE(nullptr, empty_label);
  EXPECT_EQ(u"No tabs shared right now", empty_label->GetText());
}

TEST_F(AgentSharedTabsChipTest, LiveTabUIChangeUpdatesOpenBubble) {
  FakeTab tab1 =
      CreateFakeTab(u"Initial Page", GURL("https://initial.example/"));
  tab1.AttachTabUIHelper();

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_write_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());
  views::Button* row_button = FindTabRowButton(list->children()[0]);
  ASSERT_NE(nullptr, row_button);
  EXPECT_EQ(u"Initial Page, initial.example · Controlling",
            GetAccessibleName(row_button));
  row_button->RequestFocus();
  EXPECT_TRUE(row_button->HasFocus());

  // Navigate and update the title while the bubble is open; the row should
  // update in place without recreating the button or dropping focus.
  tab1.NavigateAndSetTitle(GURL("https://updated.example/page"),
                           u"Updated Page");

  ASSERT_EQ(1u, list->children().size());
  EXPECT_EQ(row_button, FindTabRowButton(list->children()[0]));
  EXPECT_TRUE(row_button->HasFocus());
  EXPECT_EQ(u"Updated Page, updated.example · Controlling",
            GetAccessibleName(row_button));
}

TEST_F(AgentSharedTabsChipTest, NavigationWhileBubbleClosedRefreshesOnReopen) {
  FakeTab tab1 =
      CreateFakeTab(u"Initial Page", GURL("https://initial.example/"));
  tab1.AttachTabUIHelper();

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"1 tab", chip->GetText());

  // Navigate while the bubble is closed (and `ui_changed` is unsubscribed).
  tab1.NavigateAndSetTitle(GURL("https://after-nav.example/"),
                           u"Navigated Page");

  // Opening the bubble must refresh and display the updated title and origin.
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());
  views::Button* row_button = FindTabRowButton(list->children()[0]);
  ASSERT_NE(nullptr, row_button);
  EXPECT_EQ(u"Navigated Page, after-nav.example · Reading",
            GetAccessibleName(row_button));
}

TEST_F(AgentSharedTabsChipTest, ClickOpensBubbleAndStopRevokesTab) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab tab2 = CreateFakeTab(u"Mail", GURL("https://mail.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  task_a.permissions.allowed_write_tabs.insert(tab2.handle());

  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_TRUE(chip->GetVisible());
  ASSERT_EQ(u"2 tabs", chip->GetText());

  // Clicking the chip opens the bubble with 2 tab rows.
  ClickChip(chip);

  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(2u, list->children().size());

  // Verify the row button contains the favicon and announces title, origin,
  // and access mode.
  views::Button* first_row_button = FindTabRowButton(list->children()[0]);
  ASSERT_NE(nullptr, first_row_button);
  EXPECT_EQ(u"Docs, docs.example · Reading",
            GetAccessibleName(first_row_button));
  EXPECT_TRUE(
      std::ranges::any_of(first_row_button->children(), [](views::View* child) {
        return views::IsViewClass<views::ImageView>(child);
      }));

  views::Button* second_row_button = FindTabRowButton(list->children()[1]);
  ASSERT_NE(nullptr, second_row_button);
  EXPECT_EQ(u"Mail, mail.example · Controlling",
            GetAccessibleName(second_row_button));

  // Click Stop on the first row; chip updates to "1 tab" and bubble refreshes.
  views::MdTextButton* stop_first = FindStopButton(list->children()[0]);
  ASSERT_NE(nullptr, stop_first);
  views::test::ButtonTestApi(stop_first)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"1 tab", chip->GetText());
  EXPECT_EQ(1u, list->children().size());

  // Click Stop on the remaining row; chip stays visible showing "0 tabs" and
  // the bubble updates to the empty state.
  views::MdTextButton* stop_last = FindStopButton(list->children()[0]);
  ASSERT_NE(nullptr, stop_last);
  views::test::ButtonTestApi(stop_last).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_TRUE(chip->GetVisible());
  EXPECT_EQ(u"0 tabs", chip->GetText());
  ASSERT_EQ(1u, list->children().size());
  auto* empty_label = views::AsViewClass<views::Label>(list->children()[0]);
  ASSERT_NE(nullptr, empty_label);
  EXPECT_EQ(u"No tabs shared right now", empty_label->GetText());
  const Agent* agent = service_->GetAgent(kExtensionId);
  ASSERT_NE(nullptr, agent);
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  EXPECT_TRUE(agent->conversations[0]
                  .active_task->permissions.allowed_read_tabs.empty());
  EXPECT_TRUE(agent->conversations[0]
                  .active_task->permissions.allowed_write_tabs.empty());
}

TEST_F(AgentSharedTabsChipTest,
       RevokeTabSharedAcrossMultipleConversationsInUnionMode) {
  FakeTab shared_tab = CreateFakeTab(u"Docs", GURL("https://docs.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(shared_tab.handle());
  Agent::Conversation::Task task_b;
  task_b.title = u"Task B";
  task_b.permissions.allowed_write_tabs.insert(shared_tab.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-b", std::move(task_b)));

  // No active conversation set: chip & bubble run in union-fallback mode.
  AgentSharedTabsChip* chip = CreateChipInWidget();
  ASSERT_EQ(u"1 tab", chip->GetText());

  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());

  // Clicking Stop revokes the tab from both conv-a and conv-b.
  views::MdTextButton* stop_button = FindStopButton(list->children()[0]);
  ASSERT_NE(nullptr, stop_button);
  views::test::ButtonTestApi(stop_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_EQ(u"0 tabs", chip->GetText());
  const Agent* agent = service_->GetAgent(kExtensionId);
  ASSERT_NE(nullptr, agent);
  ASSERT_TRUE(agent->conversations[0].active_task.has_value());
  ASSERT_TRUE(agent->conversations[1].active_task.has_value());
  EXPECT_TRUE(agent->conversations[0]
                  .active_task->permissions.allowed_read_tabs.empty());
  EXPECT_TRUE(agent->conversations[1]
                  .active_task->permissions.allowed_write_tabs.empty());
}

TEST_F(AgentSharedTabsChipTest, ClickingTabRowActivatesTabAndWindow) {
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;
  FakeBaseWindow other_window;
  testing::NiceMock<MockBrowserWindowInterface> other_browser;
  TestTabStripModelDelegate tab_strip_delegate;
  TabStripModel tab_strip(&tab_strip_delegate, profile_.get());
  tab_strip_delegate.SetBrowserWindowInterface(&other_browser);
  ON_CALL(other_browser, GetProfile()).WillByDefault(Return(profile_.get()));
  ON_CALL(std::as_const(other_browser), GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(other_browser, GetTabStripModel()).WillByDefault(Return(&tab_strip));
  ON_CALL(std::as_const(other_browser), GetTabStripModel())
      .WillByDefault(Return(&tab_strip));
  ON_CALL(other_browser, GetWindow()).WillByDefault(Return(&other_window));

  tab_strip.AppendTab(std::make_unique<tabs::TabModel>(
                          content::WebContentsTester::CreateTestWebContents(
                              profile_.get(), nullptr),
                          &tab_strip),
                      /*foreground=*/true);
  auto second_tab = std::make_unique<tabs::TabModel>(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr),
      &tab_strip);
  tabs::TabInterface* target_tab = second_tab.get();
  tab_strip.AppendTab(std::move(second_tab), /*foreground=*/false);
  ASSERT_EQ(0, tab_strip.active_index());

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(target_tab->GetHandle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());

  views::Button* row_button = FindTabRowButton(list->children()[0]);
  ASSERT_NE(nullptr, row_button);
  base::WeakPtr<views::Widget> bubble_widget =
      controller_->bubble_widget_for_testing()->GetWeakPtr();
  ASSERT_TRUE(bubble_widget);
  views::test::ButtonTestApi(row_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_EQ(1, tab_strip.active_index());
  EXPECT_EQ(1, other_window.activate_count());
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_TRUE(!bubble_widget || bubble_widget->IsClosed());

  // Clean up controller and widget before TabStripModel is destroyed.
  controller_.reset();
  widget_.reset();
  tab_strip.CloseAllTabs();
}

TEST_F(AgentSharedTabsChipTest,
       ClickingTabRowThatSynchronouslyClosesBubbleDoesNotCrash) {
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;
  FakeBaseWindow window;
  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate tab_strip_delegate;
  TabStripModel tab_strip(&tab_strip_delegate, profile_.get());
  tab_strip_delegate.SetBrowserWindowInterface(&browser);
  ON_CALL(browser, GetProfile()).WillByDefault(Return(profile_.get()));
  ON_CALL(std::as_const(browser), GetProfile())
      .WillByDefault(Return(profile_.get()));
  ON_CALL(browser, GetTabStripModel()).WillByDefault(Return(&tab_strip));
  ON_CALL(std::as_const(browser), GetTabStripModel())
      .WillByDefault(Return(&tab_strip));
  ON_CALL(browser, GetWindow()).WillByDefault(Return(&window));

  tab_strip.AppendTab(std::make_unique<tabs::TabModel>(
                          content::WebContentsTester::CreateTestWebContents(
                              profile_.get(), nullptr),
                          &tab_strip),
                      /*foreground=*/true);
  auto second_tab = std::make_unique<tabs::TabModel>(
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr),
      &tab_strip);
  tabs::TabInterface* target_tab = second_tab.get();
  tab_strip.AppendTab(std::move(second_tab), /*foreground=*/false);

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(target_tab->GetHandle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());

  // Simulate switching to an unbound tab in the same window where
  // AgentSidePanelCoordinator closes the bubble during tab activation.
  class SyncCloseObserver : public TabStripModelObserver {
   public:
    explicit SyncCloseObserver(AgentSharedTabsController* controller)
        : controller_(controller) {}
    void OnTabStripModelChanged(
        TabStripModel* tab_strip_model,
        const TabStripModelChange& change,
        const TabStripSelectionChange& selection) override {
      if (selection.active_tab_changed()) {
        controller_->CloseBubble();
      }
    }

   private:
    raw_ptr<AgentSharedTabsController> controller_;
  };
  {
    SyncCloseObserver close_observer(controller_.get());
    tab_strip.AddObserver(&close_observer);

    views::Button* row_button = FindTabRowButton(list->children()[0]);
    ASSERT_NE(nullptr, row_button);
    views::test::ButtonTestApi(row_button)
        .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                    gfx::Point(), ui::EventTimeForNow(),
                                    ui::EF_LEFT_MOUSE_BUTTON, 0));

    EXPECT_EQ(1, tab_strip.active_index());
    EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());

    tab_strip.RemoveObserver(&close_observer);
  }
  controller_.reset();
  widget_.reset();
  tab_strip.CloseAllTabs();
}

TEST_F(AgentSharedTabsChipTest,
       ClickingChipWhileBubbleOpenTogglesClosedWithoutReopening) {
  AgentSharedTabsChip* chip = CreateChipInWidget();
  EXPECT_TRUE(HasAccessibleState(chip, ax::mojom::State::kCollapsed));

  // Press opens the bubble and holds a MenuButtonController pressed lock.
  ClickChip(chip);
  views::Widget* bubble_widget = controller_->bubble_widget_for_testing();
  ASSERT_NE(nullptr, bubble_widget);
  EXPECT_TRUE(HasAccessibleState(chip, ax::mojom::State::kExpanded));

  // Simulate the browser window activating on mouse-down while the bubble is
  // open: the bubble closes via deactivation, releasing the pressed lock so
  // MenuButtonController records `menu_closed_time_`.
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);
  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_TRUE(HasAccessibleState(chip, ax::mojom::State::kCollapsed));
  destroyed_waiter.Wait();

  // Immediately pressing the chip within `kMinimumTimeBetweenButtonClicks`
  // must NOT reopen the bubble.
  ClickChip(chip);
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());

  // Advancing past `kMinimumTimeBetweenButtonClicks` allows reopening.
  task_environment()->FastForwardBy(views::kMinimumTimeBetweenButtonClicks);
  ClickChip(chip);
  EXPECT_NE(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_TRUE(HasAccessibleState(chip, ax::mojom::State::kExpanded));
}

TEST_F(AgentSharedTabsChipTest,
       DeactivatingBubbleClosesAsynchronouslyWithoutCrash) {
  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  views::Widget* bubble_widget = controller_->bubble_widget_for_testing();
  ASSERT_NE(nullptr, bubble_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(bubble_widget);

  bubble_widget->CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_EQ(nullptr, controller_->bubble_for_testing());
  destroyed_waiter.Wait();
}

TEST_F(AgentSharedTabsChipTest, UnloadingAgentClosesOpenBubble) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"1 tab", chip->GetText());
  ClickChip(chip);
  ASSERT_NE(nullptr, controller_->bubble_widget_for_testing());

  service_->SetAgentsForTesting({});
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_EQ(nullptr, controller_->bubble_for_testing());
  EXPECT_EQ(u"0 tabs", chip->GetText());
}

TEST_F(AgentSharedTabsChipTest, NoOpRefreshPreservesBubbleButtonsAndFocus) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));
  FakeTab other_tab = CreateFakeTab(u"Other", GURL("https://other.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());
  views::Button* initial_row_button = FindTabRowButton(list->children()[0]);
  views::MdTextButton* initial_stop_button =
      FindStopButton(list->children()[0]);
  ASSERT_NE(nullptr, initial_row_button);
  ASSERT_NE(nullptr, initial_stop_button);
  initial_stop_button->RequestFocus();
  EXPECT_TRUE(initial_stop_button->HasFocus());

  // Unrelated AgentService mutations trigger OnAgentsChanged() without
  // changing conv-a's snapshot; the bubble must not rebuild its buttons or
  // drop keyboard focus.
  Agent::Conversation::Task other_task;
  other_task.title = u"Other Task";
  other_task.permissions.allowed_write_tabs.insert(other_tab.handle());
  ASSERT_TRUE(service_->StartTask(kOtherExtensionId, "conv-other",
                                  std::move(other_task)));

  ASSERT_EQ(1u, list->children().size());
  EXPECT_EQ(initial_row_button, FindTabRowButton(list->children()[0]));
  EXPECT_EQ(initial_stop_button, FindStopButton(list->children()[0]));
  EXPECT_TRUE(initial_stop_button->HasFocus());
}

TEST_F(AgentSharedTabsChipTest,
       DestroyingChipViewBeforeControllerClosesBubble) {
  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  ASSERT_NE(nullptr, controller_->bubble_widget_for_testing());

  // Destroying the anchor widget before the controller must close the bubble
  // safely without leaving dangling pointers.
  widget_.reset();
  EXPECT_EQ(nullptr, controller_->bubble_widget_for_testing());
  EXPECT_EQ(nullptr, controller_->bubble_for_testing());
  controller_->SetPane(kOtherExtensionId, "conv-other");
}

TEST_F(AgentSharedTabsChipTest,
       HoveringTabRowUsesInkDropContainerWithoutPromotingButtonLayer) {
  FakeTab tab1 = CreateFakeTab(u"Docs", GURL("https://docs.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(tab1.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());

  views::Button* row_button = FindTabRowButton(list->children()[0]);
  ASSERT_NE(nullptr, row_button);
  views::test::RunScheduledLayout(controller_->bubble_widget_for_testing());
  ASSERT_FALSE(row_button->size().IsEmpty());

  views::InkDropContainerView* ink_drop_container = nullptr;
  for (views::View* child : row_button->children()) {
    if (auto* container =
            views::AsViewClass<views::InkDropContainerView>(child)) {
      ink_drop_container = container;
      break;
    }
  }
  ASSERT_NE(nullptr, ink_drop_container);

  // Trigger the hover ink drop so InkDropHost calls AddLayerToRegion().
  // TabRowButton must delegate to its InkDropContainerView rather than
  // promoting itself to a non-opaque layer (which trips Label::PaintText()'s
  // subpixel-opacity DCHECK).
  views::InkDrop::Get(row_button)->GetInkDrop()->SetHovered(true);
  EXPECT_TRUE(ink_drop_container->GetVisible());
  EXPECT_NE(nullptr, ink_drop_container->layer());
  EXPECT_EQ(nullptr, row_button->layer());

  // Paint the entire bubble tree including layer-backed viewports to verify
  // row labels actually paint cleanly while hovered.
  EXPECT_GT(
      PaintViewTree(controller_->bubble_widget_for_testing()->GetRootView()),
      0);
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

TEST_F(AgentSharedTabsChipTest, StopRevocationClearsAgentCreatedTab) {
  FakeTab created_tab =
      CreateFakeTab(u"Created", GURL("https://created.example/"));
  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));
  service_->RecordAgentCreatedTab(kExtensionId, created_tab.handle(), "conv-a");
  ASSERT_TRUE(
      service_->IsTabCreatedByAgent(kExtensionId, created_tab.handle()));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ASSERT_EQ(u"1 tab", chip->GetText());

  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(1u, list->children().size());

  views::MdTextButton* stop_button = FindStopButton(list->children()[0]);
  ASSERT_NE(nullptr, stop_button);
  views::test::ButtonTestApi(stop_button)
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(),
                                  ui::EF_LEFT_MOUSE_BUTTON, 0));

  EXPECT_EQ(u"0 tabs", chip->GetText());
  EXPECT_FALSE(
      service_->IsTabCreatedByAgent(kExtensionId, created_tab.handle()));
}

TEST_F(AgentSharedTabsChipTest,
       UntitledTabOmitsDuplicateOriginAndElidesLongOriginHead) {
  FakeTab untitled_tab = CreateFakeTab(u"", GURL("https://untitled.example/"));
  FakeTab long_origin_tab = CreateFakeTab(
      u"Account",
      GURL("https://accounts.google.com.padding.subdomain.evil.example/"));

  Agent::Conversation::Task task_a;
  task_a.title = u"Task A";
  task_a.permissions.allowed_read_tabs.insert(untitled_tab.handle());
  task_a.permissions.allowed_write_tabs.insert(long_origin_tab.handle());
  ASSERT_TRUE(service_->StartTask(kExtensionId, "conv-a", std::move(task_a)));

  AgentSharedTabsChip* chip = CreateChipInWidget("conv-a");
  ClickChip(chip);
  AgentSharedTabsBubbleView* bubble = controller_->bubble_for_testing();
  ASSERT_NE(nullptr, bubble);
  views::View* list = bubble->tab_list_container_for_testing();
  ASSERT_EQ(2u, list->children().size());

  auto collect_labels = [](views::View* root) {
    std::vector<views::Label*> out;
    std::vector<views::View*> stack = {root};
    while (!stack.empty()) {
      views::View* cur = stack.back();
      stack.pop_back();
      if (auto* label = views::AsViewClass<views::Label>(cur)) {
        out.push_back(label);
      }
      for (views::View* child : cur->children()) {
        stack.push_back(child);
      }
    }
    return out;
  };

  for (views::View* row : list->children()) {
    views::Button* row_button = FindTabRowButton(row);
    ASSERT_NE(nullptr, row_button);
    const std::u16string name = GetAccessibleName(row_button);
    if (name.starts_with(u"untitled.example")) {
      // Untitled tab falls back to its origin as title and omits the duplicate
      // origin on the secondary line.
      EXPECT_EQ(u"untitled.example, Reading", name);
      auto labels = collect_labels(row_button);
      int visible_origin_labels = 0;
      for (views::Label* label : labels) {
        if (label->GetVisible() && label->GetText() == u"untitled.example") {
          ++visible_origin_labels;
        }
      }
      EXPECT_EQ(1, visible_origin_labels);
    } else {
      EXPECT_EQ(
          u"Account, accounts.google.com.padding.subdomain.evil.example · "
          u"Controlling",
          name);
      auto labels = collect_labels(row_button);
      bool found_head_elided_origin = false;
      bool found_visible_access = false;
      for (views::Label* label : labels) {
        if (label->GetText() ==
            u"accounts.google.com.padding.subdomain.evil.example") {
          EXPECT_EQ(gfx::ELIDE_HEAD, label->GetElideBehavior());
          found_head_elided_origin = true;
        }
        if (label->GetVisible() && label->GetText() == u"Controlling") {
          found_visible_access = true;
        }
      }
      EXPECT_TRUE(found_head_elided_origin);
      EXPECT_TRUE(found_visible_access);
    }
  }
}

}  // namespace
}  // namespace agents
