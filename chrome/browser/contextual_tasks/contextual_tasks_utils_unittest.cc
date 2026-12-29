// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/aim_message_poster.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_actions.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/actions/actions.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#endif

namespace contextual_tasks {

namespace {

class ContextualTasksUtilsTest : public testing::Test {
 public:
  void SetUp() override {
    InitializeActionIdStringMapping();
    profile_ = std::make_unique<TestingProfile>();
    browser_window_ = std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();

    ON_CALL(*browser_window_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));

    browser_actions_ = std::make_unique<BrowserActions>(browser_window_.get());
  }

  void TearDown() override {
    if (browser_actions_) {
      browser_actions_->set_root_action_item_for_testing(nullptr);
    }
    browser_actions_.reset();
    actions::ActionIdMap::ResetMapsForTesting();
    actions::ActionManager::Get().ResetForTesting();
    actions::ActionIdMap::ResetMapsForTesting();
    browser_window_.reset();
    profile_.reset();
    root_action_.reset();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::unique_ptr<BrowserActions> browser_actions_;
  std::unique_ptr<actions::ActionItem> root_action_;
};

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_NullWindow) {
  // Should return early and not crash.
  UpdatePinButtonVisibilityState(nullptr);
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_NullActions) {
  UpdatePinButtonVisibilityState(browser_window_.get());
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_NullRootActionItem) {
  // browser_actions_ already has a null root_action_item_ initially.
  UpdatePinButtonVisibilityState(browser_window_.get());
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_ActionNotFound) {
  // Root action item with no children (no contextual tasks action item).
  root_action_ = actions::ActionItem::Builder().Build();

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  UpdatePinButtonVisibilityState(browser_window_.get());
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_Eligible_Pinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{contextual_tasks::
                                kEnableContextualTasksPinButtonInToolbar,
                            contextual_tasks::
                                kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{});

  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(false)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
  ASSERT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));

  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_TRUE(action_item->GetVisible());
  EXPECT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));
}

TEST_F(ContextualTasksUtilsTest,
       UpdatePinButtonVisibilityState_Eligible_Pinned_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{contextual_tasks::
                                kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{contextual_tasks::
                                 kEnableContextualTasksPinButtonInToolbar});

  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
  ASSERT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));

  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_FALSE(action_item->GetVisible());
  EXPECT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_Ineligible_Pinned) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      contextual_tasks::kEnableContextualTasksPinButtonInToolbar);

  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
  ASSERT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));

  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_FALSE(action_item->GetVisible());
  EXPECT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_Ineligible_Unpinned) {
  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_FALSE(model->Contains(kActionSidePanelShowContextualTasks));

  // Should NOT hide the action item because it is unpinned.
  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_TRUE(action_item->GetVisible());
  EXPECT_FALSE(model->Contains(kActionSidePanelShowContextualTasks));
}

TEST_F(
    ContextualTasksUtilsTest,
    UpdatePinButtonVisibilityState_Ineligible_Unpinned_EphemeralPinButtonRefactor) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{contextual_tasks::
                                kEnableContextualTasksPinButtonInToolbar,
                            contextual_tasks::
                                kContextualTasksEphemeralPinButtonRefactor},
      /*disabled_features=*/{});

  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  ASSERT_FALSE(model->Contains(kActionSidePanelShowContextualTasks));

  // Should mark the action item not pinnable, but NOT hide it when unpinned so
  // `ShowActionEphemerallyInToolbar` can fade out popped-out buttons cleanly.
  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_EQ(
      static_cast<actions::ActionPinnableState>(
          action_item->GetProperty(actions::kActionItemPinnableKey)),
      actions::ActionPinnableState::kNotPinnable);
  EXPECT_TRUE(action_item->GetVisible());
  EXPECT_FALSE(model->Contains(kActionSidePanelShowContextualTasks));
}

TEST_F(ContextualTasksUtilsTest, UpdatePinButtonVisibilityState_Ineligible_Pinned_IncognitoProfile) {
  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  // Setup original profile and OTR profile
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  ON_CALL(*browser_window_, GetProfile())
      .WillByDefault(testing::Return(otr_profile));

  auto* model = PinnedToolbarActionsModel::Get(profile_.get());
  model->UpdatePinnedState(kActionSidePanelShowContextualTasks, true);
  ASSERT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));

  // Should NOT hide the action item because we are in an incognito window.
  UpdatePinButtonVisibilityState(browser_window_.get());

  EXPECT_TRUE(action_item->GetVisible());
  EXPECT_TRUE(model->Contains(kActionSidePanelShowContextualTasks));
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(
    ContextualTasksUtilsTest,
    UpdatePinButtonVisibilityState_WebUIPinnedToolbarActionsUsesRawSuperGImage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kInitialWebUI, {}},
       {features::kWebUIPinnedToolbarActions, {}},
       {contextual_tasks::kContextualTasksUnifyPinButtonLogos,
        {{"ContextualTasksUnifyPinButtonLogo", "super-g"}}}},
      /*disabled_features=*/{
          contextual_tasks::kContextualTasksEphemeralPinButtonRefactor});

  const gfx::ImageSkia* raw_super_g =
      ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
          IDR_GOOGLE_G_GRADIENT_20);
  ASSERT_NE(raw_super_g, nullptr);
  const gfx::ImageSkia resized_super_g =
      gfx::ImageSkiaOperations::CreateResizedImage(
          *raw_super_g, skia::ImageOperations::RESIZE_BEST, gfx::Size(18, 18));
  ASSERT_FALSE(resized_super_g.BackedBySameObjectAs(*raw_super_g));

  root_action_ = actions::ActionItem::Builder().Build();
  actions::ActionItem* action_item = root_action_->AddChild(
      actions::ActionItem::Builder()
          .SetActionId(kActionSidePanelShowContextualTasks)
          .SetImage(ui::ImageModel::FromImageSkia(resized_super_g))
          .SetVisible(true)
          .SetEnabled(true)
          .Build());

  browser_actions_->set_root_action_item_for_testing(root_action_.get());

  int action_changed_count = 0;
  base::CallbackListSubscription subscription =
      action_item->AddActionChangedCallback(base::BindRepeating(
          [](int* count) { ++(*count); }, &action_changed_count));

  UpdatePinButtonVisibilityState(browser_window_.get());

  ASSERT_TRUE(action_item->GetImage().IsImage());
  EXPECT_TRUE(action_item->GetImage()
                  .GetImage()
                  .AsImageSkia()
                  .BackedBySameObjectAs(*raw_super_g));
  EXPECT_EQ(action_changed_count, 1);

  // Calling again when the raw Super G image is already set should not
  // redundantly update the image.
  UpdatePinButtonVisibilityState(browser_window_.get());
  EXPECT_EQ(action_changed_count, 1);
}
#endif

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_NullProfile) {
  EXPECT_FALSE(IsTabSharingEligible(nullptr));
}

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_OffTheRecord) {
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  EXPECT_FALSE(IsTabSharingEligible(otr_profile));

  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      otr_profile,
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          &mock_aim_service));
  AimEligibilityServiceFactory::GetForProfile(otr_profile);
  ASSERT_TRUE(mock_aim_service);
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kContextualTasksRearchitecture);
    EXPECT_FALSE(IsTabSharingEligible(otr_profile));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kContextualTasksRearchitecture);
    EXPECT_TRUE(IsTabSharingEligible(otr_profile));
  }
}

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_NoAimService) {
  EXPECT_FALSE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_AimIneligible) {
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          &mock_aim_service));

  AimEligibilityServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(mock_aim_service);

  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  EXPECT_FALSE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_FuseboxIneligible) {
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          &mock_aim_service));

  AimEligibilityServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(mock_aim_service);

  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(false));

  EXPECT_FALSE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest,
       IsTabSharingEligible_FuseboxEligible_CobrowseIneligible) {
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          &mock_aim_service));

  AimEligibilityServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(mock_aim_service);

  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsCobrowseEligible())
      .WillByDefault(testing::Return(false));

  EXPECT_TRUE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest, IsTabSharingEligible_ContextSharingDisabled) {
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          &mock_aim_service));

  AimEligibilityServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(mock_aim_service);

  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  EXPECT_TRUE(IsTabSharingEligible(profile_.get()));

  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  EXPECT_FALSE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest,
       IsTabSharingEligible_ForceEntryPointEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksForceEntryPointEligibility);
  EXPECT_TRUE(IsTabSharingEligible(nullptr));
  EXPECT_TRUE(IsTabSharingEligible(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest, CanShareTabContext_NullProfile) {
  EXPECT_FALSE(CanShareTabContext(nullptr));
}

TEST_F(ContextualTasksUtilsTest,
       CanShareTabContext_ForceEntryPointEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{kContextualTasksRearchitecture});
  EXPECT_TRUE(CanShareTabContext(profile_.get()));
  EXPECT_FALSE(CanShareTabContext(profile_->GetPrimaryOTRProfile(true)));

  {
    base::test::ScopedFeatureList rearch_feature_list;
    rearch_feature_list.InitAndEnableFeature(kContextualTasksRearchitecture);
    EXPECT_TRUE(CanShareTabContext(profile_->GetPrimaryOTRProfile(true)));
  }

  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  EXPECT_FALSE(CanShareTabContext(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest, GetSearchHandshakeMessageProto_Capabilities) {
  using HandshakePing = lens::ClientToSearchMessage::HandshakePing;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{kContextualTasksRearchitecture});

  // Regular profile with tab sharing enabled includes `TABS`, `LENS`,
  // `LENS_CHIP_CORNER_CLOSE`, and `LENS_CHIP_ASPECT_RATIOS`.
  lens::ClientToSearchMessage regular_msg =
      GetSearchHandshakeMessageProto(profile_.get());
  ASSERT_TRUE(regular_msg.has_handshake_ping());
  EXPECT_THAT(regular_msg.handshake_ping().capabilities(),
              testing::ElementsAre(HandshakePing::TABS, HandshakePing::LENS,
                                   HandshakePing::LENS_CHIP_CORNER_CLOSE,
                                   HandshakePing::LENS_CHIP_ASPECT_RATIOS));

  // Incognito (OTR) profile omits `TABS` when rearchitecture is disabled.
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  lens::ClientToSearchMessage otr_msg =
      GetSearchHandshakeMessageProto(otr_profile);
  ASSERT_TRUE(otr_msg.has_handshake_ping());
  EXPECT_THAT(otr_msg.handshake_ping().capabilities(),
              testing::ElementsAre(HandshakePing::LENS,
                                   HandshakePing::LENS_CHIP_CORNER_CLOSE,
                                   HandshakePing::LENS_CHIP_ASPECT_RATIOS));

  // Incognito (OTR) profile includes `TABS`, `LENS`, `LENS_CHIP_CORNER_CLOSE`,
  // and `LENS_CHIP_ASPECT_RATIOS` when rearchitecture is enabled.
  {
    base::test::ScopedFeatureList rearch_feature_list;
    rearch_feature_list.InitAndEnableFeature(kContextualTasksRearchitecture);
    lens::ClientToSearchMessage otr_rearch_msg =
        GetSearchHandshakeMessageProto(otr_profile);
    ASSERT_TRUE(otr_rearch_msg.has_handshake_ping());
    EXPECT_THAT(otr_rearch_msg.handshake_ping().capabilities(),
                testing::ElementsAre(HandshakePing::TABS, HandshakePing::LENS,
                                     HandshakePing::LENS_CHIP_CORNER_CLOSE,
                                     HandshakePing::LENS_CHIP_ASPECT_RATIOS));
  }

  // Null profile omits `TABS` and includes `LENS`, `LENS_CHIP_CORNER_CLOSE`,
  // and `LENS_CHIP_ASPECT_RATIOS`.
  lens::ClientToSearchMessage null_msg =
      GetSearchHandshakeMessageProto(nullptr);
  ASSERT_TRUE(null_msg.has_handshake_ping());
  EXPECT_THAT(null_msg.handshake_ping().capabilities(),
              testing::ElementsAre(HandshakePing::LENS,
                                   HandshakePing::LENS_CHIP_CORNER_CLOSE,
                                   HandshakePing::LENS_CHIP_ASPECT_RATIOS));

  // Disabling context sharing via pref omits `TABS` and includes `LENS`,
  // `LENS_CHIP_CORNER_CLOSE`, and `LENS_CHIP_ASPECT_RATIOS`.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  lens::ClientToSearchMessage disabled_pref_msg =
      GetSearchHandshakeMessageProto(profile_.get());
  ASSERT_TRUE(disabled_pref_msg.has_handshake_ping());
  EXPECT_THAT(disabled_pref_msg.handshake_ping().capabilities(),
              testing::ElementsAre(HandshakePing::LENS,
                                   HandshakePing::LENS_CHIP_CORNER_CLOSE,
                                   HandshakePing::LENS_CHIP_ASPECT_RATIOS));
}

TEST_F(ContextualTasksUtilsTest, IsUrlValidForContextSharing) {
  EXPECT_TRUE(IsUrlValidForContextSharing(GURL("https://example.com")));
  EXPECT_TRUE(IsUrlValidForContextSharing(GURL("http://example.com/page")));
  EXPECT_TRUE(IsUrlValidForContextSharing(GURL("file:///tmp/test.pdf")));
  EXPECT_FALSE(IsUrlValidForContextSharing(GURL()));
  EXPECT_FALSE(IsUrlValidForContextSharing(GURL("about:blank")));
  EXPECT_FALSE(IsUrlValidForContextSharing(GURL("chrome://version")));
  EXPECT_FALSE(IsUrlValidForContextSharing(GURL("chrome-untrusted://test")));
  EXPECT_FALSE(IsUrlValidForContextSharing(
      GURL("chrome-extension://abcdefghijklmnop/index.html")));
}

TEST_F(ContextualTasksUtilsTest, IsInternalPageUrl) {
  EXPECT_TRUE(IsInternalPageUrl(GURL("chrome://version")));
  EXPECT_TRUE(IsInternalPageUrl(GURL("chrome-untrusted://test")));
  EXPECT_TRUE(IsInternalPageUrl(
      GURL("chrome-extension://abcdefghijklmnop/index.html")));
  EXPECT_FALSE(IsInternalPageUrl(GURL("https://example.com")));
  EXPECT_FALSE(IsInternalPageUrl(GURL("about:blank")));
  EXPECT_FALSE(IsInternalPageUrl(GURL()));
}

TEST_F(ContextualTasksUtilsTest, CreateImageEncodingOptions) {
  lens::ImageEncodingOptions options = CreateImageEncodingOptions();
  EXPECT_GT(options.max_size, 0);
  EXPECT_GT(options.max_height, 0);
  EXPECT_GT(options.max_width, 0);
}

TEST_F(ContextualTasksUtilsTest,
       GetTabForProfile_EnforcesExactNonNullProfileMatch) {
  TestingProfile other_profile;
  Profile* primary_otr =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Profile* secondary_otr = profile_->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);

  tabs::MockTabInterface regular_tab;
  ON_CALL(regular_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  tabs::MockTabInterface other_regular_tab;
  ON_CALL(other_regular_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  tabs::MockTabInterface primary_otr_tab;
  ON_CALL(primary_otr_tab, GetProfile())
      .WillByDefault(testing::Return(primary_otr));
  tabs::MockTabInterface secondary_otr_tab;
  ON_CALL(secondary_otr_tab, GetProfile())
      .WillByDefault(testing::Return(secondary_otr));
  tabs::MockTabInterface null_profile_tab;
  ON_CALL(null_profile_tab, GetProfile())
      .WillByDefault(testing::Return(nullptr));

  int32_t closed_tab_id = tabs::TabHandle::NullValue;
  {
    tabs::MockTabInterface closed_tab;
    ON_CALL(closed_tab, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    closed_tab_id = closed_tab.GetHandle().raw_value();
  }

  // Exact profile ownership succeeds for regular and distinct OTR profiles.
  EXPECT_EQ(
      GetTabForProfile(regular_tab.GetHandle().raw_value(), profile_.get()),
      &regular_tab);
  EXPECT_EQ(GetTabForProfile(other_regular_tab.GetHandle().raw_value(),
                             &other_profile),
            &other_regular_tab);
  EXPECT_EQ(
      GetTabForProfile(primary_otr_tab.GetHandle().raw_value(), primary_otr),
      &primary_otr_tab);
  EXPECT_EQ(GetTabForProfile(secondary_otr_tab.GetHandle().raw_value(),
                             secondary_otr),
            &secondary_otr_tab);

  // Null expected_profile, null/closed handles, and null tab profiles all fail
  // closed (even `nullptr` vs `nullptr`).
  EXPECT_EQ(GetTabForProfile(regular_tab.GetHandle().raw_value(), nullptr),
            nullptr);
  EXPECT_EQ(GetTabForProfile(null_profile_tab.GetHandle().raw_value(), nullptr),
            nullptr);
  EXPECT_EQ(GetTabForProfile(null_profile_tab.GetHandle().raw_value(),
                             profile_.get()),
            nullptr);
  EXPECT_EQ(GetTabForProfile(tabs::TabHandle::NullValue, profile_.get()),
            nullptr);
  EXPECT_EQ(GetTabForProfile(closed_tab_id, profile_.get()), nullptr);

  // Cross-profile, regular-to-OTR, reverse OTR-to-regular, and sibling OTR
  // combinations all fail closed.
  EXPECT_EQ(GetTabForProfile(regular_tab.GetHandle().raw_value(), primary_otr),
            nullptr);
  EXPECT_EQ(
      GetTabForProfile(primary_otr_tab.GetHandle().raw_value(), profile_.get()),
      nullptr);
  EXPECT_EQ(
      GetTabForProfile(primary_otr_tab.GetHandle().raw_value(), secondary_otr),
      nullptr);
  EXPECT_EQ(GetTabForProfile(other_regular_tab.GetHandle().raw_value(),
                             profile_.get()),
            nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
class MockActiveTaskContextProvider : public ActiveTaskContextProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
  MOCK_METHOD(void, RefreshContext, (), (override));
  MOCK_METHOD(void,
              SetContextualTasksPanelController,
              (ContextualTasksPanelController*),
              (override));
  MOCK_METHOD(void,
              AddLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void,
              RemoveLocalTabUnderline,
              (tabs::TabHandle, content::WebContents*),
              (override));
  MOCK_METHOD(void, ClearAllLocalTabUnderlines, (), (override));
};

TEST_F(ContextualTasksUtilsTest,
       RemoveTabUnderline_EnforcesExpectedProfileAndAllowsSameOrClosedTab) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kContextManagementInComposebox);

  ui::UnownedUserDataHost own_host;
  ON_CALL(*browser_window_, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(own_host));
  testing::NiceMock<MockActiveTaskContextProvider> own_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider> own_reg(own_host,
                                                               own_provider);

  TestingProfile other_profile;
  ui::UnownedUserDataHost other_host;
  testing::NiceMock<MockBrowserWindowInterface> other_window;
  ON_CALL(other_window, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  ON_CALL(other_window, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(other_host));
  testing::NiceMock<MockActiveTaskContextProvider> other_provider;
  ui::ScopedUnownedUserData<ActiveTaskContextProvider> other_reg(
      other_host, other_provider);

  tabs::MockTabInterface same_tab;
  ON_CALL(same_tab, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(same_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(browser_window_.get()));

  tabs::MockTabInterface cross_tab;
  ON_CALL(cross_tab, GetProfile())
      .WillByDefault(testing::Return(&other_profile));
  ON_CALL(cross_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&other_window));

  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetProfile()).WillByDefault(testing::Return(otr_profile));
  ON_CALL(otr_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&other_window));

  tabs::TabHandle closed_handle = tabs::TabHandle::Null();
  {
    tabs::MockTabInterface transient_tab;
    closed_handle = transient_tab.GetHandle();
  }

  // Null expected_profile, cross-profile tab, and OTR tab never remove any
  // underline on either window (even when browser_window_interface is null).
  EXPECT_CALL(own_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  RemoveTabUnderline(same_tab.GetHandle(), nullptr, browser_window_.get());
  RemoveTabUnderline(closed_handle, nullptr, browser_window_.get());
  RemoveTabUnderline(cross_tab.GetHandle(), profile_.get(),
                     browser_window_.get());
  RemoveTabUnderline(cross_tab.GetHandle(), profile_.get(), nullptr);
  RemoveTabUnderline(otr_tab.GetHandle(), profile_.get(), nullptr);
  // Reverse direction: OTR expected_profile must reject a regular-profile tab.
  RemoveTabUnderline(same_tab.GetHandle(), otr_profile, browser_window_.get());
  RemoveTabUnderline(same_tab.GetHandle(), otr_profile, nullptr);
  // Foreign browser window whose profile does not match expected_profile must
  // never have underlines removed, even for a closed handle or same-profile
  // tab.
  RemoveTabUnderline(closed_handle, profile_.get(), &other_window);
  RemoveTabUnderline(same_tab.GetHandle(), profile_.get(), &other_window);
  testing::Mock::VerifyAndClearExpectations(&own_provider);
  testing::Mock::VerifyAndClearExpectations(&other_provider);

  // Same-profile live tab (both explicit and tab-derived window) and closed
  // handle on explicit own window remove underlines cleanly.
  EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(own_provider,
              RemoveLocalTabUnderline(same_tab.GetHandle(), testing::_))
      .Times(2);
  EXPECT_CALL(own_provider, RemoveLocalTabUnderline(closed_handle, testing::_))
      .Times(1);
  RemoveTabUnderline(same_tab.GetHandle(), profile_.get(),
                     browser_window_.get());
  RemoveTabUnderline(same_tab.GetHandle(), profile_.get(), nullptr);
  RemoveTabUnderline(closed_handle, profile_.get(), browser_window_.get());
  RemoveTabUnderline(closed_handle, profile_.get(), nullptr);
  testing::Mock::VerifyAndClearExpectations(&own_provider);

  // Feature-flag gating: both underline features disabled -> no-op; side-panel
  // rearchitecture alone enabled -> removes underline on matching profile only.
  {
    base::test::ScopedFeatureList disabled_features;
    disabled_features.InitWithFeatures(
        {}, {omnibox::kContextManagementInComposebox,
             kContextualTasksSidePanelRearchitecture});
    EXPECT_CALL(own_provider, RemoveLocalTabUnderline(testing::_, testing::_))
        .Times(0);
    RemoveTabUnderline(same_tab.GetHandle(), profile_.get(),
                       browser_window_.get());
    testing::Mock::VerifyAndClearExpectations(&own_provider);
  }
  {
    base::test::ScopedFeatureList side_panel_rearch;
    side_panel_rearch.InitWithFeatures(
        {kContextualTasksSidePanelRearchitecture},
        {omnibox::kContextManagementInComposebox});
    EXPECT_CALL(other_provider, RemoveLocalTabUnderline(testing::_, testing::_))
        .Times(0);
    EXPECT_CALL(own_provider,
                RemoveLocalTabUnderline(same_tab.GetHandle(), testing::_))
        .Times(1);
    RemoveTabUnderline(cross_tab.GetHandle(), profile_.get(),
                       browser_window_.get());
    RemoveTabUnderline(same_tab.GetHandle(), profile_.get(),
                       browser_window_.get());
    testing::Mock::VerifyAndClearExpectations(&own_provider);
  }
}
#endif

TEST_F(ContextualTasksUtilsTest, ShouldUseDarkModeForProfile_NullProfile) {
  EXPECT_FALSE(ShouldUseDarkModeForProfile(nullptr));
}

TEST_F(ContextualTasksUtilsTest, ShouldUseDarkMode_UrlParamOverridesProfile) {
  GURL dark_url("https://example.com/search?cs=1");
  GURL light_url("https://example.com/search?cs=0");

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  EXPECT_TRUE(ShouldUseDarkMode(web_contents.get(), dark_url));
  EXPECT_FALSE(ShouldUseDarkMode(web_contents.get(), light_url));

  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  EXPECT_TRUE(ShouldUseDarkMode(otr_web_contents.get(), dark_url));
  EXPECT_FALSE(ShouldUseDarkMode(otr_web_contents.get(), light_url));
}

TEST_F(ContextualTasksUtilsTest, ShouldUseDarkMode_IncognitoProfile) {
  Profile* otr_profile = profile_->GetPrimaryOTRProfile(true);
  EXPECT_TRUE(ShouldUseDarkModeForProfile(otr_profile));

  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  EXPECT_TRUE(
      ShouldUseDarkMode(otr_web_contents.get(), GURL("https://example.com")));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContextualTasksUtilsTest,
       ShouldUseDarkMode_GuestProfileFollowsThemeService) {
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(guest_otr_profile->IsGuestSession());
  ASSERT_FALSE(guest_otr_profile->IsIncognitoProfile());

  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(guest_otr_profile);
  ASSERT_NE(theme_service, nullptr);
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  EXPECT_FALSE(ShouldUseDarkModeForProfile(guest_otr_profile));

  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  EXPECT_TRUE(ShouldUseDarkModeForProfile(guest_otr_profile));
}
#endif

class MockAimMessagePoster : public AimMessagePoster {
 public:
  MOCK_METHOD(void,
              PostAimMessage,
              (const lens::ClientToAimMessage&),
              (override));
};

TEST_F(ContextualTasksUtilsTest,
       PrepareClientToAimRequestInfo_PreservesTokenOrder) {
  testing::NiceMock<MockAimMessagePoster> message_poster;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;
  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      mock_session;

  ON_CALL(mock_session, GetController())
      .WillByDefault(testing::Return(&mock_controller));

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  base::UnguessableToken token3 = base::UnguessableToken::Create();
  base::UnguessableToken overlay_token = base::UnguessableToken::Create();

  mock_session.GetUploadedContextTokensForTesting() = {token1, token2, token3};

  auto request_info = PrepareClientToAimRequestInfo(
      "test query", &mock_session, &message_poster,
      omnibox::ToolMode::TOOL_MODE_UNSPECIFIED,
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED,
      /*active_tab_context_id=*/std::nullopt, overlay_token,
      /*is_voice_search=*/false, /*additional_cgi_params=*/{});

  ASSERT_EQ(request_info->file_tokens.size(), 4u);
  EXPECT_EQ(request_info->file_tokens[0], token1);
  EXPECT_EQ(request_info->file_tokens[1], token2);
  EXPECT_EQ(request_info->file_tokens[2], token3);
  EXPECT_EQ(request_info->file_tokens[3], overlay_token);
}

class MockContextualTasksEligibilityManager
    : public ContextualTasksEligibilityManager {
 public:
  MockContextualTasksEligibilityManager()
      : ContextualTasksEligibilityManager(nullptr, nullptr, nullptr) {}
  ~MockContextualTasksEligibilityManager() override = default;

  MOCK_METHOD(bool, IsSidePanelAvailable, (), (const, override));
};

std::unique_ptr<KeyedService> BuildMockUiService(
    ContextualTasksEligibilityManager* eligibility_manager,
    content::BrowserContext* context) {
  auto mock = std::make_unique<testing::NiceMock<MockContextualTasksUiService>>(
      Profile::FromBrowserContext(context), nullptr, nullptr, nullptr, nullptr,
      nullptr);
  ON_CALL(*mock, GetEligibilityManager())
      .WillByDefault(testing::Return(eligibility_manager));
  return mock;
}

void SetUpServices(
    Profile* profile,
    MockContextualTasksEligibilityManager* mock_eligibility_manager,
    testing::NiceMock<MockAimEligibilityService>** mock_aim_service_out) {
  ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
      profile,
      base::BindRepeating(&BuildMockUiService, mock_eligibility_manager));

  AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
      profile,
      base::BindRepeating(
          [](testing::NiceMock<MockAimEligibilityService>** mock_out,
             content::BrowserContext* context)
              -> std::unique_ptr<KeyedService> {
            auto mock =
                std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                    *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                    nullptr, nullptr);
            *mock_out = mock.get();
            return mock;
          },
          mock_aim_service_out));
  AimEligibilityServiceFactory::GetForProfile(profile);
}

TEST_F(ContextualTasksUtilsTest,
       AreContextualTasksUpdatedEntryPointsEnabled_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksUpdatedEntryPoints);

  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));

  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(profile_.get(), &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));

  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest,
       AreContextualTasksUpdatedEntryPointsEnabled_NullProfileOrNullServices) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksUpdatedEntryPoints);

  // Null profile returns false.
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(nullptr));

  // Profile without UiService or AimService returns false.
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
}

TEST_F(
    ContextualTasksUtilsTest,
    AreContextualTasksUpdatedEntryPointsEnabled_SidePanelAndTabSharingEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksUpdatedEntryPoints);

  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(profile_.get(), &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);

  // Both ineligible -> false.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Side panel available but Aim ineligible -> false.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Side panel unavailable but Aim eligible -> false.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Side panel available and Aim eligible, but Fusebox ineligible -> false.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Both eligible (side panel available and tab sharing eligible) -> true.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_TRUE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Context sharing disabled in prefs -> false.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // Reset pref to enabled -> true.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  EXPECT_TRUE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest,
       AreContextualTasksUpdatedEntryPointsEnabled_IncognitoProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksUpdatedEntryPoints);

  TestingProfile::Builder otr_builder;
  Profile* otr_profile = otr_builder.BuildIncognito(profile_.get());

  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(otr_profile, &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);

  // Incognito profiles are not eligible for tab sharing, so updated entry
  // points are disabled even when side panel and AIM are eligible.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(otr_profile));
}

TEST_F(ContextualTasksUtilsTest,
       AreContextualTasksUpdatedEntryPointsEnabled_ForceEntryPointEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kContextualTasksUpdatedEntryPoints,
                            kContextualTasksForceEntryPointEligibility},
      /*disabled_features=*/{});

  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(profile_.get(), &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);

  // When forced, tab sharing eligibility checks are bypassed.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_TRUE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));

  // But context sharing preference is still respected.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
}

TEST_F(ContextualTasksUtilsTest,
       IsLensOverlaySideDoorEnabled_IndependentAndChecksEligibility) {
  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(profile_.get(), &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);

  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{kContextualTasksUpdatedEntryPoints},
        /*disabled_features=*/{lens::features::kLensOverlaySideDoor});
    EXPECT_TRUE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
    EXPECT_FALSE(IsLensOverlaySideDoorEnabled(profile_.get()));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{lens::features::kLensOverlaySideDoor},
        /*disabled_features=*/{kContextualTasksUpdatedEntryPoints});
    EXPECT_FALSE(AreContextualTasksUpdatedEntryPointsEnabled(profile_.get()));
    EXPECT_TRUE(IsLensOverlaySideDoorEnabled(profile_.get()));

    ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
        .WillByDefault(testing::Return(false));
    EXPECT_FALSE(IsLensOverlaySideDoorEnabled(profile_.get()));
  }
}

TEST_F(ContextualTasksUtilsTest,
       ContextMenuParamHelpers_GatedOnSidePanelAndAimEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{kContextualTasksUpdatedEntryPoints,
        {{"ContextualTasksContextMenuShowAskGoogle", "true"},
         {"ContextualTasksContextMenuSubmenu", "true"},
         {"ContextualTasksContextMenuRouteAskGoogleToOmnibox", "true"}}}},
      /*disabled_features=*/{});

  testing::NiceMock<MockContextualTasksEligibilityManager>
      mock_eligibility_manager;
  testing::NiceMock<MockAimEligibilityService>* mock_aim_service = nullptr;
  SetUpServices(profile_.get(), &mock_eligibility_manager, &mock_aim_service);
  ASSERT_TRUE(mock_aim_service);

  // When either is unavailable, all param helpers return false despite params
  // being true.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_FALSE(ShouldShowAskGoogleContextMenu(profile_.get()));
  EXPECT_FALSE(ShouldUseContextualTasksContextMenuSubmenu(profile_.get()));
  EXPECT_FALSE(ShouldRouteAskGoogleToOmnibox(profile_.get()));

  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(ShouldShowAskGoogleContextMenu(profile_.get()));
  EXPECT_FALSE(ShouldUseContextualTasksContextMenuSubmenu(profile_.get()));
  EXPECT_FALSE(ShouldRouteAskGoogleToOmnibox(profile_.get()));

  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(ShouldShowAskGoogleContextMenu(profile_.get()));
  EXPECT_FALSE(ShouldUseContextualTasksContextMenuSubmenu(profile_.get()));
  EXPECT_FALSE(ShouldRouteAskGoogleToOmnibox(profile_.get()));

  // When both are available, param helpers return true.
  ON_CALL(mock_eligibility_manager, IsSidePanelAvailable())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_TRUE(ShouldShowAskGoogleContextMenu(profile_.get()));
  EXPECT_TRUE(ShouldUseContextualTasksContextMenuSubmenu(profile_.get()));
  EXPECT_TRUE(ShouldRouteAskGoogleToOmnibox(profile_.get()));
}

scoped_refptr<net::HttpResponseHeaders> CreateTestResponseHeaders(int code) {
  return net::HttpResponseHeaders::TryToCreate(base::StrCat(
      {"HTTP/1.1 ", base::NumberToString(code), " Message\r\n\r\n"}));
}

TEST_F(ContextualTasksUtilsTest,
       RecordContextualTasksNavigationMetrics_ResponseCodes) {
  base::HistogramTester histogram_tester;

  for (int status_code : {200, 404, 500}) {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    handle.set_has_committed(true);
    handle.set_response_headers(CreateTestResponseHeaders(status_code));
    handle.set_net_error_code(net::OK);

    RecordContextualTasksNavigationMetrics(&handle,
                                           /*is_zero_state=*/false);

    histogram_tester.ExpectBucketCount(
        "ContextualTasks.Navigation.HttpResponseCode", status_code, 1);
    histogram_tester.ExpectBucketCount(
        "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads",
        status_code, 1);
  }
}

TEST_F(ContextualTasksUtilsTest,
       RecordContextualTasksNavigationMetrics_ZeroStateLoads) {
  base::HistogramTester histogram_tester;

  content::MockNavigationHandle handle(GURL("https://www.google.com/search"),
                                       nullptr);
  handle.set_has_committed(true);
  handle.set_response_headers(CreateTestResponseHeaders(200));
  handle.set_net_error_code(net::OK);

  RecordContextualTasksNavigationMetrics(&handle,
                                         /*is_zero_state=*/true);

  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.Navigation.HttpResponseCode", 200, 1);
  histogram_tester.ExpectTotalCount(
      "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads", 0);
}

TEST_F(ContextualTasksUtilsTest,
       RecordContextualTasksNavigationMetrics_NetErrorCodes) {
  base::HistogramTester histogram_tester;

  // 1. Committed navigation with net::OK records 0.
  {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    handle.set_has_committed(true);
    handle.set_net_error_code(net::OK);

    RecordContextualTasksNavigationMetrics(&handle, /*is_zero_state=*/false);
    histogram_tester.ExpectUniqueSample(
        "ContextualTasks.Navigation.NetErrorCode", 0, 1);
  }

  // 2. Uncommitted navigation with net::ERR_INTERNET_DISCONNECTED records
  // positive 106.
  {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    handle.set_has_committed(false);
    handle.set_net_error_code(net::ERR_INTERNET_DISCONNECTED);

    RecordContextualTasksNavigationMetrics(&handle, /*is_zero_state=*/false);
    histogram_tester.ExpectBucketCount(
        "ContextualTasks.Navigation.NetErrorCode",
        std::abs(net::ERR_INTERNET_DISCONNECTED), 1);
  }

  // 3. Failed navigation with net::ERR_TIMED_OUT records positive 7.
  {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    handle.set_has_committed(false);
    handle.set_net_error_code(net::ERR_TIMED_OUT);

    RecordContextualTasksNavigationMetrics(&handle, /*is_zero_state=*/false);
    histogram_tester.ExpectBucketCount(
        "ContextualTasks.Navigation.NetErrorCode", std::abs(net::ERR_TIMED_OUT),
        1);
  }

  // 4. Uncommitted navigation with net::ERR_ABORTED is ignored.
  {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    handle.set_has_committed(false);
    handle.set_net_error_code(net::ERR_ABORTED);

    RecordContextualTasksNavigationMetrics(&handle, /*is_zero_state=*/false);
    histogram_tester.ExpectTotalCount("ContextualTasks.Navigation.NetErrorCode",
                                      3);
  }

  // 5. Same-document or about:blank navigations are ignored.
  {
    content::MockNavigationHandle same_doc_handle(
        GURL("https://www.google.com/search?q=test"), nullptr);
    same_doc_handle.set_is_same_document(true);
    RecordContextualTasksNavigationMetrics(&same_doc_handle,
                                           /*is_zero_state=*/false);

    content::MockNavigationHandle blank_handle(GURL("about:blank"), nullptr);
    blank_handle.set_has_committed(true);
    RecordContextualTasksNavigationMetrics(&blank_handle,
                                           /*is_zero_state=*/false);

    histogram_tester.ExpectTotalCount("ContextualTasks.Navigation.NetErrorCode",
                                      3);
    histogram_tester.ExpectTotalCount(
        "ContextualTasks.Navigation.HttpResponseCode", 0);
  }
}

TEST_F(ContextualTasksUtilsTest, ToRestoredTabInfos_FromContextualTaskContext) {
  EXPECT_TRUE(
      ToRestoredTabInfos(static_cast<const ContextualTaskContext*>(nullptr))
          .empty());

  ContextualTask task(base::Uuid::GenerateRandomV4());

  SessionID tab_id = SessionID::NewUnique();
  UrlResource valid_tab(GURL("https://example.com/1"), ResourceType::kWebpage);
  valid_tab.title = "Valid Tab";
  valid_tab.tab_id = tab_id;
  valid_tab.has_chrome_tab_data = true;
  task.AddUrlResource(valid_tab);

  UrlResource non_chrome_tab(GURL("https://example.com/2"),
                             ResourceType::kWebpage);
  non_chrome_tab.title = "Non Chrome Tab";
  non_chrome_tab.has_chrome_tab_data = false;
  task.AddUrlResource(non_chrome_tab);

  UrlResource empty_title_tab(GURL("https://example.com/3"),
                              ResourceType::kWebpage);
  empty_title_tab.title = "";
  empty_title_tab.has_chrome_tab_data = true;
  task.AddUrlResource(empty_title_tab);

  UrlResource invalid_url_tab(GURL(), ResourceType::kWebpage);
  invalid_url_tab.title = "Invalid URL Tab";
  invalid_url_tab.has_chrome_tab_data = true;
  task.AddUrlResource(invalid_url_tab);

  UrlResource pdf_resource(GURL("https://example.com/4.pdf"),
                           ResourceType::kPdf);
  pdf_resource.title = "PDF";
  pdf_resource.has_chrome_tab_data = true;
  task.AddUrlResource(pdf_resource);

  ContextualTaskContext context(task);
  std::vector<contextual_search::TabInfo> restored =
      ToRestoredTabInfos(&context);

  ASSERT_EQ(restored.size(), 1u);
  EXPECT_EQ(restored[0].tab_id, tab_id);
  EXPECT_EQ(restored[0].url, GURL("https://example.com/1"));
  EXPECT_EQ(restored[0].title, "Valid Tab");
  EXPECT_TRUE(restored[0].submitted);
}

TEST_F(ContextualTasksUtilsTest,
       GetContextualTasksPinningStringId_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kContextualTasksPinningStringVariants);

  EXPECT_EQ(IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL,
            GetContextualTasksPinningStringId(
                IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL));
  EXPECT_EQ(IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP,
            GetContextualTasksPinningStringId(
                IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP));
}

TEST_F(ContextualTasksUtilsTest,
       GetContextualTasksPinningStringId_DefaultParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksPinningStringVariants);

  EXPECT_EQ(IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL_IN_CHROME,
            GetContextualTasksPinningStringId(
                IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL));
  EXPECT_EQ(IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP_IN_CHROME,
            GetContextualTasksPinningStringId(
                IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP));
}

TEST_F(ContextualTasksUtilsTest, GetContextualTasksPinningStringId_Variants) {
  struct ExpectedVariantIds {
    int base_id;
    int ai_mode;
    int side_panel;
    int in_side_panel;
    int in_chrome;
    int panel;
  };
#define CONTEXTUAL_TASKS_TEST_VARIANTS(base_id)                    \
  {                                                                \
    base_id, base_id, base_id##_SIDE_PANEL, base_id##_IN_SIDE_PANEL, \
        base_id##_IN_CHROME, base_id##_PANEL                       \
  }
  constexpr ExpectedVariantIds kExpectedVariants[] = {
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_SIDE_PANEL_REOPEN_TOOL_TIP),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_SIDE_PANEL_CONTEXTUAL_TASKS_PINNABLE_IPH),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_TOOLBAR_BUTTON_IPH),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_EPHEMERAL_TOOLBAR_BUTTON_IPH_SCREENREADER),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_PINNED_ICON_CHANGED_IPH),
      CONTEXTUAL_TASKS_TEST_VARIANTS(
          IDS_CONTEXTUAL_TASKS_PINNED_ICON_CHANGED_IPH_SCREENREADER),
      CONTEXTUAL_TASKS_TEST_VARIANTS(IDS_TUTORIAL_CONTEXTUAL_TASKS_STEP3),
  };
#undef CONTEXTUAL_TASKS_TEST_VARIANTS

  for (const auto& entry : kExpectedVariants) {
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          kContextualTasksPinningStringVariants,
          {{"ContextualTasksPinningStringVariant", "ai-mode"}});
      EXPECT_EQ(entry.ai_mode, GetContextualTasksPinningStringId(entry.base_id));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          kContextualTasksPinningStringVariants,
          {{"ContextualTasksPinningStringVariant", "side-panel"}});
      EXPECT_EQ(entry.side_panel,
                GetContextualTasksPinningStringId(entry.base_id));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          kContextualTasksPinningStringVariants,
          {{"ContextualTasksPinningStringVariant", "in-side-panel"}});
      EXPECT_EQ(entry.in_side_panel,
                GetContextualTasksPinningStringId(entry.base_id));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          kContextualTasksPinningStringVariants,
          {{"ContextualTasksPinningStringVariant", "in-chrome"}});
      EXPECT_EQ(entry.in_chrome,
                GetContextualTasksPinningStringId(entry.base_id));
    }
    {
      base::test::ScopedFeatureList feature_list;
      feature_list.InitAndEnableFeatureWithParameters(
          kContextualTasksPinningStringVariants,
          {{"ContextualTasksPinningStringVariant", "panel"}});
      EXPECT_EQ(entry.panel, GetContextualTasksPinningStringId(entry.base_id));
    }
  }
}

TEST_F(ContextualTasksUtilsTest, GetContextualTasksPinningStringId_UnmappedId) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kContextualTasksPinningStringVariants,
      {{"ContextualTasksPinningStringVariant", "side-panel"}});

  constexpr int kUnmappedResourceId = -1;
  EXPECT_EQ(kUnmappedResourceId,
            GetContextualTasksPinningStringId(kUnmappedResourceId));
}

TEST_F(ContextualTasksUtilsTest,
       GetContextualTasksEphemeralButtonContextMenuCloseTextId) {
  struct TestCase {
    const char* param_value;
    int expected_id;
  };
  constexpr TestCase kTestCases[] = {
      {"hide-side-panel",
       IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_REMOVE},
      {"close-side-panel",
       IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_CLOSE},
      {"dismiss-active-search",
       IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_DISMISS_ACTIVE_SEARCH},
      {"dismiss-active-search-in-tab",
       IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_DISMISS_ACTIVE_SEARCH_IN_TAB},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.param_value);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kContextualTasksEphemeralButtonContextMenu,
        {{"ContextualTasksEphemeralButtonContextMenuOption",
          test_case.param_value}});

    EXPECT_EQ(test_case.expected_id,
              GetContextualTasksEphemeralButtonContextMenuCloseTextId());
  }
}

TEST_F(ContextualTasksUtilsTest,
       UpdateAiModeThreadForTask_PrefersSyncedTitleAndPreservesExistingTitle) {
  testing::NiceMock<MockContextualTasksService> mock_service;
  const base::Uuid task_id = base::Uuid::GenerateRandomV4();
  const GURL url(
      "https://www.google.com/search?udm=50&q=raw+query&mtid=t1&mstk=m1");

  // Explicit synced title takes precedence over URL `q`.
  EXPECT_CALL(
      mock_service,
      UpdateThreadForTask(task_id, ThreadType::kAiMode, "t1",
                          testing::Optional(std::string("m1")),
                          testing::Optional(std::string("Synced Title"))));
  UpdateAiModeThreadForTask(mock_service, task_id, "t1", url, "Synced Title");
  testing::Mock::VerifyAndClearExpectations(&mock_service);

  // When no synced title is supplied and the task already has a thread title,
  // `std::nullopt` is passed so the existing title is preserved.
  ContextualTask existing_task(task_id);
  existing_task.AddThread(Thread(ThreadType::kAiMode, "t1", "Existing Title",
                                 /*last_turn_time_unix_epoch_millis=*/0));
  ON_CALL(mock_service, GetTaskFromServerId(ThreadType::kAiMode, "t1"))
      .WillByDefault(testing::Return(existing_task));
  EXPECT_CALL(mock_service,
              UpdateThreadForTask(task_id, ThreadType::kAiMode, "t1",
                                  testing::Optional(std::string("m1")),
                                  testing::Eq(std::nullopt)));
  UpdateAiModeThreadForTask(mock_service, task_id, "t1", url);
  testing::Mock::VerifyAndClearExpectations(&mock_service);

  // When no synced title or existing thread title exists, falls back to trimmed
  // URL `q` and ignores whitespace-only `q`.
  ON_CALL(mock_service, GetTaskFromServerId(ThreadType::kAiMode, "t2"))
      .WillByDefault(testing::Return(std::nullopt));
  EXPECT_CALL(mock_service,
              UpdateThreadForTask(task_id, ThreadType::kAiMode, "t2",
                                  testing::Optional(std::string("m2")),
                                  testing::Optional(std::string("fallback"))));
  UpdateAiModeThreadForTask(
      mock_service, task_id, "t2",
      GURL("https://www.google.com/"
           "search?udm=50&q=%20fallback%20&mtid=t2&mstk=m2"));
  testing::Mock::VerifyAndClearExpectations(&mock_service);

  EXPECT_CALL(mock_service,
              UpdateThreadForTask(task_id, ThreadType::kAiMode, "t2",
                                  testing::Optional(std::string("m3")),
                                  testing::Eq(std::nullopt)));
  UpdateAiModeThreadForTask(
      mock_service, task_id, "t2",
      GURL("https://www.google.com/search?udm=50&q=%20&mtid=t2&mstk=m3"));
}

}  // namespace

}  // namespace contextual_tasks
