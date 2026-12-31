// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar_handler.h"

#include <initializer_list>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model_factory.h"
#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar.mojom.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace {

using testing::_;
using testing::DoAll;
using testing::SaveArg;

class MockPage
    : public side_panel::customize_chrome::mojom::CustomizeToolbarClient {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<
      side_panel::customize_chrome::mojom::CustomizeToolbarClient>
  BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              SetActionPinned,
              (side_panel::customize_chrome::mojom::ActionId action_id,
               bool pinned));
  MOCK_METHOD(void, NotifyActionsUpdated, ());
  MOCK_METHOD(void,
              SetAgentSettings,
              (side_panel::customize_chrome::mojom::AgentSettingsPtr settings));

  mojo::Receiver<side_panel::customize_chrome::mojom::CustomizeToolbarClient>
      receiver_{this};
};

class MockPinnedToolbarActionsModel : public PinnedToolbarActionsModel {
 public:
  explicit MockPinnedToolbarActionsModel(Profile* profile)
      : PinnedToolbarActionsModel(profile) {}
  MOCK_METHOD(bool, Contains, (actions::ActionId action_id), (const));
  MOCK_METHOD(const std::vector<actions::ActionId>&,
              PinnedActionIds,
              (),
              (const));
  MOCK_METHOD(void,
              UpdatePinnedState,
              (actions::ActionId action_id, const bool should_pin));
  MOCK_METHOD(void, ResetToDefault, ());

  MOCK_METHOD(void, AddObserver, (PinnedToolbarActionsModel::Observer*));
  MOCK_METHOD(void, RemoveObserver, (PinnedToolbarActionsModel::Observer*));
};

template <typename MojomEnum, typename CppEnum>
void ExpectEnumRoundTrip(std::initializer_list<CppEnum> values) {
  for (CppEnum value : values) {
    CppEnum out;
    ASSERT_TRUE(mojo::test::SerializeAndDeserialize<MojomEnum>(value, out));
    EXPECT_EQ(value, out);
  }
}

}  // namespace

class CustomizeToolbarHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  CustomizeToolbarHandlerTest() = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            PinnedToolbarActionsModelFactory::GetInstance(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  testing::NiceMock<MockPinnedToolbarActionsModel>>(
                  Profile::FromBrowserContext(context));
            })},
        TestingProfile::TestingFactory{
            TemplateURLServiceFactory::GetInstance(),
            base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor)}};
  }

  void SetUp() override {
    InitializeActionIdStringMapping();
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(mock_browser_window_, GetProfile())
        .WillByDefault(testing::Return(profile()));

    webui::SetBrowserWindowInterface(web_contents(), &mock_browser_window_);

    mock_pinned_toolbar_actions_model_ =
        static_cast<MockPinnedToolbarActionsModel*>(
            PinnedToolbarActionsModelFactory::GetForProfile(profile()));

    EXPECT_CALL(mock_pinned_toolbar_actions_model(), AddObserver)
        .Times(testing::AtLeast(1))
        .WillOnce(SaveArg<0>(&pinned_toolbar_actions_model_observer_))
        .WillRepeatedly(testing::Return());

    handler_ = std::make_unique<CustomizeToolbarHandler>(
        mojo::PendingReceiver<
            side_panel::customize_chrome::mojom::CustomizeToolbarHandler>(),
        mock_page_.BindAndGetRemote(), web_contents());
    mock_page_.FlushForTesting();
    EXPECT_EQ(handler_.get(), pinned_toolbar_actions_model_observer_);

    task_environment()->RunUntilIdle();

    auto* const template_url_service =
        TemplateURLServiceFactory::GetForProfile(profile());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
  }

  void TearDown() override {
    webui::SetBrowserWindowInterface(web_contents(), nullptr);
    pinned_toolbar_actions_model_observer_ = nullptr;
    handler_.reset();
    mock_pinned_toolbar_actions_model_ = nullptr;
    actions::ActionIdMap::ResetMapsForTesting();
    testing::Mock::VerifyAndClear(&mock_browser_window_);

    ChromeRenderViewHostTestHarness::TearDown();
  }

  CustomizeToolbarHandler& handler() { return *handler_; }
  MockPinnedToolbarActionsModel& mock_pinned_toolbar_actions_model() {
    return *mock_pinned_toolbar_actions_model_;
  }
  PinnedToolbarActionsModel::Observer* pinned_toolbar_actions_model_observer() {
    return pinned_toolbar_actions_model_observer_;
  }

 protected:
  testing::NiceMock<MockPage> mock_page_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_;

  raw_ptr<MockPinnedToolbarActionsModel> mock_pinned_toolbar_actions_model_;
  raw_ptr<PinnedToolbarActionsModel::Observer>
      pinned_toolbar_actions_model_observer_;
  std::unique_ptr<CustomizeToolbarHandler> handler_;
};

TEST_F(CustomizeToolbarHandlerTest, ListCategories) {
  std::vector<side_panel::customize_chrome::mojom::CategoryPtr> categories;
  base::MockCallback<CustomizeToolbarHandler::ListCategoriesCallback> callback;
  EXPECT_CALL(callback, Run(_)).Times(1).WillOnce(MoveArg(&categories));
  handler().ListCategories(callback.Get());

  const int min_category_id = static_cast<int>(
      side_panel::customize_chrome::mojom::CategoryId::kMinValue);
  const int max_category_id = static_cast<int>(
      side_panel::customize_chrome::mojom::CategoryId::kMaxValue);

  EXPECT_EQ(static_cast<int>(categories.size()), max_category_id + 1);
  for (int id = min_category_id; id < max_category_id; id++) {
    EXPECT_NE(std::find_if(
                  categories.begin(), categories.end(),
                  [id](side_panel::customize_chrome::mojom::CategoryPtr& cat) {
                    return static_cast<int>(cat->id) == id;
                  }),
              categories.end());
  }
}

TEST_F(CustomizeToolbarHandlerTest, PinAction) {
  bool pin;
  actions::ActionId id;
  EXPECT_CALL(mock_pinned_toolbar_actions_model(), UpdatePinnedState)
      .Times(2)
      .WillRepeatedly(DoAll(SaveArg<0>(&id), SaveArg<1>(&pin)));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kDevTools,
                      true);
  EXPECT_EQ(id, kActionDevTools);
  EXPECT_EQ(pin, true);

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kDevTools,
                      false);
  EXPECT_EQ(id, kActionDevTools);
  EXPECT_EQ(pin, false);
}

TEST_F(CustomizeToolbarHandlerTest, PinHome) {
  ASSERT_EQ(false, profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kHome,
                      true);
  EXPECT_EQ(true, profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kHome,
                      false);
  EXPECT_EQ(false, profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));
}

TEST_F(CustomizeToolbarHandlerTest, PinForward) {
  ASSERT_EQ(true, profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kForward,
                      false);
  EXPECT_EQ(false,
            profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kForward,
                      true);
  EXPECT_EQ(true, profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));
}

TEST_F(CustomizeToolbarHandlerTest, PinSplitTab) {
  ASSERT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kSplitTab,
                      false);
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));

  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kSplitTab,
                      true);
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));
}

TEST_F(CustomizeToolbarHandlerTest, ActionsChanged) {
  EXPECT_CALL(mock_page_, NotifyActionsUpdated).Times(1);

  handler().OnActionsChanged();
  mock_page_.FlushForTesting();
}

TEST_F(CustomizeToolbarHandlerTest, HomePrefUpdated) {
  bool pin;
  side_panel::customize_chrome::mojom::ActionId id;
  EXPECT_CALL(mock_page_, SetActionPinned)
      .Times(2)
      .WillRepeatedly(DoAll(SaveArg<0>(&id), SaveArg<1>(&pin)));

  profile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, true);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kHome);
  EXPECT_EQ(pin, true);

  profile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton, false);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kHome);
  EXPECT_EQ(pin, false);
}

TEST_F(CustomizeToolbarHandlerTest, ForwardPrefUpdated) {
  bool pin;
  side_panel::customize_chrome::mojom::ActionId id;
  EXPECT_CALL(mock_page_, SetActionPinned)
      .Times(2)
      .WillRepeatedly(DoAll(SaveArg<0>(&id), SaveArg<1>(&pin)));

  profile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton, false);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kForward);
  EXPECT_EQ(pin, false);

  profile()->GetPrefs()->SetBoolean(prefs::kShowForwardButton, true);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kForward);
  EXPECT_EQ(pin, true);
}

TEST_F(CustomizeToolbarHandlerTest, SplitTabPrefUpdated) {
  bool pin;
  side_panel::customize_chrome::mojom::ActionId id;
  EXPECT_CALL(mock_page_, SetActionPinned)
      .Times(2)
      .WillRepeatedly(DoAll(SaveArg<0>(&id), SaveArg<1>(&pin)));

  profile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton, false);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kSplitTab);
  EXPECT_EQ(pin, false);

  profile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton, true);
  mock_page_.FlushForTesting();
  EXPECT_EQ(id, side_panel::customize_chrome::mojom::ActionId::kSplitTab);
  EXPECT_EQ(pin, true);
}

TEST_F(CustomizeToolbarHandlerTest, ResetToDefault) {
  EXPECT_CALL(mock_pinned_toolbar_actions_model(), ResetToDefault).Times(1);
  handler().ResetToDefault();
}

TEST_F(CustomizeToolbarHandlerTest, GetIsCustomizedForNonPinnedActions) {
  EXPECT_CALL(mock_pinned_toolbar_actions_model(), ResetToDefault())
      .WillRepeatedly([this]() {
        mock_pinned_toolbar_actions_model()
            .PinnedToolbarActionsModel::ResetToDefault();
      });

  // Initially, everything is default.
  // Home: False, Forward: True, SplitTab: False
  ASSERT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));
  ASSERT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));

  {
    base::MockCallback<CustomizeToolbarHandler::GetIsCustomizedCallback>
        callback;
    EXPECT_CALL(callback, Run(false)).Times(1);
    handler().GetIsCustomized(callback.Get());
  }

  // Toggle all to non-default values.
  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kHome,
                      true);
  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kForward,
                      false);
  handler().PinAction(side_panel::customize_chrome::mojom::ActionId::kSplitTab,
                      true);

  // Verify all prefs changed.
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));

  // Verify GetIsCustomized returns true.
  {
    base::MockCallback<CustomizeToolbarHandler::GetIsCustomizedCallback>
        callback;
    EXPECT_CALL(callback, Run(true)).Times(1);
    handler().GetIsCustomized(callback.Get());
  }

  // Reset to default.
  handler().ResetToDefault();

  // Verify all reset to default.
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kShowHomeButton));
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(prefs::kShowForwardButton));
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(prefs::kPinSplitTabButton));

  // Verify GetIsCustomized returns false.
  {
    base::MockCallback<CustomizeToolbarHandler::GetIsCustomizedCallback>
        callback;
    EXPECT_CALL(callback, Run(false)).Times(1);
    handler().GetIsCustomized(callback.Get());
  }
}

TEST_F(CustomizeToolbarHandlerTest, ChangeBrowserWhileOpen) {
  // Create a second web contents and mock browser interface.
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_2;
  ON_CALL(mock_browser_2, GetProfile())
      .WillByDefault(testing::Return(profile()));

  std::unique_ptr<content::WebContents> web_contents_2 =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  webui::SetBrowserWindowInterface(web_contents_2.get(), &mock_browser_2);

  // Set up a second handler associated with that tab in the second browser
  // interface.
  testing::NiceMock<MockPage> mock_page_2;
  std::unique_ptr<CustomizeToolbarHandler> handler_2 =
      std::make_unique<CustomizeToolbarHandler>(
          mojo::PendingReceiver<
              side_panel::customize_chrome::mojom::CustomizeToolbarHandler>(),
          mock_page_2.BindAndGetRemote(), web_contents_2.get());
  task_environment()->RunUntilIdle();

  // Set BrowserWindowInterface to nullptr (e.g. when tab is detaching/moving).
  webui::SetBrowserWindowInterface(web_contents_2.get(), nullptr);

  // Verify PinAction continues to work without crashing.
  EXPECT_CALL(mock_pinned_toolbar_actions_model(),
              UpdatePinnedState(kActionSidePanelShowBookmarks, true))
      .Times(1);
  handler_2->PinAction(
      side_panel::customize_chrome::mojom::ActionId::kShowBookmarks, true);

  // Verify ListActions gracefully returns an empty list when
  // BrowserWindowInterface is null.
  std::vector<side_panel::customize_chrome::mojom::ActionPtr> actions;
  base::MockCallback<CustomizeToolbarHandler::ListActionsCallback> callback;
  EXPECT_CALL(callback, Run(_)).WillOnce(MoveArg(&actions));
  handler_2->ListActions(callback.Get());
  EXPECT_TRUE(actions.empty());
}

class CustomizeToolbarHandlerAgentsTest : public CustomizeToolbarHandlerTest {
 public:
  CustomizeToolbarHandlerAgentsTest() {
    feature_list_.InitWithFeatures({features::kAgents}, {features::kGlic});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(CustomizeToolbarHandlerAgentsTest,
       GetSetAndResetAgentSettingsAndIsCustomized) {
  using MojoSidePanel =
      side_panel::customize_chrome::mojom::AgentSidePanelPosition;

  ON_CALL(mock_pinned_toolbar_actions_model(), ResetToDefault())
      .WillByDefault([this]() {
        mock_pinned_toolbar_actions_model()
            .PinnedToolbarActionsModel::ResetToDefault();
      });

  auto expect_toolbar_customized = [&](bool expected) {
    base::MockCallback<CustomizeToolbarHandler::GetIsCustomizedCallback> cb;
    EXPECT_CALL(cb, Run(expected)).Times(1);
    handler().GetIsCustomized(cb.Get());
  };

  auto expect_agents_customized = [&](bool expected) {
    base::MockCallback<CustomizeToolbarHandler::GetIsAgentsCustomizedCallback>
        cb;
    EXPECT_CALL(cb, Run(expected)).Times(1);
    handler().GetIsAgentsCustomized(cb.Get());
  };

  // Defaults match design: right-of-omnibox, open flyout, hover off, 300ms.
  {
    side_panel::customize_chrome::mojom::AgentSettingsPtr settings;
    base::MockCallback<CustomizeToolbarHandler::GetAgentSettingsCallback> cb;
    EXPECT_CALL(cb, Run(_)).WillOnce(MoveArg(&settings));
    handler().GetAgentSettings(cb.Get());
    ASSERT_TRUE(settings);
    EXPECT_EQ(agents::prefs::EntryPointPosition::kRightOfOmnibox,
              settings->entry_point_position);
    EXPECT_EQ(agents::prefs::LeftClickAction::kOpenFlyout,
              settings->left_click_action);
    EXPECT_EQ(MojoSidePanel::kLeft, settings->side_panel_position);
    EXPECT_EQ(agents::prefs::HoverBehavior::kOff, settings->hover_behavior);
    EXPECT_EQ(base::Milliseconds(300), settings->hover_delay);
    EXPECT_EQ(agents::prefs::TabIndicatorStyle::kRightOfTab,
              settings->tab_indicator_style);
    EXPECT_EQ(agents::prefs::FlyoutContent::kChrome, settings->flyout_content);
    EXPECT_FALSE(settings->show_notification_center_button);
    EXPECT_TRUE(settings->show_actuation_overlay);
  }
  expect_toolbar_customized(false);
  expect_agents_customized(false);

  // Each of the four agent settings individually marks Agents customized while
  // leaving Toolbar's GetIsCustomized() unaffected.
  side_panel::customize_chrome::mojom::AgentSettingsPtr last_notified;
  int notification_count = 0;
  EXPECT_CALL(mock_page_, SetAgentSettings(_))
      .WillRepeatedly(
          [&](side_panel::customize_chrome::mojom::AgentSettingsPtr s) {
            last_notified = std::move(s);
            ++notification_count;
          });

  // When the profile is not Glic-eligible, kFollowGlic is unsupported: writes
  // are ignored and a stored kFollowGlic pref falls back to the default.
  {
    ASSERT_FALSE(glic::GlicEnabling::IsProfileEligible(profile()));
    handler().SetAgentEntryPointPosition(
        agents::prefs::EntryPointPosition::kFollowGlic);
    expect_agents_customized(false);
    EXPECT_EQ(agents::prefs::kDefaultEntryPointPosition,
              agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));

    // A pre-existing stored kFollowGlic pref also falls back to default and
    // reports follow_glic_position_supported = false.
    profile()->GetPrefs()->SetInteger(
        agents::prefs::kAgentsEntryPointPosition,
        static_cast<int>(agents::prefs::EntryPointPosition::kFollowGlic));
    expect_agents_customized(false);
    side_panel::customize_chrome::mojom::AgentSettingsPtr settings;
    base::MockCallback<CustomizeToolbarHandler::GetAgentSettingsCallback> cb;
    EXPECT_CALL(cb, Run(_)).WillOnce(MoveArg(&settings));
    handler().GetAgentSettings(cb.Get());
    ASSERT_TRUE(settings);
    EXPECT_FALSE(settings->follow_glic_position_supported);
    EXPECT_EQ(agents::prefs::EntryPointPosition::kRightOfOmnibox,
              settings->entry_point_position);
    profile()->GetPrefs()->ClearPref(agents::prefs::kAgentsEntryPointPosition);
  }

  // When the profile is Glic-eligible, kFollowGlic is supported and persists.
  {
    glic::GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_glic;
    ASSERT_TRUE(glic::GlicEnabling::IsProfileEligible(profile()));
    handler().SetAgentEntryPointPosition(
        agents::prefs::EntryPointPosition::kFollowGlic);
    expect_agents_customized(true);
    EXPECT_EQ(agents::prefs::EntryPointPosition::kFollowGlic,
              agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));
    side_panel::customize_chrome::mojom::AgentSettingsPtr settings;
    base::MockCallback<CustomizeToolbarHandler::GetAgentSettingsCallback> cb;
    EXPECT_CALL(cb, Run(_)).WillOnce(MoveArg(&settings));
    handler().GetAgentSettings(cb.Get());
    ASSERT_TRUE(settings);
    EXPECT_TRUE(settings->follow_glic_position_supported);
    EXPECT_EQ(agents::prefs::EntryPointPosition::kFollowGlic,
              settings->entry_point_position);
    handler().ResetAgentSettingsToDefault();
    expect_agents_customized(false);
  }

  handler().SetAgentEntryPointPosition(
      agents::prefs::EntryPointPosition::kTabStrip);
  expect_agents_customized(true);
  expect_toolbar_customized(false);
  // Resetting Toolbar leaves agent settings intact.
  handler().ResetToDefault();
  expect_agents_customized(true);
  EXPECT_EQ(agents::prefs::EntryPointPosition::kTabStrip,
            agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));
  // Resetting Agents clears agent settings without resetting Toolbar.
  EXPECT_CALL(mock_pinned_toolbar_actions_model(), ResetToDefault()).Times(0);
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  handler().SetAgentLeftClickAction(
      agents::prefs::LeftClickAction::kChatAboutCurrentTab);
  expect_agents_customized(true);
  EXPECT_EQ(agents::prefs::LeftClickAction::kChatAboutCurrentTab,
            agents::prefs::GetLeftClickAction(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  handler().SetAgentSidePanelPosition(MojoSidePanel::kRight);
  expect_agents_customized(true);
  EXPECT_TRUE(agents::prefs::IsSidePanelRightAligned(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);
  EXPECT_FALSE(agents::prefs::IsSidePanelRightAligned(profile()->GetPrefs()));

  handler().SetAgentHoverBehavior(
      agents::prefs::HoverBehavior::kOpenFlyoutPermanent);
  expect_agents_customized(true);
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  // Without vertical tabs or kTabStripUnification, kAroundTab is unsupported:
  // writes are ignored and a stored kAroundTab pref falls back to kRightOfTab.
  handler().SetAgentTabIndicatorStyle(
      agents::prefs::TabIndicatorStyle::kAroundTab);
  expect_agents_customized(false);
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kRightOfTab,
            agents::prefs::GetTabIndicatorStyle(profile()->GetPrefs()));

  // Enabling vertical tabs unlocks kAroundTab and persists changes cleanly.
  profile()->GetPrefs()->SetBoolean(prefs::kVerticalTabsEnabled, true);
  handler().SetAgentTabIndicatorStyle(
      agents::prefs::TabIndicatorStyle::kAroundTab);
  expect_agents_customized(true);
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kAroundTab,
            agents::prefs::GetTabIndicatorStyle(profile()->GetPrefs()));
  profile()->GetPrefs()->SetBoolean(prefs::kVerticalTabsEnabled, false);
  expect_agents_customized(false);
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  handler().SetAgentTabIndicatorStyle(
      agents::prefs::TabIndicatorStyle::kLeftOfFavicon);
  expect_agents_customized(true);
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kLeftOfFavicon,
            agents::prefs::GetTabIndicatorStyle(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  handler().SetAgentFlyoutContent(agents::prefs::FlyoutContent::kAgent);
  expect_agents_customized(true);
  EXPECT_EQ(agents::prefs::FlyoutContent::kAgent,
            agents::prefs::GetFlyoutContent(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);

  handler().SetAgentShowNotificationCenterButton(true);
  expect_agents_customized(true);
  EXPECT_TRUE(
      agents::prefs::ShouldShowNotificationCenterButton(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);
  EXPECT_FALSE(
      agents::prefs::ShouldShowNotificationCenterButton(profile()->GetPrefs()));

  handler().SetAgentShowActuationOverlay(false);
  expect_agents_customized(true);
  EXPECT_FALSE(
      agents::prefs::ShouldShowActuationOverlay(profile()->GetPrefs()));
  handler().ResetAgentSettingsToDefault();
  expect_agents_customized(false);
  EXPECT_TRUE(agents::prefs::ShouldShowActuationOverlay(profile()->GetPrefs()));

  // Hover delay clamps negative, infinite, and >1000ms durations cleanly, with
  // interleaved transitions so each call modifies the stored pref.
  handler().SetAgentHoverDelay(base::Milliseconds(-50));  // 300ms -> 0ms
  EXPECT_EQ(base::Milliseconds(0),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  expect_agents_customized(true);
  handler().SetAgentHoverDelay(base::Milliseconds(1500));  // 0ms -> 1000ms
  EXPECT_EQ(base::Milliseconds(1000),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  handler().SetAgentHoverDelay(base::TimeDelta::Min());  // 1000ms -> 0ms
  EXPECT_EQ(base::Milliseconds(0),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  handler().SetAgentHoverDelay(base::TimeDelta::Max());  // 0ms -> 1000ms
  EXPECT_EQ(base::Milliseconds(1000),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  handler().SetAgentHoverDelay(base::Milliseconds(500));  // 1000ms -> 500ms
  EXPECT_EQ(base::Milliseconds(500),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));

  // Update all nine settings together and verify coalesced
  // ResetAgentSettingsToDefault().
  handler().SetAgentEntryPointPosition(
      agents::prefs::EntryPointPosition::kTabStrip);
  handler().SetAgentLeftClickAction(
      agents::prefs::LeftClickAction::kChatAboutCurrentTab);
  handler().SetAgentSidePanelPosition(MojoSidePanel::kRight);
  handler().SetAgentHoverBehavior(
      agents::prefs::HoverBehavior::kOpenFlyoutPermanent);
  handler().SetAgentHoverDelay(base::Milliseconds(1500));  // 500ms -> 1000ms.
  handler().SetAgentTabIndicatorStyle(
      agents::prefs::TabIndicatorStyle::kAroundFavicon);
  handler().SetAgentFlyoutContent(agents::prefs::FlyoutContent::kAgent);
  handler().SetAgentShowNotificationCenterButton(true);
  handler().SetAgentShowActuationOverlay(false);
  mock_page_.FlushForTesting();

  EXPECT_EQ(agents::prefs::EntryPointPosition::kTabStrip,
            agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::LeftClickAction::kChatAboutCurrentTab,
            agents::prefs::GetLeftClickAction(profile()->GetPrefs()));
  EXPECT_TRUE(agents::prefs::IsSidePanelRightAligned(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::HoverBehavior::kOpenFlyoutPermanent,
            agents::prefs::GetHoverBehavior(profile()->GetPrefs()));
  EXPECT_EQ(base::Milliseconds(1000),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kAroundFavicon,
            agents::prefs::GetTabIndicatorStyle(profile()->GetPrefs()));
  EXPECT_TRUE(
      agents::prefs::ShouldShowNotificationCenterButton(profile()->GetPrefs()));
  EXPECT_FALSE(
      agents::prefs::ShouldShowActuationOverlay(profile()->GetPrefs()));
  ASSERT_TRUE(last_notified);
  EXPECT_EQ(agents::prefs::EntryPointPosition::kTabStrip,
            last_notified->entry_point_position);
  EXPECT_EQ(agents::prefs::LeftClickAction::kChatAboutCurrentTab,
            last_notified->left_click_action);
  EXPECT_EQ(MojoSidePanel::kRight, last_notified->side_panel_position);
  EXPECT_EQ(agents::prefs::HoverBehavior::kOpenFlyoutPermanent,
            last_notified->hover_behavior);
  EXPECT_EQ(base::Milliseconds(1000), last_notified->hover_delay);
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kAroundFavicon,
            last_notified->tab_indicator_style);
  EXPECT_EQ(agents::prefs::FlyoutContent::kAgent,
            last_notified->flyout_content);
  EXPECT_TRUE(last_notified->show_notification_center_button);
  EXPECT_FALSE(last_notified->show_actuation_overlay);

  // ResetAgentSettingsToDefault() clears all nine prefs and coalesces into a
  // single IPC.
  notification_count = 0;
  handler().ResetAgentSettingsToDefault();
  mock_page_.FlushForTesting();
  EXPECT_EQ(1, notification_count);
  EXPECT_EQ(agents::prefs::kDefaultEntryPointPosition,
            agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::kDefaultLeftClickAction,
            agents::prefs::GetLeftClickAction(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::GetDefaultSidePanelRightAligned(),
            agents::prefs::IsSidePanelRightAligned(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::kDefaultHoverBehavior,
            agents::prefs::GetHoverBehavior(profile()->GetPrefs()));
  EXPECT_EQ(base::Milliseconds(agents::prefs::kDefaultHoverDelayMs),
            agents::prefs::GetHoverDelay(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::kDefaultTabIndicatorStyle,
            agents::prefs::GetTabIndicatorStyle(profile()->GetPrefs()));
  EXPECT_EQ(
      agents::prefs::kDefaultShowNotificationCenterButton,
      agents::prefs::ShouldShowNotificationCenterButton(profile()->GetPrefs()));
  EXPECT_EQ(agents::prefs::kDefaultShowActuationOverlay,
            agents::prefs::ShouldShowActuationOverlay(profile()->GetPrefs()));
  ASSERT_TRUE(last_notified);
  EXPECT_EQ(agents::prefs::EntryPointPosition::kRightOfOmnibox,
            last_notified->entry_point_position);
  EXPECT_EQ(agents::prefs::LeftClickAction::kOpenFlyout,
            last_notified->left_click_action);
  EXPECT_EQ(MojoSidePanel::kLeft, last_notified->side_panel_position);
  EXPECT_EQ(agents::prefs::HoverBehavior::kOff, last_notified->hover_behavior);
  EXPECT_EQ(base::Milliseconds(agents::prefs::kDefaultHoverDelayMs),
            last_notified->hover_delay);
  EXPECT_EQ(agents::prefs::TabIndicatorStyle::kRightOfTab,
            last_notified->tab_indicator_style);
  EXPECT_EQ(agents::prefs::FlyoutContent::kChrome,
            last_notified->flyout_content);
  EXPECT_FALSE(last_notified->show_notification_center_button);
  EXPECT_TRUE(last_notified->show_actuation_overlay);
  expect_agents_customized(false);

  // Calling ResetAgentSettingsToDefault() when already at defaults emits zero
  // notifications.
  notification_count = 0;
  handler().ResetAgentSettingsToDefault();
  mock_page_.FlushForTesting();
  EXPECT_EQ(0, notification_count);
}

class CustomizeToolbarHandlerAgentsDisabledTest
    : public CustomizeToolbarHandlerTest {
 public:
  CustomizeToolbarHandlerAgentsDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kAgents);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(CustomizeToolbarHandlerAgentsDisabledTest,
       DisabledFeatureIgnoresPrefsAndRejectsMojoCalls) {
  using MojoHandler =
      side_panel::customize_chrome::mojom::CustomizeToolbarHandler;
  using MojoSidePanel =
      side_panel::customize_chrome::mojom::AgentSidePanelPosition;

  ON_CALL(mock_pinned_toolbar_actions_model(), ResetToDefault())
      .WillByDefault([this]() {
        mock_pinned_toolbar_actions_model()
            .PinnedToolbarActionsModel::ResetToDefault();
      });

  // Pre-existing non-default agent prefs must not notify the client, mark the
  // toolbar customized, or be cleared by ResetToDefault().
  EXPECT_CALL(mock_page_, SetAgentSettings(_)).Times(0);
  profile()->GetPrefs()->SetInteger(
      agents::prefs::kAgentsEntryPointPosition,
      static_cast<int>(agents::prefs::EntryPointPosition::kTabStrip));
  mock_page_.FlushForTesting();

  {
    base::MockCallback<CustomizeToolbarHandler::GetIsCustomizedCallback> cb;
    EXPECT_CALL(cb, Run(false)).Times(1);
    handler().GetIsCustomized(cb.Get());
  }

  handler().ResetToDefault();
  mock_page_.FlushForTesting();
  EXPECT_EQ(agents::prefs::EntryPointPosition::kTabStrip,
            agents::prefs::GetEntryPointPosition(profile()->GetPrefs()));

  // Any renderer Mojo call to agent methods when disabled triggers a bad
  // message.
  auto expect_bad_message = [&](base::OnceCallback<void(MojoHandler*)> call) {
    MockPage page;
    mojo::Remote<MojoHandler> remote;
    CustomizeToolbarHandler bound_handler(remote.BindNewPipeAndPassReceiver(),
                                          page.BindAndGetRemote(),
                                          web_contents());
    mojo::test::BadMessageObserver bad_message_observer;
    std::move(call).Run(remote.get());
    EXPECT_EQ("Agents are not enabled for this profile.",
              bad_message_observer.WaitForBadMessage());
  };

  expect_bad_message(base::BindOnce(
      [](MojoHandler* h) { h->GetAgentSettings(base::DoNothing()); }));
  expect_bad_message(base::BindOnce(
      [](MojoHandler* h) { h->GetIsAgentsCustomized(base::DoNothing()); }));
  expect_bad_message(
      base::BindOnce([](MojoHandler* h) { h->ResetAgentSettingsToDefault(); }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentEntryPointPosition(
        agents::prefs::EntryPointPosition::kLeftOfOmnibox);
  }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentLeftClickAction(
        agents::prefs::LeftClickAction::kNewFullScreenChat);
  }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentSidePanelPosition(MojoSidePanel::kRight);
  }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentHoverBehavior(
        agents::prefs::HoverBehavior::kOpenFlyoutPermanent);
  }));
  expect_bad_message(base::BindOnce(
      [](MojoHandler* h) { h->SetAgentHoverDelay(base::Milliseconds(500)); }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentTabIndicatorStyle(
        agents::prefs::TabIndicatorStyle::kAroundFavicon);
  }));
  expect_bad_message(base::BindOnce([](MojoHandler* h) {
    h->SetAgentFlyoutContent(agents::prefs::FlyoutContent::kAgent);
  }));
  expect_bad_message(base::BindOnce(
      [](MojoHandler* h) { h->SetAgentShowNotificationCenterButton(true); }));
  expect_bad_message(base::BindOnce(
      [](MojoHandler* h) { h->SetAgentShowActuationOverlay(false); }));
}

TEST(CustomizeToolbarMojomTraitsTest, RoundTripAgentEnums) {
  ExpectEnumRoundTrip<
      side_panel::customize_chrome::mojom::AgentEntryPointPosition>(
      {agents::prefs::EntryPointPosition::kLeftOfOmnibox,
       agents::prefs::EntryPointPosition::kRightOfOmnibox,
       agents::prefs::EntryPointPosition::kTabStrip,
       agents::prefs::EntryPointPosition::kFollowGlic});
  ExpectEnumRoundTrip<
      side_panel::customize_chrome::mojom::AgentLeftClickAction>(
      {agents::prefs::LeftClickAction::kOpenFlyout,
       agents::prefs::LeftClickAction::kNewFullScreenChat,
       agents::prefs::LeftClickAction::kChatAboutCurrentTab});
  ExpectEnumRoundTrip<side_panel::customize_chrome::mojom::AgentHoverBehavior>(
      {agents::prefs::HoverBehavior::kOff,
       agents::prefs::HoverBehavior::kOpenFlyoutNotPersistent,
       agents::prefs::HoverBehavior::kOpenFlyoutPermanent});
  ExpectEnumRoundTrip<
      side_panel::customize_chrome::mojom::AgentTabIndicatorStyle>(
      {agents::prefs::TabIndicatorStyle::kRightOfTab,
       agents::prefs::TabIndicatorStyle::kLeftOfFavicon,
       agents::prefs::TabIndicatorStyle::kAroundFavicon,
       agents::prefs::TabIndicatorStyle::kAroundTab});
  ExpectEnumRoundTrip<side_panel::customize_chrome::mojom::AgentFlyoutContent>(
      {agents::prefs::FlyoutContent::kChrome,
       agents::prefs::FlyoutContent::kAgent});
}
