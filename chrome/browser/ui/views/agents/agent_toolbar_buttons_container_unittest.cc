// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <memory>
#include <utility>
#include <vector>

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_window_controller.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "content/public/browser/page_navigator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/models/image_model.h"
#include "ui/events/event_utils.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::_;

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

class AgentToolbarButtonsContainerTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    service_ = std::make_unique<AgentService>(profile_.get());
    Agent agent_a(kExtensionIdA);
    agent_a.title = u"Agent A";
    agent_a.website_url = GURL("https://a.example/");
    agent_a.icon = Agent::GetPlaceholderIcon();
    Agent agent_b(kExtensionIdB);
    agent_b.title = u"Agent B";
    // A raster icon larger than the toolbar icon size.
    agent_b.icon =
        ui::ImageModel::FromImageSkia(gfx::test::CreateImageSkia(128));
    std::vector<Agent> agents;
    agents.push_back(std::move(agent_a));
    agents.push_back(std::move(agent_b));
    service_->SetAgentsForTesting(std::move(agents));
  }

  void TearDown() override {
    widget_.reset();
    service_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  // Hosts a container in a widget, so that theming and layout run.
  AgentToolbarButtonsContainer* CreateContainerInWidget() {
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* container = widget_->SetContentsView(
        std::make_unique<AgentToolbarButtonsContainer>(&browser_, *service_));
    widget_->Show();
    widget_->LayoutRootViewIfNecessary();
    return container;
  }

  AgentToolbarButton* GetButton(AgentToolbarButtonsContainer* container,
                                size_t index) {
    return static_cast<AgentToolbarButton*>(container->children()[index]);
  }

  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<AgentService> service_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<views::Widget> widget_;
};

TEST_F(AgentToolbarButtonsContainerTest, CreatesOneButtonPerAgent) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  ASSERT_EQ(2u, container->children().size());
  AgentToolbarButton* button_a = GetButton(container, 0);
  AgentToolbarButton* button_b = GetButton(container, 1);
  EXPECT_EQ(kExtensionIdA, button_a->extension_id());
  EXPECT_EQ(u"Agent A", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A", button_a->GetViewAccessibility().GetCachedName());
  EXPECT_EQ(kExtensionIdB, button_b->extension_id());
  EXPECT_EQ(u"Agent B", button_b->GetTooltipText());
  EXPECT_EQ(u"Agent B", button_b->GetViewAccessibility().GetCachedName());
}

TEST_F(AgentToolbarButtonsContainerTest, NoAgents) {
  service_->SetAgentsForTesting({});
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_TRUE(container->children().empty());
}

TEST_F(AgentToolbarButtonsContainerTest, SetsIcons) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);
  AgentToolbarButton* button_b = GetButton(container, 1);
  // Vector icons are drawn at the toolbar icon size.
  const gfx::Size icon_size =
      button_a->GetImage(views::Button::STATE_NORMAL).size();
  EXPECT_FALSE(icon_size.IsEmpty());
  // The raster icon is scaled down to the same size.
  EXPECT_EQ(icon_size, button_b->GetImage(views::Button::STATE_NORMAL).size());
  EXPECT_EQ(icon_size, button_b->GetImage(views::Button::STATE_HOVERED).size());

  // Agent icons are brand icons, so they aren't mirrored in RTL.
  EXPECT_FALSE(button_a->GetFlipCanvasOnPaintForRTLUI());
}

TEST_F(AgentToolbarButtonsContainerTest, AddsAndRemovesButtonsWithAgents) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  ASSERT_EQ(2u, container->children().size());

  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  agents.back().title = u"Agent B";
  service_->SetAgentsForTesting(std::move(agents));
  ASSERT_EQ(1u, container->children().size());
  EXPECT_EQ(kExtensionIdB, GetButton(container, 0)->extension_id());

  service_->SetAgentsForTesting({});
  EXPECT_TRUE(container->children().empty());
}

TEST_F(AgentToolbarButtonsContainerTest, UpdatesButtonsInPlace) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);

  std::vector<Agent> agents = service_->agents();
  agents[0].title = u"Renamed";
  service_->SetAgentsForTesting(std::move(agents));
  ASSERT_EQ(2u, container->children().size());
  EXPECT_EQ(button_a, GetButton(container, 0));
  EXPECT_EQ(u"Renamed", button_a->GetTooltipText());
  EXPECT_EQ(u"Renamed", button_a->GetViewAccessibility().GetCachedName());
}

TEST_F(AgentToolbarButtonsContainerTest, UpdatesIconInPlace) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);
  const gfx::ImageSkia vector_image =
      button_a->GetImage(views::Button::STATE_NORMAL);
  ASSERT_FALSE(vector_image.isNull());

  // Going from the vector placeholder to a large raster icon scales the
  // raster icon to the toolbar icon size.
  std::vector<Agent> agents = service_->agents();
  agents[0].icon =
      ui::ImageModel::FromImageSkia(gfx::test::CreateImageSkia(128));
  service_->SetAgentsForTesting(std::move(agents));
  ASSERT_EQ(button_a, GetButton(container, 0));
  const gfx::ImageSkia raster_image =
      button_a->GetImage(views::Button::STATE_NORMAL);
  EXPECT_FALSE(raster_image.BackedBySameObjectAs(vector_image));
  EXPECT_EQ(vector_image.size(), raster_image.size());
}

TEST_F(AgentToolbarButtonsContainerTest, SpacesButtons) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_EQ(
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin),
      GetButton(container, 1)->x() - GetButton(container, 0)->bounds().right());
}

TEST_F(AgentToolbarButtonsContainerTest, ClickOpensAgentWebsite) {
  AgentWindowController window_controller(browser_, *service_);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  EXPECT_CALL(browser_, OpenURL(testing::Field(&content::OpenURLParams::url,
                                               GURL("https://a.example/")),
                                _));
  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());
}

TEST_F(AgentToolbarButtonsContainerTest, HoverStartsAndExitStopsFlyoutTimer) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button = GetButton(container, 0);
  if (!widget_->IsActive()) {
    GTEST_SKIP() << "The test widget isn't active on this platform.";
  }

  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                        gfx::Point(), gfx::Point(),
                                        ui::EventTimeForNow(), 0, 0));
  EXPECT_TRUE(button->IsShowFlyoutTimerRunningForTesting());

  button->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseExited,
                                       gfx::Point(), gfx::Point(),
                                       ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(button->IsShowFlyoutTimerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest,
       SetActiveSidePanelHighlightsMatchingButton) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);
  AgentToolbarButton* button_b = GetButton(container, 1);

  EXPECT_TRUE(container->HasButtonFor(kExtensionIdA));
  EXPECT_TRUE(container->HasButtonFor(kExtensionIdB));
  EXPECT_FALSE(container->HasButtonFor("cccccccccccccccccccccccccccccccc"));
  EXPECT_FALSE(button_a->is_side_panel_active());
  EXPECT_FALSE(button_b->is_side_panel_active());

  auto is_expanded = [](AgentToolbarButton* button) {
    ui::AXNodeData data;
    button->GetViewAccessibility().GetAccessibleNodeData(&data);
    return data.HasState(ax::mojom::State::kExpanded);
  };

  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  EXPECT_TRUE(button_a->is_side_panel_active());
  EXPECT_FALSE(button_b->is_side_panel_active());
  EXPECT_TRUE(is_expanded(button_a));
  EXPECT_FALSE(is_expanded(button_b));

  // Switching directly to another agent moves the active highlight.
  container->SetActiveSidePanelExtensionId(kExtensionIdB);
  EXPECT_FALSE(button_a->is_side_panel_active());
  EXPECT_TRUE(button_b->is_side_panel_active());
  EXPECT_FALSE(is_expanded(button_a));
  EXPECT_TRUE(is_expanded(button_b));

  // Clearing a non-matching extension leaves the active button intact.
  container->ClearActiveSidePanelExtensionId(kExtensionIdA);
  EXPECT_TRUE(button_b->is_side_panel_active());

  // Clearing the matching extension resets the active highlight.
  container->ClearActiveSidePanelExtensionId(kExtensionIdB);
  EXPECT_FALSE(button_a->is_side_panel_active());
  EXPECT_FALSE(button_b->is_side_panel_active());
  EXPECT_FALSE(is_expanded(button_b));
}

TEST_F(AgentToolbarButtonsContainerTest, ActiveSidePanelSurvivesButtonRebuild) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  container->SetActiveSidePanelExtensionId(kExtensionIdB);
  ASSERT_TRUE(GetButton(container, 1)->is_side_panel_active());

  // Removing Agent A forces UpdateButtons() to rebuild child views; Agent B
  // must retain its active side panel highlight.
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  agents.back().title = u"Agent B";
  service_->SetAgentsForTesting(std::move(agents));

  ASSERT_EQ(1u, container->children().size());
  EXPECT_EQ(kExtensionIdB, GetButton(container, 0)->extension_id());
  EXPECT_TRUE(GetButton(container, 0)->is_side_panel_active());
}

TEST_F(AgentToolbarButtonsContainerTest, ClickClosesSidePanelWhenActive) {
  AgentWindowController window_controller(browser_, *service_);
  MockSidePanelUI side_panel_ui(browser_.GetUnownedUserDataHost());
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  ASSERT_TRUE(GetButton(container, 0)->is_side_panel_active());

  EXPECT_CALL(side_panel_ui, Close(_, _));
  EXPECT_CALL(browser_, OpenURL(_, _)).Times(0);
  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
}

TEST_F(AgentToolbarButtonsContainerTest,
       ClickClearsUnseenCompletedConversations) {
  Agent::Conversation finished;
  finished.id = "done";
  finished.title = u"Done";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));
  ASSERT_TRUE(service_->SetConversations(kExtensionIdB, {finished}));
  ASSERT_EQ(Agent::Status::kUnseenCompleted,
            service_->GetAgent(kExtensionIdA)->GetStatus());
  ASSERT_EQ(Agent::Status::kUnseenCompleted,
            service_->GetAgent(kExtensionIdB)->GetStatus());

  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));

  EXPECT_EQ(Agent::Status::kIdle,
            service_->GetAgent(kExtensionIdA)->GetStatus());
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            service_->GetAgent(kExtensionIdB)->GetStatus());
}

}  // namespace
}  // namespace agents
