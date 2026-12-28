// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/themes/theme_helper.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_drawing_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::_;

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionIdB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kExtensionIdC[] = "cccccccccccccccccccccccccccccccc";

class AgentToolbarButtonsContainerTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    SetShowNotificationCenterButton(true);
    ON_CALL(browser_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(browser_, GetSessionID())
        .WillByDefault(testing::ReturnRef(session_id_));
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
  AgentToolbarButtonsContainer* CreateContainerInWidget(
      AgentToolbarButtonsContainer::Style style =
          AgentToolbarButtonsContainer::Style::kToolbar) {
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* container =
        widget_->SetContentsView(std::make_unique<AgentToolbarButtonsContainer>(
            &browser_, *service_, style));
    widget_->Show();
    widget_->LayoutRootViewIfNecessary();
    return container;
  }

  // Returns the container's agent buttons of type `T`.
  template <typename T = AgentToolbarButton>
  std::vector<T*> GetButtons(AgentToolbarButtonsContainer* container) {
    std::vector<T*> buttons;
    for (views::View* child : container->children()) {
      if (auto* button = views::AsViewClass<T>(child)) {
        buttons.push_back(button);
      }
    }
    return buttons;
  }

  AgentToolbarButton* GetButton(AgentToolbarButtonsContainer* container,
                                size_t index) {
    return GetButtons(container)[index];
  }

  AgentNotificationCenterToolbarButton* GetNotificationCenterButton(
      AgentToolbarButtonsContainer* container) {
    std::vector<AgentNotificationCenterToolbarButton*> buttons =
        GetButtons<AgentNotificationCenterToolbarButton>(container);
    CHECK_EQ(1u, buttons.size());
    return buttons[0];
  }

  // Replaces `extension_id`'s conversations with one that has `status`.
  void SetConversationStatus(const char* extension_id,
                             Agent::Conversation::Status status) {
    Agent::Conversation conversation;
    conversation.id = "c1";
    conversation.title = u"Research";
    conversation.status = status;
    ASSERT_TRUE(service_->SetConversations(extension_id, {conversation}));
  }

  // Sets the notification center button preference. When it is off, each agent
  // button shows its own status indicator.
  void SetShowNotificationCenterButton(bool show) {
    profile_->GetPrefs()->SetBoolean(prefs::kAgentsShowNotificationCenterButton,
                                     show);
  }

  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<AgentService> service_;
  const SessionID session_id_ = SessionID::NewUnique();
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<views::Widget> widget_;
};

TEST_F(AgentToolbarButtonsContainerTest, CreatesOneButtonPerAgent) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  ASSERT_EQ(2u, GetButtons(container).size());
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
  EXPECT_TRUE(GetButtons(container).empty());
  EXPECT_FALSE(container->GetVisible());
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
  ASSERT_EQ(2u, GetButtons(container).size());
  EXPECT_TRUE(container->GetVisible());

  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  agents.back().title = u"Agent B";
  service_->SetAgentsForTesting(std::move(agents));
  ASSERT_EQ(1u, GetButtons(container).size());
  EXPECT_TRUE(container->GetVisible());
  EXPECT_EQ(kExtensionIdB, GetButton(container, 0)->extension_id());

  service_->SetAgentsForTesting({});
  EXPECT_TRUE(GetButtons(container).empty());
  EXPECT_FALSE(container->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest, NotificationCenterButtonStartsHidden) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(GetButtons<AgentNotificationCenterToolbarButton>(container)[0]
                   ->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonIsFirstByDefault) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_TRUE(views::IsViewClass<AgentNotificationCenterToolbarButton>(
      container->children().front()));
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonIsLastAtTrailingEdge) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  container->SetNotificationCenterButtonEdge(
      AgentToolbarButtonsContainer::NotificationCenterButtonEdge::kTrailing);
  EXPECT_TRUE(views::IsViewClass<AgentNotificationCenterToolbarButton>(
      container->children().back()));
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonMovesBackToLeadingEdge) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  container->SetNotificationCenterButtonEdge(
      AgentToolbarButtonsContainer::NotificationCenterButtonEdge::kTrailing);
  container->SetNotificationCenterButtonEdge(
      AgentToolbarButtonsContainer::NotificationCenterButtonEdge::kLeading);
  EXPECT_TRUE(views::IsViewClass<AgentNotificationCenterToolbarButton>(
      container->children().front()));
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonStaysAtTrailingEdgeWhenAgentsChange) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  container->SetNotificationCenterButtonEdge(
      AgentToolbarButtonsContainer::NotificationCenterButtonEdge::kTrailing);
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  service_->SetAgentsForTesting(std::move(agents));
  EXPECT_TRUE(views::IsViewClass<AgentNotificationCenterToolbarButton>(
      container->children().back()));
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonSurvivesAgentButtonRebuild) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentNotificationCenterToolbarButton* notification_center_button =
      GetButtons<AgentNotificationCenterToolbarButton>(container)[0];
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  service_->SetAgentsForTesting(std::move(agents));
  EXPECT_EQ(notification_center_button,
            GetButtons<AgentNotificationCenterToolbarButton>(container)[0]);
}

TEST_F(AgentToolbarButtonsContainerTest,
       UpdateButtonBordersAppliesToNotificationCenterButton) {
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  container->UpdateButtonBorders(gfx::Insets::VH(6, 0));
  EXPECT_EQ(gfx::Insets::VH(6, 0),
            GetButtons<AgentNotificationCenterTabStripButton>(container)[0]
                ->GetInsets());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleUsesTabStripNotificationCenterButton) {
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  EXPECT_EQ(
      1u, GetButtons<AgentNotificationCenterTabStripButton>(container).size());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonHiddenForSeenFinishedConversation) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kFinished);
  service_->MarkConversationsSeen(kExtensionIdA);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonHiddenForSeenFailedConversation) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kFailed);
  service_->MarkConversationsSeen(kExtensionIdA);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonShowsForOngoingConversation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  EXPECT_TRUE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonShowsWorkingForOngoingConversation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  EXPECT_EQ(Agent::Status::kOngoing,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonShowsNeedsInputConversation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA,
                        Agent::Conversation::Status::kNeedsHumanInput);
  EXPECT_EQ(Agent::Status::kNeedsHumanInput,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonShowsUnseenFinishedConversation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kFinished);
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonShowsUnseenFailedConversation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kFailed);
  EXPECT_EQ(Agent::Status::kNeedsHumanInput,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonHidesWhenConversationsSeen) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kFinished);
  service_->MarkConversationsSeen(kExtensionIdA);
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonHidesWhenConversationsRemoved) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {}));
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonResetsToIdleWhenConversationsRemoved) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {}));
  EXPECT_EQ(Agent::Status::kIdle,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonHiddenByDefault) {
  profile_->GetPrefs()->ClearPref(prefs::kAgentsShowNotificationCenterButton);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest, ShowsAgentStatusIndicatorByDefault) {
  profile_->GetPrefs()->ClearPref(prefs::kAgentsShowNotificationCenterButton);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_TRUE(GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       HidesAgentStatusIndicatorWithNotificationCenterButton) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(
      GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest, PrefOffHidesNotificationCenterButton) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOffResetsNotificationCenterButtonToIdle) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  EXPECT_EQ(Agent::Status::kIdle,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest, PrefOffShowsAgentStatusIndicator) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  EXPECT_TRUE(GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOffAtCreationShowsAgentStatusIndicator) {
  SetShowNotificationCenterButton(false);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_TRUE(GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOffKeepsIdleAgentStatusIndicatorHidden) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  EXPECT_FALSE(
      GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefBackOnShowsNotificationCenterButton) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  SetShowNotificationCenterButton(true);
  EXPECT_TRUE(GetNotificationCenterButton(container)->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefBackOnRestoresNotificationCenterButtonDisplayState) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  SetShowNotificationCenterButton(true);
  EXPECT_EQ(Agent::Status::kOngoing,
            GetNotificationCenterButton(container)->GetDisplayState());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOnAtCreationDoesNotRunAgentSpinner) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_FALSE(GetButton(container, 0)->IsSpinnerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest, PrefOffStartsAgentSpinner) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  EXPECT_TRUE(GetButton(container, 0)->IsSpinnerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest, PrefBackOnStopsAgentSpinner) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  SetShowNotificationCenterButton(true);
  EXPECT_FALSE(GetButton(container, 0)->IsSpinnerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest, PrefBackOnHidesAgentStatusIndicator) {
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  SetShowNotificationCenterButton(true);
  EXPECT_FALSE(
      GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOffAppliesToRecreatedAgentButtons) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  SetShowNotificationCenterButton(false);
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  service_->SetAgentsForTesting(std::move(agents));
  SetConversationStatus(kExtensionIdB, Agent::Conversation::Status::kOngoing);
  EXPECT_TRUE(GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       PrefOnHidesRecreatedAgentButtonStatusIndicator) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  service_->SetAgentsForTesting(std::move(agents));
  SetConversationStatus(kExtensionIdB, Agent::Conversation::Status::kOngoing);
  EXPECT_FALSE(
      GetButton(container, 0)->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest, UpdatesButtonsInPlace) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);

  std::vector<Agent> agents = service_->agents();
  agents[0].title = u"Renamed";
  service_->SetAgentsForTesting(std::move(agents));
  ASSERT_EQ(2u, GetButtons(container).size());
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

class TestActionObserver : public AgentService::Observer {
 public:
  void OnAgentsChanged() override {}
  void OnFlyoutAction(const extensions::ExtensionId& extension_id,
                      const AgentService::FlyoutAction& action) override {
    last_extension_id_ = extension_id;
    last_action_ = action;
  }
  void OnEntryPointAction(
      const extensions::ExtensionId& extension_id,
      const AgentService::EntryPointAction& action) override {
    last_entry_point_extension_id_ = extension_id;
    last_entry_point_action_ = action;
  }

  const extensions::ExtensionId& last_extension_id() const {
    return last_extension_id_;
  }
  const std::optional<AgentService::FlyoutAction>& last_action() const {
    return last_action_;
  }
  const extensions::ExtensionId& last_entry_point_extension_id() const {
    return last_entry_point_extension_id_;
  }
  const std::optional<AgentService::EntryPointAction>& last_entry_point_action()
      const {
    return last_entry_point_action_;
  }

 private:
  extensions::ExtensionId last_extension_id_;
  std::optional<AgentService::FlyoutAction> last_action_;
  extensions::ExtensionId last_entry_point_extension_id_;
  std::optional<AgentService::EntryPointAction> last_entry_point_action_;
};

TEST_F(AgentToolbarButtonsContainerTest, ClickDispatchesNewFullScreenChat) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kNewFullScreenChat));
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  TestActionObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> obs(&observer);
  obs.Observe(service_.get());

  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());
  EXPECT_EQ(kExtensionIdA, observer.last_extension_id());
  ASSERT_TRUE(observer.last_action().has_value());
  EXPECT_EQ(AgentService::FlyoutAction::Type::kNewConversation,
            observer.last_action()->type);
  EXPECT_EQ(kExtensionIdA, observer.last_entry_point_extension_id());
  ASSERT_TRUE(observer.last_entry_point_action().has_value());
  EXPECT_EQ(AgentService::EntryPointAction::Type::kNewConversation,
            observer.last_entry_point_action()->type);
  EXPECT_EQ(session_id_.id(), observer.last_entry_point_action()->window_id);
  EXPECT_EQ(std::nullopt, observer.last_entry_point_action()->tab_id);
}

TEST_F(AgentToolbarButtonsContainerTest, ClickDispatchesChatAboutCurrentTab) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID expected_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  ASSERT_TRUE(expected_tab_id.is_valid());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));
  ON_CALL(browser_, GetActiveTabInterface())
      .WillByDefault(testing::Return(&mock_tab));

  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kChatAboutCurrentTab));
  TestActionObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> obs(&observer);
  obs.Observe(service_.get());

  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(container->flyout_for_testing().IsShowing());
  EXPECT_EQ(kExtensionIdA, observer.last_extension_id());
  ASSERT_TRUE(observer.last_action().has_value());
  EXPECT_EQ(AgentService::FlyoutAction::Type::kChatAboutTab,
            observer.last_action()->type);
  EXPECT_EQ(expected_tab_id.id(), observer.last_action()->tab_id);
  EXPECT_EQ(kExtensionIdA, observer.last_entry_point_extension_id());
  ASSERT_TRUE(observer.last_entry_point_action().has_value());
  EXPECT_EQ(AgentService::EntryPointAction::Type::kChatAboutTab,
            observer.last_entry_point_action()->type);
  EXPECT_EQ(session_id_.id(), observer.last_entry_point_action()->window_id);
  EXPECT_EQ(expected_tab_id.id(), observer.last_entry_point_action()->tab_id);
}

TEST_F(AgentToolbarButtonsContainerTest, SetFlyoutArrowUpdatesControllerArrow) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT,
            container->flyout_for_testing().arrow());
  container->SetFlyoutArrow(views::BubbleBorder::TOP_LEFT);
  EXPECT_EQ(views::BubbleBorder::TOP_LEFT,
            container->flyout_for_testing().arrow());
}

TEST_F(AgentToolbarButtonsContainerTest, HoverRespectsHoverBehaviorPref) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button = GetButton(container, 0);
  if (!widget_->IsActive()) {
    GTEST_SKIP() << "The test widget isn't active on this platform.";
  }

  // Default hover behavior is Off, so hovering does not start the timer.
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                        gfx::Point(), gfx::Point(),
                                        ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(button->IsShowFlyoutTimerRunningForTesting());

  // Enabling hover behavior starts the flyout timer and exit stops it.
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                        gfx::Point(), gfx::Point(),
                                        ui::EventTimeForNow(), 0, 0));
  EXPECT_TRUE(button->IsShowFlyoutTimerRunningForTesting());

  button->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseExited,
                                       gfx::Point(), gfx::Point(),
                                       ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(button->IsShowFlyoutTimerRunningForTesting());

  // Permanent hover behavior also starts the flyout timer, and CloseFlyout()
  // cancels it even when the container remains drawn.
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutPermanent));
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                        gfx::Point(), gfx::Point(),
                                        ui::EventTimeForNow(), 0, 0));
  EXPECT_TRUE(button->IsShowFlyoutTimerRunningForTesting());
  container->CloseFlyout();
  EXPECT_FALSE(button->IsShowFlyoutTimerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest,
       SetActiveSidePanelHighlightsMatchingButton) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);
  AgentToolbarButton* button_b = GetButton(container, 1);

  EXPECT_TRUE(container->HandlesAgent(kExtensionIdA));
  EXPECT_TRUE(container->HandlesAgent(kExtensionIdB));
  EXPECT_FALSE(container->HandlesAgent("cccccccccccccccccccccccccccccccc"));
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

  // Removing Agent A updates buttons in place; Agent B must retain its active
  // side panel highlight.
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdB);
  agents.back().title = u"Agent B";
  service_->SetAgentsForTesting(std::move(agents));

  ASSERT_EQ(1u, GetButtons(container).size());
  EXPECT_EQ(kExtensionIdB, GetButton(container, 0)->extension_id());
  EXPECT_TRUE(GetButton(container, 0)->is_side_panel_active());
}

TEST_F(AgentToolbarButtonsContainerTest, ClickClosesSidePanelWhenActive) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kChatAboutCurrentTab));
  MockSidePanelUI side_panel_ui(browser_.GetUnownedUserDataHost());
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();

  TestActionObserver observer;
  base::ScopedObservation<AgentService, AgentService::Observer> obs(&observer);
  obs.Observe(service_.get());

  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  ASSERT_TRUE(GetButton(container, 0)->is_side_panel_active());

  EXPECT_CALL(side_panel_ui, Close(_, _));
  views::test::ButtonTestApi(GetButton(container, 0))
      .NotifyClick(ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(),
                                  gfx::Point(), ui::EventTimeForNow(), 0, 0));
  EXPECT_FALSE(observer.last_action().has_value());
}

TEST_F(AgentToolbarButtonsContainerTest,
       ClickClearsUnseenCompletedConversations) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kNewFullScreenChat));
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

TEST_F(AgentToolbarButtonsContainerTest,
       ReflectsAgentStatusInTooltipAndSpinnerLifecycle) {
  SetShowNotificationCenterButton(false);
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button_a = GetButton(container, 0);

  EXPECT_EQ(Agent::Status::kIdle, button_a->status());
  EXPECT_EQ(u"Agent A", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A", button_a->GetViewAccessibility().GetCachedName());
  EXPECT_FALSE(button_a->StatusOverlayForTesting()->GetVisible());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());

  // Ongoing work shows the working ring and starts the spinner animation.
  Agent::Conversation ongoing;
  ongoing.id = "c1";
  ongoing.title = u"Research";
  ongoing.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {ongoing}));

  EXPECT_EQ(Agent::Status::kOngoing, button_a->status());
  EXPECT_EQ(u"Agent A - Working", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A - Working",
            button_a->GetViewAccessibility().GetCachedName());
  EXPECT_TRUE(button_a->StatusOverlayForTesting()->GetVisible());
  EXPECT_TRUE(button_a->IsSpinnerRunningForTesting());

  // Hiding the container stops the spinner timer; showing resumes it.
  container->SetVisible(false);
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());
  container->SetVisible(true);
  EXPECT_TRUE(button_a->IsSpinnerRunningForTesting());

  // Needs-human-input takes priority over ongoing and stops the spinner.
  Agent::Conversation approval;
  approval.id = "c2";
  approval.title = u"Approve";
  approval.status = Agent::Conversation::Status::kNeedsHumanInput;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {ongoing, approval}));

  EXPECT_EQ(Agent::Status::kNeedsHumanInput, button_a->status());
  EXPECT_EQ(u"Agent A - Needs your input", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A - Needs your input",
            button_a->GetViewAccessibility().GetCachedName());
  EXPECT_TRUE(button_a->StatusOverlayForTesting()->GetVisible());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());

  // Failed takes priority over ongoing and needs-human-input.
  Agent::Conversation failed;
  failed.id = "c3";
  failed.title = u"Broken";
  failed.status = Agent::Conversation::Status::kFailed;
  ASSERT_TRUE(
      service_->SetConversations(kExtensionIdA, {ongoing, approval, failed}));

  EXPECT_EQ(Agent::Status::kFailed, button_a->status());
  EXPECT_EQ(u"Agent A - Failed", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A - Failed",
            button_a->GetViewAccessibility().GetCachedName());
  EXPECT_TRUE(button_a->StatusOverlayForTesting()->GetVisible());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());

  // Completing all conversations transitions to unseen completed.
  Agent::Conversation finished;
  finished.id = "c1";
  finished.title = u"Research";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));

  EXPECT_EQ(Agent::Status::kUnseenCompleted, button_a->status());
  EXPECT_EQ(u"Agent A - Completed", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A - Completed",
            button_a->GetViewAccessibility().GetCachedName());
  EXPECT_TRUE(button_a->StatusOverlayForTesting()->GetVisible());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());

  // Clicking the button clears unseen completed notifications back to idle.
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kNewFullScreenChat));
  views::test::ButtonTestApi(button_a).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(Agent::Status::kIdle, button_a->status());
  EXPECT_EQ(u"Agent A", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A", button_a->GetViewAccessibility().GetCachedName());
  EXPECT_FALSE(button_a->StatusOverlayForTesting()->GetVisible());

  // Clicking the button also clears unseen failed notifications back to idle.
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {failed}));
  ASSERT_EQ(Agent::Status::kFailed, button_a->status());
  views::test::ButtonTestApi(button_a).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(Agent::Status::kIdle, button_a->status());
  EXPECT_EQ(u"Agent A", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A", button_a->GetViewAccessibility().GetCachedName());
  EXPECT_FALSE(button_a->StatusOverlayForTesting()->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest, PaintsStatusOverlayForEachState) {
  SetShowNotificationCenterButton(false);
  auto disable_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button = GetButton(container, 0);
  views::View* overlay = button->StatusOverlayForTesting();
  ASSERT_TRUE(overlay);
  ASSERT_FALSE(overlay->bounds().IsEmpty());
  const gfx::Rect overlay_bounds = overlay->GetLocalBounds();
  const gfx::Rect bottom_right_quadrant(
      overlay_bounds.width() / 2, overlay_bounds.height() / 2,
      overlay_bounds.width() - overlay_bounds.width() / 2,
      overlay_bounds.height() - overlay_bounds.height() / 2);

  auto count_matching_pixels = [](const SkBitmap& bitmap, const gfx::Rect& rect,
                                  SkColor target) {
    int count = 0;
    for (int y = rect.y(); y < rect.bottom(); ++y) {
      for (int x = rect.x(); x < rect.right(); ++x) {
        if (bitmap.getColor(x, y) == target) {
          ++count;
        }
      }
    }
    return count;
  };

  const ui::ColorProvider* color_provider = button->GetColorProvider();
  ASSERT_TRUE(color_provider);
  const SkColor primary_color = color_provider->GetColor(ui::kColorSysPrimary);
  const SkColor completed_color =
      color_provider->GetColor(ui::kColorAlertLowSeverity);
  const SkColor error_color = color_provider->GetColor(ui::kColorSysError);

  // Idle paints neither the working ring nor corner badges.
  const SkBitmap idle_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_EQ(0,
            count_matching_pixels(idle_bitmap, overlay_bounds, primary_color));
  EXPECT_EQ(
      0, count_matching_pixels(idle_bitmap, overlay_bounds, completed_color));
  EXPECT_EQ(0, count_matching_pixels(idle_bitmap, overlay_bounds, error_color));

  // Ongoing paints the primary-colored rotating arc and leading dot.
  Agent::Conversation ongoing;
  ongoing.id = "c1";
  ongoing.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {ongoing}));
  const SkBitmap ongoing_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(ongoing_bitmap, overlay_bounds, primary_color), 10);

  // Unseen completed paints the green corner badge over the bottom-right
  // corner of the overlay.
  Agent::Conversation finished;
  finished.id = "c1";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));
  const SkBitmap finished_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(count_matching_pixels(finished_bitmap, bottom_right_quadrant,
                                  completed_color),
            10);

  // Needs human input paints the blue corner badge over the bottom-right
  // corner of the overlay.
  Agent::Conversation needs_input;
  needs_input.id = "c1";
  needs_input.status = Agent::Conversation::Status::kNeedsHumanInput;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {needs_input}));
  const SkBitmap input_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(input_bitmap, bottom_right_quadrant, primary_color),
      10);

  // Failed paints the error corner badge over the bottom-right corner of the
  // overlay.
  Agent::Conversation failed;
  failed.id = "c1";
  failed.status = Agent::Conversation::Status::kFailed;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {failed}));
  const SkBitmap failed_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(failed_bitmap, bottom_right_quadrant, error_color),
      10);
}

TEST_F(AgentToolbarButtonsContainerTest,
       StatusOverlayLayerStaysAboveImageAndInkDropWhenHighlighted) {
  Agent::Conversation finished;
  finished.id = "c1";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));

  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button = GetButton(container, 0);
  views::View* overlay = button->StatusOverlayForTesting();
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->layer());
  EXPECT_FALSE(overlay->layer()->fills_bounds_opaquely());

  // Activating an anchor highlight (as occurs on hover, press, or open flyout /
  // side panel) triggers LabelButton::AddLayerToRegion(), which creates a
  // ui::Layer on image_container_view() and ink_drop_container(). The overlay
  // must stay stacked above every sibling layer in the shared parent layer.
  button->SetSidePanelActive(true);

  ui::Layer* overlay_layer = overlay->layer();
  ui::Layer* parent_layer = overlay_layer->parent();
  ASSERT_TRUE(parent_layer);
  const auto& layer_children = parent_layer->children();
  const auto overlay_it = std::ranges::find(layer_children, overlay_layer);
  ASSERT_NE(overlay_it, layer_children.end());
  const size_t overlay_index =
      static_cast<size_t>(std::distance(layer_children.begin(), overlay_it));

  int sibling_layer_count = 0;
  for (views::View* child : button->children()) {
    if (child == overlay) {
      continue;
    }
    for (ui::Layer* sibling_layer : child->GetLayersInOrder()) {
      if (sibling_layer->parent() != parent_layer) {
        continue;
      }
      ++sibling_layer_count;
      const auto sibling_it = std::ranges::find(layer_children, sibling_layer);
      ASSERT_NE(sibling_it, layer_children.end());
      const size_t sibling_index = static_cast<size_t>(
          std::distance(layer_children.begin(), sibling_it));
      EXPECT_LT(sibling_index, overlay_index);
    }
  }
  EXPECT_GT(sibling_layer_count, 0);
}

TEST_F(AgentToolbarButtonsContainerTest, SetCanShowHidesAndRestoresContainer) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  ASSERT_TRUE(container->GetVisible());

  container->SetCanShow(false);
  EXPECT_FALSE(container->can_show());
  EXPECT_FALSE(container->GetVisible());

  // Updating agents while disallowed keeps the container hidden.
  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdA);
  agents.back().title = u"Agent A";
  service_->SetAgentsForTesting(std::move(agents));
  EXPECT_EQ(1u, GetButtons(container).size());
  EXPECT_FALSE(container->GetVisible());

  container->SetCanShow(true);
  EXPECT_TRUE(container->can_show());
  EXPECT_TRUE(container->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleMatchesGlicButtonStyling) {
  ON_CALL(browser_, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto paint_as_active_lock = widget_->LockPaintAsActive();
  container->UpdateButtonBorders(gfx::Insets::VH(6, 0));
  widget_->LayoutRootViewIfNecessary();

  ASSERT_EQ(2u, GetButtons<AgentTabStripButton>(container).size());
  auto* button_a = GetButtons<AgentTabStripButton>(container)[0];
  auto* button_b = GetButtons<AgentTabStripButton>(container)[1];
  ASSERT_TRUE(button_a);
  ASSERT_TRUE(button_b);

  EXPECT_EQ(TabStripControlButton::kButtonSize,
            button_a->GetContentsBounds().size());
  EXPECT_EQ(10, button_a->GetCornerRadius());
  EXPECT_EQ(10, button_a->GetLeftCornerRadius());
  EXPECT_EQ(10, button_a->GetRightCornerRadius());
  EXPECT_EQ(ui::kColorSysBase, button_a->GetBackgroundColor());
  EXPECT_EQ(ui::kColorSysOnSurface, button_a->GetForegroundColor());
  EXPECT_EQ(gfx::Insets::VH(6, 0), button_a->GetInsets());
  EXPECT_EQ(6, button_b->x() - button_a->bounds().right());

  const gfx::Size expected_icon_size(TabStripControlButton::kIconSize,
                                     TabStripControlButton::kIconSize);
  EXPECT_EQ(expected_icon_size,
            button_a->GetImage(views::Button::STATE_NORMAL).size());
  EXPECT_EQ(expected_icon_size,
            button_b->GetImage(views::Button::STATE_NORMAL).size());
  EXPECT_FALSE(button_a->GetFlipCanvasOnPaintForRTLUI());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStylePreservesBorderInsetsAcrossRebuilds) {
  service_->SetAgentsForTesting({});
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  container->UpdateButtonBorders(gfx::Insets::VH(6, 0));

  std::vector<Agent> agents;
  agents.emplace_back(kExtensionIdA);
  agents.back().title = u"Agent A";
  service_->SetAgentsForTesting(std::move(agents));

  ASSERT_EQ(1u, GetButtons<AgentTabStripButton>(container).size());
  auto* button = GetButtons<AgentTabStripButton>(container)[0];
  ASSERT_TRUE(button);
  EXPECT_EQ(gfx::Insets::VH(6, 0), button->GetInsets());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleAppliesCustomExtensionThemeFallback) {
  class FakeThemeService : public ThemeService {
   public:
    explicit FakeThemeService(Profile* profile)
        : ThemeService(profile, GetFakeThemeHelper()) {}

    bool UsingExtensionTheme() const override {
      return is_using_extension_theme_;
    }
    void set_using_extension_theme(bool value) {
      is_using_extension_theme_ = value;
    }

   private:
    static const ThemeHelper& GetFakeThemeHelper() {
      static base::NoDestructor<ThemeHelper> helper;
      return *helper;
    }

    bool is_using_extension_theme_ = false;
  };

  FakeThemeService* fake_theme_service = nullptr;
  ThemeServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](FakeThemeService** out_service, content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<FakeThemeService>(
                Profile::FromBrowserContext(context));
            *out_service = service.get();
            return service;
          },
          &fake_theme_service));
  ON_CALL(browser_, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));

  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto paint_as_active_lock = widget_->LockPaintAsActive();
  auto* button = GetButtons<AgentTabStripButton>(container)[0];
  ASSERT_TRUE(button);
  ASSERT_TRUE(fake_theme_service);

  EXPECT_EQ(ui::kColorSysBase, button->GetBackgroundColor());
  EXPECT_EQ(ui::kColorSysOnSurface, button->GetForegroundColor());

  fake_theme_service->set_using_extension_theme(true);
  button->OnThemeChanged();
  EXPECT_EQ(kColorNewTabButtonCRBackgroundFrameActive,
            button->GetBackgroundColor());
  EXPECT_EQ(kColorTabForegroundInactiveFrameActive,
            button->GetForegroundColor());

  fake_theme_service->set_using_extension_theme(false);
  button->OnThemeChanged();
  EXPECT_EQ(ui::kColorSysBase, button->GetBackgroundColor());
  EXPECT_EQ(ui::kColorSysOnSurface, button->GetForegroundColor());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleClickPreservesActiveSidePanelHighlight) {
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode normal_animations(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  MockSidePanelUI side_panel_ui(browser_.GetUnownedUserDataHost());
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto* button_a = GetButtons<AgentTabStripButton>(container)[0];
  ASSERT_TRUE(button_a);

  // Even under the default kOpenFlyout left-click action, clicking an active
  // side-panel button closes the side panel, and NotifyClick must not clobber
  // ACTIVATED with ACTION_TRIGGERED while the highlight remains active.
  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  ASSERT_TRUE(button_a->is_side_panel_active());
  ASSERT_EQ(
      views::InkDropState::ACTIVATED,
      views::InkDrop::Get(button_a)->GetInkDrop()->GetTargetInkDropState());

  EXPECT_CALL(side_panel_ui, Close(_, _));
  views::test::ButtonTestApi(button_a).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(
      views::InkDropState::ACTIVATED,
      views::InkDrop::Get(button_a)->GetInkDrop()->GetTargetInkDropState());

  // When no side panel is active, clicking with a non-flyout action plays the
  // standard tab strip button ripple. On platforms without ink drop ripples
  // (macOS), the zero-duration ACTION_TRIGGERED ripple immediately settles to
  // HIDDEN.
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kChatAboutCurrentTab));
  container->SetActiveSidePanelExtensionId(std::nullopt);
  views::test::ButtonTestApi(button_a).NotifyClick(
      ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                     ui::EventTimeForNow(), 0, 0));
  EXPECT_EQ(
      views::PlatformStyle::kUseRipples ? views::InkDropState::ACTION_TRIGGERED
                                        : views::InkDropState::HIDDEN,
      views::InkDrop::Get(button_a)->GetInkDrop()->GetTargetInkDropState());

  // When a flyout's anchor highlight is active (without an active side panel),
  // NotifyClick must preserve ACTIVATED instead of firing ACTION_TRIGGERED.
  {
    auto flyout_highlight = button_a->AddAnchorHighlight();
    ASSERT_FALSE(button_a->is_side_panel_active());
    ASSERT_EQ(
        views::InkDropState::ACTIVATED,
        views::InkDrop::Get(button_a)->GetInkDrop()->GetTargetInkDropState());
    views::test::ButtonTestApi(button_a).NotifyClick(
        ui::MouseEvent(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       ui::EventTimeForNow(), 0, 0));
    EXPECT_EQ(
        views::InkDropState::ACTIVATED,
        views::InkDrop::Get(button_a)->GetInkDrop()->GetTargetInkDropState());
  }

  // Hover starts the flyout timer when enabled and hiding the container
  // cancels it.
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
  ui::MouseEvent enter(ui::EventType::kMouseEntered, gfx::Point(), gfx::Point(),
                       ui::EventTimeForNow(), 0, 0);
  button_a->OnMouseEntered(enter);
  EXPECT_TRUE(button_a->IsShowFlyoutTimerRunningForTesting());
  container->SetCanShow(false);
  EXPECT_FALSE(button_a->IsShowFlyoutTimerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleUpdateButtonBordersResetsSpacingOnEmptyInsets) {
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto* button_a = GetButtons<AgentTabStripButton>(container)[0];
  auto* button_b = GetButtons<AgentTabStripButton>(container)[1];
  ASSERT_TRUE(button_a);
  ASSERT_TRUE(button_b);

  container->UpdateButtonBorders(gfx::Insets::VH(8, 0));
  widget_->LayoutRootViewIfNecessary();
  EXPECT_EQ(gfx::Insets::VH(8, 0), button_a->GetInsets());
  EXPECT_EQ(8, button_b->x() - button_a->bounds().right());

  // Re-applying identical insets is a no-op.
  container->UpdateButtonBorders(gfx::Insets::VH(8, 0));
  widget_->LayoutRootViewIfNecessary();
  EXPECT_EQ(gfx::Insets::VH(8, 0), button_a->GetInsets());
  EXPECT_EQ(8, button_b->x() - button_a->bounds().right());

  // Resetting to empty insets clears button borders and restores default 6px
  // spacing.
  container->UpdateButtonBorders(gfx::Insets());
  widget_->LayoutRootViewIfNecessary();
  EXPECT_EQ(gfx::Insets(), button_a->GetInsets());
  EXPECT_EQ(6, button_b->x() - button_a->bounds().right());
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleRendersStatusOverlayInsideContentsBounds) {
  SetShowNotificationCenterButton(false);
  auto rich_animation = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ON_CALL(browser_, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto paint_as_active_lock = widget_->LockPaintAsActive();
  container->UpdateButtonBorders(gfx::Insets::VH(6, 0));
  widget_->LayoutRootViewIfNecessary();

  auto* button_a = GetButtons<AgentTabStripButton>(container)[0];
  ASSERT_TRUE(button_a);
  views::View* overlay = button_a->StatusOverlayForTesting();
  ASSERT_TRUE(overlay);
  EXPECT_EQ(button_a->GetContentsBounds(), overlay->bounds());
  EXPECT_EQ(TabStripControlButton::kButtonSize, overlay->size());
  EXPECT_FALSE(overlay->GetVisible());

  // Changing border insets repositions the status overlay to the new contents
  // bounds.
  container->UpdateButtonBorders(gfx::Insets::VH(8, 0));
  widget_->LayoutRootViewIfNecessary();
  EXPECT_EQ(button_a->GetContentsBounds(), overlay->bounds());

  const gfx::Rect overlay_bounds = overlay->GetLocalBounds();
  const gfx::Rect bottom_right_quadrant(
      overlay_bounds.width() / 2, overlay_bounds.height() / 2,
      overlay_bounds.width() - overlay_bounds.width() / 2,
      overlay_bounds.height() - overlay_bounds.height() / 2);

  auto count_matching_pixels = [](const SkBitmap& bitmap, const gfx::Rect& rect,
                                  SkColor target) {
    int count = 0;
    for (int y = rect.y(); y < rect.bottom(); ++y) {
      for (int x = rect.x(); x < rect.right(); ++x) {
        if (bitmap.getColor(x, y) == target) {
          ++count;
        }
      }
    }
    return count;
  };

  const ui::ColorProvider* color_provider = button_a->GetColorProvider();
  ASSERT_TRUE(color_provider);
  const SkColor primary_color = color_provider->GetColor(ui::kColorSysPrimary);
  const SkColor completed_color =
      color_provider->GetColor(ui::kColorAlertLowSeverity);
  const SkColor active_halo_color =
      color_provider->GetColor(button_a->GetBackgroundColor());

  Agent::Conversation ongoing;
  ongoing.id = "c1";
  ongoing.status = Agent::Conversation::Status::kOngoing;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {ongoing}));
  EXPECT_EQ(Agent::Status::kOngoing, button_a->status());
  EXPECT_EQ(u"Agent A - Working", button_a->GetTooltipText());
  EXPECT_TRUE(overlay->GetVisible());
  EXPECT_TRUE(button_a->IsSpinnerRunningForTesting());
  const SkBitmap ongoing_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(ongoing_bitmap, overlay_bounds, primary_color), 10);

  Agent::Conversation finished;
  finished.id = "c1";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));
  EXPECT_EQ(Agent::Status::kUnseenCompleted, button_a->status());
  EXPECT_EQ(u"Agent A - Completed", button_a->GetTooltipText());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());
  const SkBitmap finished_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(count_matching_pixels(finished_bitmap, bottom_right_quadrant,
                                  completed_color),
            10);
  EXPECT_GT(count_matching_pixels(finished_bitmap, bottom_right_quadrant,
                                  active_halo_color),
            10);

  Agent::Conversation needs_input;
  needs_input.id = "c1";
  needs_input.status = Agent::Conversation::Status::kNeedsHumanInput;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {needs_input}));
  EXPECT_EQ(Agent::Status::kNeedsHumanInput, button_a->status());
  EXPECT_EQ(u"Agent A - Needs your input", button_a->GetTooltipText());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());
  const SkBitmap input_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(input_bitmap, bottom_right_quadrant, primary_color),
      10);

  const SkColor error_color = color_provider->GetColor(ui::kColorSysError);
  Agent::Conversation failed;
  failed.id = "c1";
  failed.status = Agent::Conversation::Status::kFailed;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {failed}));
  EXPECT_EQ(Agent::Status::kFailed, button_a->status());
  EXPECT_EQ(u"Agent A - Failed", button_a->GetTooltipText());
  EXPECT_EQ(u"Agent A - Failed",
            button_a->GetViewAccessibility().GetCachedName());
  EXPECT_TRUE(overlay->GetVisible());
  EXPECT_FALSE(button_a->IsSpinnerRunningForTesting());
  const SkBitmap failed_bitmap = views::test::PaintViewToBitmap(overlay);
  EXPECT_GT(
      count_matching_pixels(failed_bitmap, bottom_right_quadrant, error_color),
      10);
}

TEST_F(AgentToolbarButtonsContainerTest,
       TabStripStyleStatusOverlayLayerStaysAboveImageAndInkDrop) {
  Agent::Conversation finished;
  finished.id = "c1";
  finished.status = Agent::Conversation::Status::kFinished;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {finished}));

  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  auto* button = GetButtons<AgentTabStripButton>(container)[0];
  ASSERT_TRUE(button);
  views::View* overlay = button->StatusOverlayForTesting();
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(overlay->layer());
  EXPECT_FALSE(overlay->layer()->fills_bounds_opaquely());

  // TabStripControlButton uses LayerRegion::kAbove for its ink drop; activating
  // the anchor highlight must still keep the status overlay stacked above both
  // the image container and ink drop layers.
  button->SetSidePanelActive(true);

  ui::Layer* overlay_layer = overlay->layer();
  ui::Layer* parent_layer = overlay_layer->parent();
  ASSERT_TRUE(parent_layer);
  const auto& layer_children = parent_layer->children();
  const auto overlay_it = std::ranges::find(layer_children, overlay_layer);
  ASSERT_NE(overlay_it, layer_children.end());
  const size_t overlay_index =
      static_cast<size_t>(std::distance(layer_children.begin(), overlay_it));

  int sibling_layer_count = 0;
  for (views::View* child : button->children()) {
    if (child == overlay) {
      continue;
    }
    for (ui::Layer* sibling_layer : child->GetLayersInOrder()) {
      if (sibling_layer->parent() != parent_layer) {
        continue;
      }
      ++sibling_layer_count;
      const auto sibling_it = std::ranges::find(layer_children, sibling_layer);
      ASSERT_NE(sibling_it, layer_children.end());
      const size_t sibling_index = static_cast<size_t>(
          std::distance(layer_children.begin(), sibling_it));
      EXPECT_LT(sibling_index, overlay_index);
    }
  }
  EXPECT_GT(sibling_layer_count, 0);
}

TEST_F(AgentToolbarButtonsContainerTest,
       PreservesSurvivingButtonsOnAddAndRemove) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentNotificationCenterToolbarButton* notification_center =
      GetNotificationCenterButton(container);
  std::vector<AgentToolbarButton*> initial = GetButtons(container);
  ASSERT_EQ(2u, initial.size());
  AgentToolbarButton* original_a = initial[0];
  AgentToolbarButton* original_b = initial[1];

  std::vector<Agent> updated = service_->agents();
  Agent agent_c(kExtensionIdC);
  agent_c.title = u"Agent C";
  updated.push_back(std::move(agent_c));
  service_->SetAgentsForTesting(std::move(updated));

  std::vector<AgentToolbarButton*> after_add = GetButtons(container);
  ASSERT_EQ(3u, after_add.size());
  EXPECT_EQ(original_a, after_add[0]);
  EXPECT_EQ(original_b, after_add[1]);
  AgentToolbarButton* original_c = after_add[2];
  EXPECT_EQ(kExtensionIdC, original_c->extension_id());
  EXPECT_EQ(u"Agent C", original_c->GetTooltipText());
  EXPECT_EQ(notification_center, container->children().front());

  updated = service_->agents();
  std::erase_if(updated, [](const Agent& agent) {
    return agent.extension_id == kExtensionIdB;
  });
  updated[0].title = u"Agent A Updated";
  service_->SetAgentsForTesting(std::move(updated));

  std::vector<AgentToolbarButton*> after_remove = GetButtons(container);
  ASSERT_EQ(2u, after_remove.size());
  EXPECT_EQ(original_a, after_remove[0]);
  EXPECT_EQ(original_c, after_remove[1]);
  EXPECT_EQ(u"Agent A Updated", original_a->GetTooltipText());

  // Inserting before an existing agent places it at the sorted index while
  // keeping the notification center button on the configured edge.
  using Edge = AgentToolbarButtonsContainer::NotificationCenterButtonEdge;
  for (const Edge edge : {Edge::kLeading, Edge::kTrailing}) {
    container->SetNotificationCenterButtonEdge(edge);
    updated = service_->agents();
    Agent agent_b(kExtensionIdB);
    agent_b.title = u"Agent B";
    updated.push_back(std::move(agent_b));
    service_->SetAgentsForTesting(std::move(updated));

    std::vector<AgentToolbarButton*> after_insert = GetButtons(container);
    ASSERT_EQ(3u, after_insert.size());
    EXPECT_EQ(original_a, after_insert[0]);
    EXPECT_EQ(kExtensionIdB, after_insert[1]->extension_id());
    EXPECT_EQ(original_c, after_insert[2]);
    EXPECT_EQ(notification_center, edge == Edge::kLeading
                                       ? container->children().front()
                                       : container->children().back());

    updated = service_->agents();
    std::erase_if(updated, [](const Agent& agent) {
      return agent.extension_id == kExtensionIdB;
    });
    service_->SetAgentsForTesting(std::move(updated));
  }
}

TEST_F(AgentToolbarButtonsContainerTest,
       PreservesSurvivingHoverTimerOnAddAndRemove) {
  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsHoverBehavior,
      static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
  profile_->GetPrefs()->SetInteger(prefs::kAgentsHoverDelayMs, 300);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  if (!widget_->IsActive()) {
    GTEST_SKIP() << "The test widget isn't active on this platform.";
  }

  AgentToolbarButton* button_a = GetButtons(container)[0];
  button_a->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered,
                                          gfx::Point(), gfx::Point(),
                                          ui::EventTimeForNow(), 0, 0));
  ASSERT_TRUE(button_a->IsShowFlyoutTimerRunningForTesting());

  std::vector<Agent> updated = service_->agents();
  updated.emplace_back(kExtensionIdC).title = u"Agent C";
  service_->SetAgentsForTesting(std::move(updated));
  ASSERT_EQ(3u, GetButtons(container).size());
  AgentToolbarButton* surviving_a = GetButtons(container)[0];
  ASSERT_EQ(button_a, surviving_a);
  EXPECT_TRUE(surviving_a->IsShowFlyoutTimerRunningForTesting());

  updated = service_->agents();
  std::erase_if(updated, [](const Agent& agent) {
    return agent.extension_id == kExtensionIdB;
  });
  service_->SetAgentsForTesting(std::move(updated));
  ASSERT_EQ(2u, GetButtons(container).size());
  surviving_a = GetButtons(container)[0];
  ASSERT_EQ(button_a, surviving_a);
  EXPECT_TRUE(surviving_a->IsShowFlyoutTimerRunningForTesting());
}

TEST_F(AgentToolbarButtonsContainerTest, UnpinningHidesButtonsAndEmpty) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  ASSERT_EQ(2u, GetButtons(container).size());
  AgentToolbarButton* button_a = GetButton(container, 0);
  AgentToolbarButton* button_b = GetButton(container, 1);
  EXPECT_TRUE(container->GetVisible());
  EXPECT_TRUE(button_a->GetVisible());
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(container->HandlesAgent(kExtensionIdA));
  EXPECT_TRUE(container->HandlesAgent(kExtensionIdB));

  // Unpinning one agent hides only its button in place without rebuilding the
  // sibling button or canceling a sibling agent's pending flyout.
  const bool check_hover_timers = widget_->IsActive();
  if (check_hover_timers) {
    profile_->GetPrefs()->SetInteger(
        prefs::kAgentsHoverBehavior,
        static_cast<int>(prefs::HoverBehavior::kOpenFlyoutNotPersistent));
    ui::MouseEvent enter(ui::EventType::kMouseEntered, gfx::Point(),
                         gfx::Point(), ui::EventTimeForNow(), 0, 0);
    button_a->OnMouseEntered(enter);
    button_b->OnMouseEntered(enter);
    ASSERT_TRUE(button_a->IsShowFlyoutTimerRunningForTesting());
    ASSERT_TRUE(button_b->IsShowFlyoutTimerRunningForTesting());
  }

  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdA, false);
  ASSERT_EQ(2u, GetButtons(container).size());
  EXPECT_EQ(button_a, GetButton(container, 0));
  EXPECT_EQ(button_b, GetButton(container, 1));
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(container->HandlesAgent(kExtensionIdA));
  EXPECT_TRUE(container->GetVisible());
  if (check_hover_timers) {
    EXPECT_FALSE(button_a->IsShowFlyoutTimerRunningForTesting());
    EXPECT_TRUE(button_b->IsShowFlyoutTimerRunningForTesting());
  }

  // Unpinning the last agent hides its button, cancels its pending flyout, and
  // hides the container when the notification center button is also hidden.
  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdB, false);
  EXPECT_FALSE(button_b->GetVisible());
  if (check_hover_timers) {
    EXPECT_FALSE(button_b->IsShowFlyoutTimerRunningForTesting());
  }
  EXPECT_FALSE(container->GetVisible());

  // The notification center button keeps the container visible even when all
  // agents are unpinned.
  SetConversationStatus(kExtensionIdA, Agent::Conversation::Status::kOngoing);
  EXPECT_TRUE(GetNotificationCenterButton(container)->GetVisible());
  EXPECT_TRUE(container->GetVisible());
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {}));
  EXPECT_FALSE(GetNotificationCenterButton(container)->GetVisible());
  EXPECT_FALSE(container->GetVisible());

  // Re-pinning B then A restores both buttons in A, B order.
  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdB, true);
  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdA, true);
  ASSERT_EQ(2u, GetButtons(container).size());
  EXPECT_EQ(kExtensionIdA, GetButton(container, 0)->extension_id());
  EXPECT_EQ(kExtensionIdB, GetButton(container, 1)->extension_id());
  EXPECT_TRUE(GetButton(container, 0)->GetVisible());
  EXPECT_TRUE(GetButton(container, 1)->GetVisible());
  EXPECT_TRUE(container->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       UnpinnedAgentPopsOutWhileSidePanelActive) {
  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdA, false);
  AgentToolbarButtonsContainer* container =
      CreateContainerInWidget(AgentToolbarButtonsContainer::Style::kTabStrip);
  std::vector<AgentTabStripButton*> tab_strip_buttons =
      GetButtons<AgentTabStripButton>(container);
  ASSERT_EQ(2u, tab_strip_buttons.size());
  AgentTabStripButton* button_a = tab_strip_buttons[0];
  AgentTabStripButton* button_b = tab_strip_buttons[1];
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_TRUE(button_b->GetVisible());

  // Opening an unpinned agent's side panel pops out its button with active
  // highlight, and closing it hides the button again without recreating views.
  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  EXPECT_TRUE(button_a->GetVisible());
  EXPECT_TRUE(button_a->is_side_panel_active());
  EXPECT_TRUE(button_b->GetVisible());

  container->ClearActiveSidePanelExtensionId(kExtensionIdA);
  EXPECT_FALSE(button_a->GetVisible());
  EXPECT_FALSE(button_a->is_side_panel_active());

  // Unpinning an agent while its side panel is open keeps the button visible
  // until the side panel closes.
  container->SetActiveSidePanelExtensionId(kExtensionIdB);
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(button_b->is_side_panel_active());
  prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdB, false);
  EXPECT_TRUE(button_b->GetVisible());
  EXPECT_TRUE(button_b->is_side_panel_active());

  container->ClearActiveSidePanelExtensionId(kExtensionIdB);
  EXPECT_FALSE(button_b->GetVisible());
  EXPECT_FALSE(button_b->is_side_panel_active());
  EXPECT_FALSE(container->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       ClickingEphemeralButtonKeepsViewAliveAndHidesIt) {
  for (auto style : {AgentToolbarButtonsContainer::Style::kToolbar,
                     AgentToolbarButtonsContainer::Style::kTabStrip}) {
    SCOPED_TRACE(style == AgentToolbarButtonsContainer::Style::kToolbar
                     ? "kToolbar"
                     : "kTabStrip");
    prefs::SetAgentPinned(profile_->GetPrefs(), kExtensionIdA, false);
    MockSidePanelUI side_panel_ui(browser_.GetUnownedUserDataHost());
    AgentToolbarButtonsContainer* container = CreateContainerInWidget(style);
    container->SetActiveSidePanelExtensionId(kExtensionIdA);
    widget_->LayoutRootViewIfNecessary();

    views::LabelButton* ephemeral_button =
        style == AgentToolbarButtonsContainer::Style::kToolbar
            ? static_cast<views::LabelButton*>(GetButton(container, 0))
            : static_cast<views::LabelButton*>(
                  GetButtons<AgentTabStripButton>(container)[0]);
    ASSERT_TRUE(ephemeral_button->GetVisible());
    views::ViewTracker button_tracker(ephemeral_button);

    // Closing the side panel synchronously clears the active agent and hides
    // the ephemeral button while the mouse-release event handler is still on
    // the stack. Keeping the view alive avoids any UAF.
    EXPECT_CALL(side_panel_ui, Close(_, _)).WillOnce([container]() {
      container->ClearActiveSidePanelExtensionId(kExtensionIdA);
    });

    const gfx::Point center = ephemeral_button->GetLocalBounds().CenterPoint();
    ui::MouseEvent press(ui::EventType::kMousePressed, center, center,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    ui::MouseEvent release(ui::EventType::kMouseReleased, center, center,
                           ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    ephemeral_button->OnMousePressed(press);
    ephemeral_button->OnMouseReleased(release);

    ASSERT_EQ(ephemeral_button, button_tracker.view());
    EXPECT_FALSE(ephemeral_button->GetVisible());
    if (style == AgentToolbarButtonsContainer::Style::kTabStrip) {
      EXPECT_NE(views::InkDropState::ACTION_TRIGGERED,
                views::InkDrop::Get(ephemeral_button)
                    ->GetInkDrop()
                    ->GetTargetInkDropState());
    }
  }
}

TEST_F(AgentToolbarButtonsContainerTest,
       ActivatingPinnedAgentDoesNotOverrideLayoutHiddenContainer) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  ASSERT_TRUE(container->GetVisible());

  // Simulate a parent layout manager (e.g. ToolbarView's FlexLayout with
  // kPreferredSnapToZero) hiding the container under width pressure.
  container->SetVisible(false);
  ASSERT_FALSE(container->GetVisible());

  // Activating an already-pinned agent does not change any child button
  // visibility, so it must not override the layout-driven hidden state.
  container->SetActiveSidePanelExtensionId(kExtensionIdA);
  EXPECT_FALSE(container->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       BadgeTooltipAppliesWhenIdleAndYieldsToActiveActuation) {
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentToolbarButton* button = GetButton(container, 0);

  Agent::Badge badge;
  badge.type = Agent::Badge::Type::kDone;
  badge.tooltip = u"2 tasks ready";
  ASSERT_TRUE(service_->SetBadge(kExtensionIdA, badge));
  const std::u16string expected_custom_label = l10n_util::GetStringFUTF16(
      IDS_AGENTS_TOOLBAR_BUTTON_CUSTOM_TOOLTIP, u"Agent A", u"2 tasks ready");
  EXPECT_EQ(expected_custom_label, button->GetTooltipText());
  EXPECT_EQ(expected_custom_label,
            button->GetViewAccessibility().GetCachedName());

  // While Chrome has an active-actuation task, its working label takes
  // precedence over any partner badge tooltip.
  Agent::Conversation conv;
  conv.id = "c1";
  conv.title = u"Actuate";
  conv.status = Agent::Conversation::Status::kFinished;
  conv.unseen = false;
  ASSERT_TRUE(service_->SetConversations(kExtensionIdA, {conv}));
  ASSERT_TRUE(service_->MarkConversationsSeen(kExtensionIdA));
  Agent::Conversation::Task task;
  task.title = u"Actuate";
  task.permissions.allowed_write_tabs = {tabs::TabHandle(1)};
  ASSERT_TRUE(service_->StartTask(kExtensionIdA, "c1", task));

  badge.tooltip = u"Idle";
  ASSERT_TRUE(service_->SetBadge(kExtensionIdA, badge));
  const std::u16string expected_working_label =
      l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_WORKING, u"Agent A");
  EXPECT_EQ(expected_working_label, button->GetTooltipText());
  EXPECT_EQ(expected_working_label,
            button->GetViewAccessibility().GetCachedName());

  ASSERT_TRUE(service_->StopTask(kExtensionIdA, "c1"));
  const std::u16string expected_restored_label = l10n_util::GetStringFUTF16(
      IDS_AGENTS_TOOLBAR_BUTTON_CUSTOM_TOOLTIP, u"Agent A", u"Idle");
  EXPECT_EQ(expected_restored_label, button->GetTooltipText());
  EXPECT_EQ(expected_restored_label,
            button->GetViewAccessibility().GetCachedName());
}

TEST_F(AgentToolbarButtonsContainerTest,
       NotificationCenterButtonReflectsDeliveredNotifications) {
  SetShowNotificationCenterButton(true);
  AgentToolbarButtonsContainer* container = CreateContainerInWidget();
  AgentNotificationCenterToolbarButton* notification_center =
      GetNotificationCenterButton(container);
  ASSERT_TRUE(notification_center);
  EXPECT_FALSE(notification_center->GetVisible());

  AgentNotificationManager* manager = service_->GetNotificationManager();
  ASSERT_NE(nullptr, manager);

  AgentNotificationContent done_notif;
  done_notif.title = u"Finished";
  done_notif.type = AgentNotificationIndicatorType::kDone;
  auto delivered_id = manager->Deliver(kExtensionIdA, std::move(done_notif));
  ASSERT_TRUE(delivered_id.has_value());

  task_environment()->RunUntilIdle();
  EXPECT_TRUE(notification_center->GetVisible());
  EXPECT_EQ(Agent::Status::kUnseenCompleted,
            notification_center->GetDisplayState());

  ASSERT_TRUE(manager->RemoveDelivered(kExtensionIdA, {*delivered_id}));
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(notification_center->GetVisible());
}

TEST_F(AgentToolbarButtonsContainerTest,
       ShutdownBeforeWidgetDestroyDoesNotDangleNotificationObservation) {
  CreateContainerInWidget();
  AgentNotificationManager* manager = service_->GetNotificationManager();
  ASSERT_NE(nullptr, manager);

  AgentNotificationContent notif;
  notif.title = u"Pending";
  ASSERT_TRUE(manager->Deliver(kExtensionIdA, std::move(notif)).has_value());

  static_cast<KeyedService*>(service_.get())->Shutdown();
  EXPECT_TRUE(manager->GetDelivered(kExtensionIdA).empty());
  AgentNotificationContent post_shutdown;
  post_shutdown.title = u"Ignored";
  EXPECT_FALSE(
      manager->Deliver(kExtensionIdA, std::move(post_shutdown)).has_value());
  task_environment()->RunUntilIdle();

  // Destroying the widget after Phase-1 shutdown must safely detach the
  // container's `ScopedObservation` on `AgentNotificationManager`.
  widget_.reset();
}

}  // namespace
}  // namespace agents
