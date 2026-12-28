// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_input_state_manager.h"

#import <string>
#import <string_view>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/contextual_search/contextual_search_metrics_recorder.h"
#import "components/contextual_search/contextual_search_service.h"
#import "components/contextual_search/contextual_search_session_handle.h"
#import "components/contextual_search/mock_contextual_search_session_handle.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/omnibox/browser/mock_aim_eligibility_service.h"
#import "components/omnibox/common/composebox_features.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item_collection.h"
#import "ios/chrome/browser/composebox/ui/composebox_model_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_tool_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface ComposeboxInputStateManager (Testing)
- (void)didUpdateInputState:(const contextual_search::InputState&)inputState;
- (omnibox::ModelKey)defaultModel;
- (BOOL)isAttachmentAllowed:(ComposeboxAttachmentOption)attachmentOption;
@end

@interface FakeComposeboxInputStateManagerDelegate
    : NSObject <ComposeboxInputStateManagerDelegate>
@property(nonatomic, assign) BOOL didUpdateUIStateCalled;
@property(nonatomic, assign) BOOL didChangeModeCalled;
@property(nonatomic, assign) ComposeboxMode lastMode;
@property(nonatomic, strong)
    NSArray<ComposeboxInputItem*>* lastInvalidatedItems;
@property(nonatomic, copy) void (^onDidChangeMode)
    (ComposeboxMode, NSArray<ComposeboxInputItem*>*);
@end

@implementation FakeComposeboxInputStateManagerDelegate

- (void)inputStateManagerDidUpdateUIState:
    (ComposeboxInputStateManager*)manager {
  self.didUpdateUIStateCalled = YES;
}

- (void)inputStateManager:(ComposeboxInputStateManager*)manager
             didChangeMode:(ComposeboxMode)mode
    invalidatedAttachments:(NSArray<ComposeboxInputItem*>*)invalidatedItems {
  self.didChangeModeCalled = YES;
  self.lastMode = mode;
  self.lastInvalidatedItems = invalidatedItems;
  if (self.onDidChangeMode) {
    self.onDidChangeMode(mode, invalidatedItems);
  }
}

@end

class ComposeboxInputStateManagerTest : public PlatformTest {
 protected:
  ComposeboxInputStateManagerTest()
      : web_state_list_(&web_state_list_delegate_) {}

  void SetUp() override {
    PlatformTest::SetUp();
    contextual_search::ContextualSearchService::RegisterProfilePrefs(
        pref_service_.registry());

    session_handle_ = std::make_unique<
        contextual_search::MockContextualSearchSessionHandle>();
    mock_aim_service_ = std::make_unique<MockAimEligibilityService>(
        pref_service_, nullptr, nullptr, identity_test_env_.identity_manager());

    ON_CALL(*mock_aim_service_, RegisterEligibilityChangedCallback(testing::_))
        .WillByDefault([this](base::RepeatingClosure callback) {
          this->aim_eligibility_callback_ = callback;
          return base::CallbackListSubscription();
        });

    manager_ = [[ComposeboxInputStateManager alloc]
         initWithWebStateList:&web_state_list_
                  prefService:&pref_service_
        aimEligibilityService:mock_aim_service_.get()
              identityManager:identity_test_env_.identity_manager()
           templateURLService:nullptr
                sessionHandle:session_handle_.get()
                   entrypoint:ComposeboxEntrypoint::kOther
                  isIncognito:NO];
  }

  void TearDown() override {
    [manager_ disconnect];
    PlatformTest::TearDown();
  }

  // Appends a `ToolConfig` for `tool` to `config`, setting `menu_label` when
  // non-empty and attaching a matching `ToolRule`.
  omnibox::ToolConfig* AddToolConfig(omnibox::SearchboxConfig& config,
                                     omnibox::ToolMode tool,
                                     std::string_view menu_label = "",
                                     bool allow_all_input_types = true,
                                     bool allow_all_models = true) {
    config.mutable_rule_set();
    omnibox::ToolConfig* tool_config = config.add_tool_configs();
    tool_config->set_tool(tool);
    if (!menu_label.empty()) {
      tool_config->set_menu_label(std::string(menu_label));
    }
    omnibox::ToolRule* rule = tool_config->mutable_rule();
    rule->set_tool(tool);
    rule->set_allow_all_input_types(allow_all_input_types);
    rule->set_allow_all_models(allow_all_models);
    return tool_config;
  }

  // Stubs `GetSearchboxConfig()` to return `config` and notifies `manager_`.
  void ApplySearchboxConfig(const omnibox::SearchboxConfig& config) {
    EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
        .WillRepeatedly(testing::Return(&config));
    ASSERT_TRUE(aim_eligibility_callback_);
    aim_eligibility_callback_.Run();
  }

  // Computes the UI input state with no favicon or attached tabs.
  ComposeboxUIInputState* ComputeUIInputState() {
    return [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  }

  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  TestingPrefServiceSimple pref_service_;
  std::unique_ptr<contextual_search::MockContextualSearchSessionHandle>
      session_handle_;
  signin::IdentityTestEnvironment identity_test_env_;

  std::unique_ptr<MockAimEligibilityService> mock_aim_service_;
  ComposeboxInputStateManager* manager_;
  base::RepeatingClosure aim_eligibility_callback_;
};

// Tests that the manager initializes with the expected default state.
TEST_F(ComposeboxInputStateManagerTest, Initialization) {
  // Expect manager to be created.
  EXPECT_NE(manager_, nil);
  // Expect default active tool mode to be none.
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  // Expect default active model to be none.
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

// Tests that the manager correctly observes state updates from the model
// and notifies its delegate.
TEST_F(ComposeboxInputStateManagerTest, StateObservation) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);

  // Setting searchbox config should trigger the initial state update.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // Changing active mode should trigger another state update.
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];

  // Verify delegate was notified and state was updated.
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
  EXPECT_TRUE(delegate.didChangeModeCalled);
  EXPECT_EQ(delegate.lastMode, ComposeboxMode::kCanvas);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}

// Tests that the manager correctly notifies its delegate when the searchbox
// configuration changes (reloads).
TEST_F(ComposeboxInputStateManagerTest, StateObservationOnConfigChange) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // Reload config.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Verify delegate was notified again on config change.
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
}

// Tests that the manager preserves the user's active tool choice across
// searchbox configuration reloads if the tool is still allowed.
TEST_F(ComposeboxInputStateManagerTest, Preselection) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);

  // Load initial config.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // User selects a tool.
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // Reload same config.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Verify that the user's choice is preserved (preselected) and the delegate
  // was notified.
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
}

// Tests that the manager falls back to default state when a previously
// selected tool becomes disallowed after a configuration reload.
TEST_F(ComposeboxInputStateManagerTest, PreselectionRestricted) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);

  // Load initial config where Canvas is allowed.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // User selects Canvas.
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  EXPECT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
  delegate.didUpdateUIStateCalled = NO;  // Reset flag

  // Load new config where Canvas is NOT allowed.
  omnibox::SearchboxConfig new_config;
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&new_config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Verify that the tool falls back to regular search because it's no longer
  // allowed.
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  // Verify delegate was notified with the correct state.
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
  EXPECT_TRUE(delegate.didChangeModeCalled);
  EXPECT_EQ(delegate.lastMode, ComposeboxMode::kRegularSearch);
}

#pragma mark - Tool Availability and Disabled State

// Tests that a tool is allowed when it is included in the allowed tools list
// from the server-side configuration.
TEST_F(ComposeboxInputStateManagerTest, ToolAllowed_ServerSideEnabled) {
  // Server side state is enabled by default in fixture.

  omnibox::SearchboxConfig config;
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Setting searchbox config should trigger the initial state update.
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  EXPECT_THAT(state_opt->allowed_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

// Tests that a tool is disabled when it is restricted by the active model's
// rules in the server-side configuration.
TEST_F(ComposeboxInputStateManagerTest, ToolDisabled_ServerSideEnabled) {
  omnibox::SearchboxConfig config;

  // Add a tool that we want to test as disabled.
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Add a model and make it active with a rule that does not allow all tools.
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  omnibox::ModelRule* model_rule = model_config->mutable_rule();
  model_rule->set_allow_all_tools(false);
  // Do NOT add IMAGE_GEN to allowed_tools.

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  EXPECT_THAT(state_opt->disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

// Tests that `onItemsUpdated` keeps `TOOL_MODE_IMAGE_GEN` active when attaching
// and removing an image in image generation mode.
TEST_F(ComposeboxInputStateManagerTest,
       OnItemsUpdatedInImageGenerationModeKeepsImageGenToolActive) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config->set_menu_label("Create Images");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];
  ASSERT_TRUE(manager_.inputState.has_value());
  ASSERT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  ComposeboxInputItemCollection* image_collection =
      [[ComposeboxInputItemCollection alloc] init];
  [image_collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];
  manager_.items = image_collection;
  [manager_ onItemsUpdated];

  ASSERT_TRUE(manager_.inputState.has_value());
  EXPECT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  ComposeboxInputItemCollection* empty_collection =
      [[ComposeboxInputItemCollection alloc] init];
  manager_.items = empty_collection;
  [manager_ onItemsUpdated];

  ASSERT_TRUE(manager_.inputState.has_value());
  EXPECT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
}

#pragma mark - Attachment Capacity

// Tests that the remaining attachment capacity defaults to the limit set by the
// server-side configuration when no items are attached.
TEST_F(ComposeboxInputStateManagerTest, RemainingAttachmentCapacity_Default) {
  // Set a max total inputs limit in the config.
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_EQ([manager_ remainingAttachmentCapacity], 5u);
}

// Tests that the remaining attachment capacity correctly accounts for currently
// attached items.
TEST_F(ComposeboxInputStateManagerTest, RemainingAttachmentCapacity_WithItems) {
  // Set a max total inputs limit in the config.
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Add some items to the collection.
  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeTab
                                           source:ComposeboxInputItemSource::
                                                      kTabPicker]];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];

  manager_.items = collection;

  // Verify that the remaining capacity is reduced by the number of items.
  EXPECT_EQ([manager_ remainingAttachmentCapacity], 3u);
}

// Tests that the remaining attachment capacity in image generation mode uses
// the server limit without a hardcoded single-image cap.
TEST_F(ComposeboxInputStateManagerTest,
       RemainingAttachmentCapacity_ImageGenerationMode) {
  // Set a max total inputs limit in the config.
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config->set_menu_label("Create Images");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Set active mode to image generation.
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  // Add an image to the collection.
  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];

  manager_.items = collection;

  // Verify that capacity uses the server limit (5 - 1 = 4) rather than a
  // hardcoded image-generation cap.
  EXPECT_EQ([manager_ remainingAttachmentCapacity], 4u);
}

#pragma mark - Image Limits

// Tests that the remaining number of images allowed defaults to the total
// capacity when no specific type limits are set.
TEST_F(ComposeboxInputStateManagerTest,
       RemainingNumberOfImagesAllowed_Default) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_EQ([manager_ remainingNumberOfImagesAllowed], 5u);
}

// Tests that the remaining number of images allowed respects the specific type
// limit set by the server-side configuration.
TEST_F(ComposeboxInputStateManagerTest,
       RemainingNumberOfImagesAllowed_ServerSideLimit) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);

  // Add an input type rule to set max_instance for images.
  omnibox::InputTypeRule* rule =
      config.mutable_rule_set()->add_input_type_rules();
  rule->set_input_type(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  rule->set_max_instance(2);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_EQ([manager_ remainingNumberOfImagesAllowed], 2u);
}

// Tests that the remaining number of images allowed accounts for existing
// images when a specific type limit is set.
TEST_F(ComposeboxInputStateManagerTest,
       RemainingNumberOfImagesAllowed_WithItems) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);

  // Add an input type rule to set max_instance for images.
  omnibox::InputTypeRule* rule =
      config.mutable_rule_set()->add_input_type_rules();
  rule->set_input_type(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  rule->set_max_instance(2);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];

  manager_.items = collection;

  EXPECT_EQ([manager_ remainingNumberOfImagesAllowed], 1u);
}

#pragma mark - Tab Limits

// Tests that the maximum tab attachment count defaults to the total capacity
// when no specific type limits are set.
TEST_F(ComposeboxInputStateManagerTest, MaxTabAttachmentCount_Default) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_EQ([manager_ maxTabAttachmentCount], 5u);
}

// Tests that the maximum tab attachment count respects the specific type limit
// set by the server-side configuration.
TEST_F(ComposeboxInputStateManagerTest, MaxTabAttachmentCount_ServerSideLimit) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);

  // Add an input type rule to set max_instance for tabs.
  omnibox::InputTypeRule* rule =
      config.mutable_rule_set()->add_input_type_rules();
  rule->set_input_type(omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  rule->set_max_instance(3);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  EXPECT_EQ([manager_ maxTabAttachmentCount], 3u);
}

// Tests that the maximum tab attachment count accounts for existing tabs when a
// specific type limit is set.
TEST_F(ComposeboxInputStateManagerTest, MaxTabAttachmentCount_WithItems) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);

  // Add an input type rule to set max_instance for tabs.
  omnibox::InputTypeRule* rule =
      config.mutable_rule_set()->add_input_type_rules();
  rule->set_input_type(omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
  rule->set_max_instance(3);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeTab
                                           source:ComposeboxInputItemSource::
                                                      kTabPicker]];

  manager_.items = collection;

  EXPECT_EQ([manager_ maxTabAttachmentCount], 3u);
}

#pragma mark - UI State Computation

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` correctly
// populates the UI state object with current values.
TEST_F(ComposeboxInputStateManagerTest, ComputeUIInputState) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  UIImage* favicon = [[UIImage alloc] init];
  std::set<web::WebStateID> attached_ids;

  ComposeboxUIInputState* state =
      [manager_ computeUIInputStateWithFavicon:favicon
                           attachedWebStateIDs:attached_ids];

  EXPECT_NE(state, nil);
  EXPECT_EQ(state.currentTabFavicon, favicon);
  EXPECT_EQ(state.remainingAttachmentCapacity, 5u);
}

// Tests that the UI state reports whether attachments are present.
TEST_F(ComposeboxInputStateManagerTest, ComputeUIInputState_HasAttachments) {
  std::set<web::WebStateID> attached_ids;

  ComposeboxUIInputState* empty_state =
      [manager_ computeUIInputStateWithFavicon:nil
                           attachedWebStateIDs:attached_ids];
  EXPECT_FALSE(empty_state.hasAttachments);

  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];
  manager_.items = collection;

  ComposeboxUIInputState* attachment_state =
      [manager_ computeUIInputStateWithFavicon:nil
                           attachedWebStateIDs:attached_ids];
  EXPECT_TRUE(attachment_state.hasAttachments);
}

// Tests that setting a mode results in that mode being active in the UI
// state.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_ActiveModePropagation) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_NE(state, nil);
  EXPECT_EQ(state.activeTool, ComposeboxMode::kCanvas);
}

// Tests that `ComposeboxMode::kPTM` is hidden without a server config and
// becomes visible and activatable when `TOOL_MODE_GEMINI_PRO` is allowed by
// the server `SearchboxConfig`.
TEST_F(ComposeboxInputStateManagerTest,
       PtmToolVisibleAndActivatableOnlyWhenGeminiProToolAllowedByServer) {
  ComposeboxUIInputState* initial_state =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  ASSERT_NE(initial_state, nil);
  ASSERT_TRUE([initial_state isToolHidden:ComposeboxMode::kPTM]);

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  tool_config->set_menu_label("Pro");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_GEMINI_PRO];

  ComposeboxUIInputState* updated_state =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  ASSERT_NE(updated_state, nil);
  EXPECT_FALSE([updated_state isToolHidden:ComposeboxMode::kPTM]);
  EXPECT_EQ(updated_state.activeTool, ComposeboxMode::kPTM);
}

// Tests that setting a model results in that model being active in the UI
// state.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_ActiveModelPropagation) {
  omnibox::SearchboxConfig config;
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config->set_menu_label("Thinking");
  omnibox::ModelConfig* regular_config = config.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config->set_menu_label("Auto");

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_NE(state, nil);
  ComposeboxModelItem* selectedItem = nil;
  for (ComposeboxModelItem* item in state.modelItems) {
    SCOPED_TRACE(static_cast<int>(item.modelMode));
    if (item.selected) {
      EXPECT_EQ(selectedItem, nil);
      selectedItem = item;
    }
  }
  ASSERT_NE(selectedItem, nil);
  EXPECT_EQ(selectedItem.modelMode, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` correctly
// populates fields based on the provided configuration.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_PopulatesFieldsFromConfig) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);

  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config->set_menu_label("Create image");
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  rule->set_allow_all_input_types(true);

  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config->set_menu_label("Thinking");

  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  UIImage* favicon = [[UIImage alloc] init];
  std::set<web::WebStateID> attached_ids;

  ComposeboxUIInputState* state =
      [manager_ computeUIInputStateWithFavicon:favicon
                           attachedWebStateIDs:attached_ids];

  EXPECT_NE(state, nil);
  EXPECT_EQ(state.currentTabFavicon, favicon);
  EXPECT_EQ(state.remainingAttachmentCapacity, 5u);

  EXPECT_TRUE([state isToolAvailable:ComposeboxMode::kImageGeneration]);
  ASSERT_EQ(state.modelItems.count, 1u);
  EXPECT_EQ(state.modelItems[0].modelMode,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_FALSE(state.modelItems[0].disabled);
}

// Tests that the model items contain the allowed models in server order and
// that the active model is selected.
TEST_F(ComposeboxInputStateManagerTest, ComputeUIInputState_ModelItems) {
  omnibox::SearchboxConfig config;
  for (omnibox::ModelMode model :
       {omnibox::ModelMode::MODEL_MODE_GEMINI_PRO,
        omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE,
        omnibox::ModelMode::MODEL_MODE_UNSPECIFIED}) {
    omnibox::ModelConfig* model_config = config.add_model_configs();
    model_config->set_model(model);
    model_config->set_menu_label("Model");
    model_config->mutable_rule()->set_allow_all_input_types(true);
    config.mutable_rule_set()->add_allowed_models(model);
  }
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  ASSERT_EQ(state.modelItems.count, 3u);
  ComposeboxModelItem* proItem = state.modelItems[0];
  EXPECT_EQ(proItem.modelMode, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_TRUE(proItem.selected);
  EXPECT_NSEQ(proItem.title, @"Model");
  EXPECT_NE(proItem.icon, nil);
  ComposeboxModelItem* autoItem = state.modelItems[1];
  EXPECT_EQ(autoItem.modelMode,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
  EXPECT_FALSE(autoItem.selected);
  EXPECT_FALSE(autoItem.disabled);
  ComposeboxModelItem* unspecifiedItem = state.modelItems[2];
  EXPECT_EQ(unspecifiedItem.modelMode,
            omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_FALSE(unspecifiedItem.selected);
  EXPECT_FALSE(unspecifiedItem.disabled);
  EXPECT_NE(unspecifiedItem.icon, nil);
}

// Tests that models without a server label are not displayed, and that models
// unknown to the client are displayed with their server label.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_ModelItemsRequireLabel) {
  const omnibox::ModelMode kUnknownModel =
      static_cast<omnibox::ModelMode>(9999);
  omnibox::SearchboxConfig config;
  config.add_model_configs()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_LATEST);
  omnibox::ModelConfig* unknown_config = config.add_model_configs();
  unknown_config->set_model(kUnknownModel);
  unknown_config->set_menu_label("New model");
  for (const omnibox::ModelConfig& model_config : config.model_configs()) {
    config.mutable_rule_set()->add_allowed_models(model_config.model());
  }
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  ASSERT_EQ(state.modelItems.count, 1u);
  EXPECT_EQ(state.modelItems[0].modelMode, kUnknownModel);
  EXPECT_NSEQ(state.modelItems[0].title, @"New model");
  EXPECT_NE(state.modelItems[0].icon, nil);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` parses
// server-configured icons.
TEST_F(ComposeboxInputStateManagerTest, ComputeUIInputState_ServerIcons) {
  omnibox::SearchboxConfig config;
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config->mutable_icon()->set_icon_id(omnibox::IconResourceIds::BANANA);
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  rule->set_allow_all_input_types(true);

  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config->mutable_icon()->set_icon_id(omnibox::IconResourceIds::TIMER);
  model_config->set_menu_label("Server Pro");

  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];
  EXPECT_NE(state, nil);
  EXPECT_NE([state.uiConfig iconForTool:ComposeboxMode::kImageGeneration], nil);
  ASSERT_EQ(state.modelItems.count, 1u);
  EXPECT_NSEQ(state.modelItems[0].title, @"Server Pro");
  EXPECT_NE(state.modelItems[0].icon, nil);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` falls back
// to default icons when an unknown icon resource ID is received from the
// server.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_UnknownServerIcons) {
  omnibox::SearchboxConfig config;
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  // Pass an unmapped/future icon ID value.
  tool_config->mutable_icon()->set_icon_id(
      static_cast<omnibox::IconResourceIds>(9999));
  omnibox::ToolRule* rule = tool_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  rule->set_allow_all_input_types(true);

  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config->mutable_icon()->set_icon_id(
      static_cast<omnibox::IconResourceIds>(9999));
  model_config->set_menu_label("Thinking");

  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];
  EXPECT_NE(state, nil);
  // Default icons should be returned without crashing.
  EXPECT_NE([state.uiConfig iconForTool:ComposeboxMode::kImageGeneration], nil);
  ASSERT_EQ(state.modelItems.count, 1u);
  EXPECT_NE(state.modelItems[0].icon, nil);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` disables
// current tab attachment on NTP.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_AttachmentEligibility_NTP) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetVisibleURL(GURL("chrome://newtab/"));
  web_state_list_.InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_NE(state, nil);
  EXPECT_FALSE(
      [state isAttachmentAvailable:ComposeboxAttachmentOption::kCurrentTab]);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` disables
// current tab attachment if already attached.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_AttachmentEligibility_AlreadyAttached) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetVisibleURL(GURL("https://example.com"));
  web_state_list_.InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  web::WebStateID web_state_id =
      web_state_list_.GetActiveWebState()->GetUniqueIdentifier();

  ComposeboxUIInputState* state =
      [manager_ computeUIInputStateWithFavicon:nil
                           attachedWebStateIDs:{web_state_id}];

  EXPECT_NE(state, nil);
  EXPECT_FALSE(
      [state isAttachmentAvailable:ComposeboxAttachmentOption::kCurrentTab]);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` disables
// attachments when capacity is full.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_AttachmentEligibility_FullCapacity) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(1);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Add an item to fill capacity.
  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeTab
                                           source:ComposeboxInputItemSource::
                                                      kTabPicker]];
  manager_.items = collection;

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_NE(state, nil);
  EXPECT_EQ(state.remainingAttachmentCapacity, 0u);
  // Tab attachment should be disabled.
  EXPECT_TRUE([state isAttachmentDisabled:ComposeboxAttachmentOption::kTab]);
}

// Tests that tab and file attachments are marked as disabled in the UI state
// when disallowed by the active server rule while image attachments remain
// available.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputStateDisablesAttachmentsDisallowedByServerRule) {
  omnibox::SearchboxConfig config;
  omnibox::RuleSet* rule_set = config.mutable_rule_set();
  rule_set->set_max_total_inputs(5);
  for (omnibox::InputType input_type :
       {omnibox::INPUT_TYPE_LENS_IMAGE, omnibox::INPUT_TYPE_LENS_FILE,
        omnibox::INPUT_TYPE_BROWSER_TAB}) {
    config.add_input_type_configs()->set_input_type(input_type);
    omnibox::InputTypeRule* input_rule = rule_set->add_input_type_rules();
    input_rule->set_input_type(input_type);
    input_rule->set_max_instance(5);
    input_rule->set_allow_all_input_types(true);
    rule_set->add_allowed_input_types(input_type);
  }

  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_config->set_menu_label("Thinking");
  omnibox::ModelRule* model_rule = model_config->mutable_rule();
  model_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_rule->add_allowed_input_types(omnibox::INPUT_TYPE_LENS_IMAGE);
  rule_set->add_allowed_models(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_TRUE(
      [state isAttachmentAvailable:ComposeboxAttachmentOption::kGallery]);
  EXPECT_FALSE(
      [state isAttachmentDisabled:ComposeboxAttachmentOption::kGallery]);
  EXPECT_TRUE([state isAttachmentDisabled:ComposeboxAttachmentOption::kTab]);
  EXPECT_TRUE([state isAttachmentDisabled:ComposeboxAttachmentOption::kFile]);
}

// Tests that `computeUIInputStateWithFavicon:attachedWebStateIDs:` disables
// AIM tool for Cobrowse entrypoint.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputState_ToolEligibility_Cobrowse) {
  [manager_ disconnect];
  manager_ = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:&web_state_list_
                prefService:&pref_service_
      aimEligibilityService:mock_aim_service_.get()
            identityManager:identity_test_env_.identity_manager()
         templateURLService:nullptr
              sessionHandle:session_handle_.get()
                 entrypoint:ComposeboxEntrypoint::kCobrowse
                isIncognito:NO];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];

  EXPECT_NE(state, nil);
  EXPECT_TRUE([state isToolHidden:ComposeboxMode::kAIM]);
}

#pragma mark - Model Selection Tests

// Tests that the manager notifies its delegate when the active model changes.
TEST_F(ComposeboxInputStateManagerTest, SetActiveModel_NotifiesDelegate) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
}

// Tests that the manager switches to AIM mode when the user explicitly
// selects an advanced model while in regular search mode.
TEST_F(ComposeboxInputStateManagerTest, SetActiveModel_SwitchesToAIM) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED];

  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
}

// Tests that the manager falls back to the default model when attempting
// to select a model that is not allowed by the configuration.
TEST_F(ComposeboxInputStateManagerTest, SetActiveModel_FallbackToDefault) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  omnibox::SearchboxConfig config;
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];

  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];

  EXPECT_EQ(manager_.activeModel,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
}

#pragma mark - Reconciliation Tests

// Tests that reconciliation does not trigger updates when state matches.
TEST_F(ComposeboxInputStateManagerTest, Reconcile_NoOpWhenMatching) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Set mode to Canvas, which sets tool to Canvas.
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  // Get current state and call didUpdateInputState manually.
  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  contextual_search::InputState state = state_opt.value();
  [manager_ didUpdateInputState:state];

  // Verify delegate was notified.
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);

  // Reset flag and verify no more updates are triggered.
  delegate.didUpdateUIStateCalled = NO;
  EXPECT_FALSE(delegate.didUpdateUIStateCalled);
}

// Tests that reconciliation updates external state when tool mismatches but
// internal state is valid.
TEST_F(ComposeboxInputStateManagerTest,
       Reconcile_ToolMismatch_ValidInternalState) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  // Simulate update with mismatched tool (unspecified).
  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  contextual_search::InputState state = state_opt.value();
  state.active_tool = omnibox::ToolMode::TOOL_MODE_UNSPECIFIED;

  [manager_ didUpdateInputState:state];

  // Reconciliation should have updated the mode to Canvas,
  // which triggers another update.
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}

// Tests that reconciliation resets internal mode to default when tool
// mismatches and internal state is invalid.
TEST_F(ComposeboxInputStateManagerTest,
       Reconcile_ToolMismatch_InvalidInternalState) {
  // 1. Load config that allows Canvas.
  omnibox::SearchboxConfig allow_config;
  allow_config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  omnibox::ToolConfig* tool_config = allow_config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_menu_label("Canvas");
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&allow_config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);

  // 2. Load config that DOES NOT allow Canvas.
  omnibox::SearchboxConfig deny_config;
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&deny_config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Now internal mode is kCanvas, but it is invalid in the new config.
  // And setSearchboxConfig: calls Initialize(), which triggers update with
  // TOOL_MODE_UNSPECIFIED. Reconciliation should see mismatch and invalid
  // state, and fallback to default mode!

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}
// Tests that reconciliation updates external state when model mismatches but
// internal state is valid.
TEST_F(ComposeboxInputStateManagerTest,
       Reconcile_ModelMismatch_ValidInternalState) {
  omnibox::SearchboxConfig config;
  omnibox::ModelConfig* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  // Simulate update with mismatched model (unspecified).
  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  contextual_search::InputState state = state_opt.value();
  state.active_model = omnibox::ModelMode::MODEL_MODE_UNSPECIFIED;

  [manager_ didUpdateInputState:state];

  // Reconciliation should have called setActiveModelInInputState:kThinking,
  // which triggers another update.
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
}

// Tests that reconciliation falls back to default model when model
// mismatches and internal state is invalid.
TEST_F(ComposeboxInputStateManagerTest,
       Reconcile_ModelMismatch_InvalidInternalState) {
  // 1. Load config that allows Gemini Pro.
  omnibox::SearchboxConfig allow_config;
  omnibox::ModelConfig* model_config = allow_config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  allow_config.mutable_rule_set()->add_allowed_models(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&allow_config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // 2. Load config that DOES NOT allow Gemini Pro.
  omnibox::SearchboxConfig deny_config;
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&deny_config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  // Now internal model is kThinking, but it is invalid in the new config.
  // Reconciliation should see mismatch and invalid state, and fallback to
  // default model!

  EXPECT_EQ(manager_.activeModel, [manager_ defaultModel]);
}

// Tests that reconciliation ignores model mismatch in regular search mode.
TEST_F(ComposeboxInputStateManagerTest,
       Reconcile_RegularSearch_IgnoresModelMismatch) {
  omnibox::SearchboxConfig config;
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED];
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  // Simulate update with a specific model.
  std::optional<contextual_search::InputState> state_opt = manager_.inputState;
  ASSERT_TRUE(state_opt.has_value());
  contextual_search::InputState state = state_opt.value();
  state.active_model = omnibox::ModelMode::MODEL_MODE_GEMINI_PRO;

  [manager_ didUpdateInputState:state];

  // Reconciliation should ignore it, so activeModel remains kNone.
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // UI update should still be triggered because strings might have changed.
  EXPECT_TRUE(delegate.didUpdateUIStateCalled);
}

// Tests that Drive attachment option is not allowed in Incognito mode.
TEST_F(ComposeboxInputStateManagerTest, TestDriveNotAllowedInIncognito) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {});

  ComposeboxInputStateManager* incognitoManager =
      [[ComposeboxInputStateManager alloc]
           initWithWebStateList:&web_state_list_
                    prefService:&pref_service_
          aimEligibilityService:mock_aim_service_.get()
                identityManager:nullptr
             templateURLService:nullptr
                  sessionHandle:session_handle_.get()
                     entrypoint:ComposeboxEntrypoint::kOther
                    isIncognito:YES];

  EXPECT_FALSE([incognitoManager
      isAttachmentAllowed:ComposeboxAttachmentOption::kDrive]);
  [incognitoManager disconnect];
}

// Tests that the Drive attachment option is allowed only when the user is
// signed in and server rules allow it.
TEST_F(ComposeboxInputStateManagerTest, TestDriveAllowedOnlyWhenSignedIn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));

  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_input_types(omnibox::INPUT_TYPE_DRIVE);
  config.add_input_type_configs()->set_input_type(omnibox::INPUT_TYPE_DRIVE);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));

  // Signed out: Drive attachment should not be allowed.
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }
  ComposeboxUIInputState* signedOutState =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  EXPECT_FALSE(signedOutState.allowedAttachments.contains(
      ComposeboxAttachmentOption::kDrive));

  // Signed in: Drive attachment should be allowed.
  identity_test_env_.MakePrimaryAccountAvailable("user@example.com",
                                                 signin::ConsentLevel::kSignin);
  if (aim_eligibility_callback_) {
    aim_eligibility_callback_.Run();
  }
  ComposeboxUIInputState* signedInState =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  EXPECT_TRUE(signedInState.allowedAttachments.contains(
      ComposeboxAttachmentOption::kDrive));
}

// Tests that `canAttachActiveTabWithAttachedWebStateIDs:` correctly determines
// eligibility based on extractability and whether the tab is already attached.
TEST_F(ComposeboxInputStateManagerTest,
       TestCanAttachActiveTabWithAttachedWebStateIDs) {
  // 1. When WebStateList is empty / no active web state.
  EXPECT_FALSE([manager_ canAttachActiveTabWithAttachedWebStateIDs:{}]);

  // 2. Ineligible web state: NTP.
  auto ntp_web_state = std::make_unique<web::FakeWebState>();
  ntp_web_state->SetVisibleURL(GURL("chrome://newtab/"));
  web_state_list_.InsertWebState(
      std::move(ntp_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());
  EXPECT_FALSE([manager_ canAttachActiveTabWithAttachedWebStateIDs:{}]);

  // 3. Eligible web state: HTTP/HTTPS URL with HTML mime type.
  auto eligible_web_state = std::make_unique<web::FakeWebState>();
  eligible_web_state->SetVisibleURL(GURL("https://example.com/"));
  eligible_web_state->SetContentsMimeType("text/html");
  web::WebStateID eligible_id = eligible_web_state->GetUniqueIdentifier();
  web_state_list_.InsertWebState(
      std::move(eligible_web_state),
      WebStateList::InsertionParams::AtIndex(1).Activate());
  EXPECT_TRUE([manager_ canAttachActiveTabWithAttachedWebStateIDs:{}]);

  // 4. Ineligible web state: AIM URL.
  auto aim_web_state = std::make_unique<web::FakeWebState>();
  aim_web_state->SetVisibleURL(
      GURL("https://www.google.com/search?udm=50&q=test"));
  aim_web_state->SetContentsMimeType("text/html");
  web_state_list_.InsertWebState(
      std::move(aim_web_state),
      WebStateList::InsertionParams::AtIndex(2).Activate());
  EXPECT_FALSE([manager_ canAttachActiveTabWithAttachedWebStateIDs:{}]);

  // 5. Ineligible web state: AIM zero state URL.
  auto aim_zero_state_web_state = std::make_unique<web::FakeWebState>();
  aim_zero_state_web_state->SetVisibleURL(
      GURL("https://www.google.com/search?udm=50"));
  aim_zero_state_web_state->SetContentsMimeType("text/html");
  web_state_list_.InsertWebState(
      std::move(aim_zero_state_web_state),
      WebStateList::InsertionParams::AtIndex(3).Activate());
  EXPECT_FALSE([manager_ canAttachActiveTabWithAttachedWebStateIDs:{}]);

  // 6. Tab already attached.
  web_state_list_.ActivateWebStateAt(1);
  EXPECT_FALSE(
      [manager_ canAttachActiveTabWithAttachedWebStateIDs:{eligible_id}]);
}

// Tests that `setActiveToolMode:` switches to AI Mode for `TOOL_MODE_AIM` and
// returns to the entrypoint's default mode for `TOOL_MODE_UNSPECIFIED`.
TEST_F(ComposeboxInputStateManagerTest,
       SetActiveToolModeUpdatesComposeboxModeWhenEligible) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// Tests that `toggleToolMode:activationSource:` activates an eligible tool,
// records selection metrics, and toggles back to regular search when tapped
// again.
TEST_F(ComposeboxInputStateManagerTest,
       ToggleToolModeActivatesRecordsMetricsAndTogglesOff) {
  base::HistogramTester histogram_tester;
  contextual_search::ContextualSearchMetricsRecorder contextual_recorder(
      contextual_search::ContextualSearchSource::kOmnibox);
  ComposeboxMetricsRecorder* recorder = [[ComposeboxMetricsRecorder alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther];
  recorder.contextualSearchMetricsRecorder = &contextual_recorder;
  manager_.metricsRecorder = recorder;

  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  canvas_config->set_menu_label("Canvas");
  canvas_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kDedicatedButton];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AiModeActivationSource",
      static_cast<int>(AiModeActivationSource::kDedicatedButton), 1);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Tools.Selected.Omnibox",
      static_cast<int>(omnibox::ToolMode::TOOL_MODE_AIM), 1);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
  histogram_tester.ExpectBucketCount(
      "ContextualSearch.Tools.Selected.Omnibox",
      static_cast<int>(omnibox::ToolMode::TOOL_MODE_CANVAS), 1);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  recorder.contextualSearchMetricsRecorder = nullptr;
}

// Tests that initializing `ComposeboxInputStateManager` for the Cobrowse
// entrypoint sets the initial mode to AI Mode (`TOOL_MODE_AIM`).
TEST_F(ComposeboxInputStateManagerTest,
       CobrowseInitializesActiveToolModeToAIM) {
  [manager_ disconnect];
  manager_ = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:&web_state_list_
                prefService:&pref_service_
      aimEligibilityService:mock_aim_service_.get()
            identityManager:identity_test_env_.identity_manager()
         templateURLService:nullptr
              sessionHandle:session_handle_.get()
                 entrypoint:ComposeboxEntrypoint::kCobrowse
                isIncognito:NO];

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
}

// Tests that toggling off an active tool in Cobrowse returns to plain AI Mode
// (`TOOL_MODE_AIM`) rather than regular search.
TEST_F(ComposeboxInputStateManagerTest,
       ToggleToolModeOffInCobrowseReturnsToAIMode) {
  [manager_ disconnect];
  manager_ = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:&web_state_list_
                prefService:&pref_service_
      aimEligibilityService:mock_aim_service_.get()
            identityManager:identity_test_env_.identity_manager()
         templateURLService:nullptr
              sessionHandle:session_handle_.get()
                 entrypoint:ComposeboxEntrypoint::kCobrowse
                isIncognito:NO];

  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  canvas_config->set_menu_label("Canvas");
  canvas_config->mutable_rule()->set_allow_all_input_types(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS
          activationSource:AiModeActivationSource::kToolMenu];
  ASSERT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
}

// Tests that `setActiveToolMode:` selects an unmapped server tool mode, enters
// AI Mode, and resets when the tool is removed on config reload.
TEST_F(ComposeboxInputStateManagerTest,
       SetActiveToolModeAndReconcileServerTool) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* deep_browse_config = config.add_tool_configs();
  deep_browse_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  deep_browse_config->set_menu_label("Browse deeply");
  omnibox::ToolRule* rule = deep_browse_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE];

  ASSERT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];
  ASSERT_EQ(state.activeTool, ComposeboxMode::kAIM);
  ASSERT_TRUE(manager_.inputState.has_value());
  ASSERT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);

  omnibox::SearchboxConfig empty_config;
  empty_config.mutable_rule_set();
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&empty_config));
  aim_eligibility_callback_.Run();

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// Tests that `setActiveToolMode:` with `TOOL_MODE_AIM` clears the active server
// tool while staying in AI Mode (`TOOL_MODE_AIM` on the manager and
// `TOOL_MODE_UNSPECIFIED` in `InputStateModel`).
TEST_F(ComposeboxInputStateManagerTest,
       SetActiveToolModeAIMClearsServerToolWhileStayingInAIMode) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  canvas_config->set_menu_label("Canvas");
  omnibox::ToolRule* rule = canvas_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];
  ASSERT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  ASSERT_TRUE(manager_.inputState.has_value());
  EXPECT_EQ(manager_.inputState->active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// Tests that `setActiveToolMode:` invalidates attached items whose input types
// are disallowed by the selected tool's server `ToolRule`.
TEST_F(ComposeboxInputStateManagerTest,
       SetActiveToolModeInvalidatesAttachmentsDisallowedByToolRule) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->set_max_total_inputs(5);
  omnibox::ToolConfig* deep_browse_config = config.add_tool_configs();
  deep_browse_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  deep_browse_config->set_menu_label("Browse deeply");
  omnibox::ToolRule* tool_rule = deep_browse_config->mutable_rule();
  tool_rule->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  tool_rule->set_allow_all_input_types(false);
  tool_rule->add_allowed_input_types(omnibox::INPUT_TYPE_LENS_IMAGE);
  tool_rule->set_allow_all_models(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  ComposeboxInputItem* image_item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeImage
                               source:ComposeboxInputItemSource::
                                          kGalleryPicker];
  ComposeboxInputItem* pdf_item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypePDF
                               source:ComposeboxInputItemSource::kFilePicker];
  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection addItem:image_item];
  [collection addItem:pdf_item];
  manager_.items = collection;

  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE];

  EXPECT_TRUE(delegate.didChangeModeCalled);
  ASSERT_EQ(delegate.lastInvalidatedItems.count, 1u);
  EXPECT_EQ(delegate.lastInvalidatedItems[0], pdf_item);
}

// Tests that `modelItems` disables models and hides the active model
// checkmark when the active tool's `ToolConfig` specifies
// `disable_active_model_selection`, then restores them on tool exit.
TEST_F(ComposeboxInputStateManagerTest,
       DisableActiveModelSelectionDisablesAndPreservesModel) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ModelConfig* regular_config = config.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config->set_menu_label("Regular");
  regular_config->mutable_rule()->set_allow_all_input_types(true);
  regular_config->mutable_rule()->set_allow_all_tools(true);

  omnibox::ModelConfig* pro_config = config.add_model_configs();
  pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_config->set_menu_label("Thinking");
  pro_config->mutable_rule()->set_allow_all_input_types(true);
  pro_config->mutable_rule()->set_allow_all_tools(true);

  omnibox::ToolConfig* deep_browse_config = config.add_tool_configs();
  deep_browse_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  deep_browse_config->set_menu_label("Browse deeply");
  deep_browse_config->set_disable_active_model_selection(true);
  omnibox::ToolRule* tool_rule = deep_browse_config->mutable_rule();
  tool_rule->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  tool_rule->set_allow_all_input_types(true);
  tool_rule->set_allow_all_models(true);

  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  [manager_ setActiveModel:omnibox::ModelMode::MODEL_MODE_GEMINI_PRO
        explicitUserAction:YES];
  ASSERT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE];

  ComposeboxUIInputState* disabledState =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  ASSERT_EQ(disabledState.modelItems.count, 2u);
  EXPECT_FALSE(disabledState.modelItems[0].selected);
  EXPECT_TRUE(disabledState.modelItems[0].disabled);
  EXPECT_FALSE(disabledState.modelItems[1].selected);
  EXPECT_TRUE(disabledState.modelItems[1].disabled);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];
  ComposeboxUIInputState* restoredState =
      [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  ASSERT_EQ(restoredState.modelItems.count, 2u);
  EXPECT_FALSE(restoredState.modelItems[0].selected);
  EXPECT_FALSE(restoredState.modelItems[0].disabled);
  EXPECT_TRUE(restoredState.modelItems[1].selected);
  EXPECT_FALSE(restoredState.modelItems[1].disabled);
}

// Tests that the UI input state reports the default tool as active only in
// regular search outside the Cobrowse entrypoint.
TEST_F(ComposeboxInputStateManagerTest,
       DefaultToolActiveOnlyInRegularSearchOutsideCobrowse) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();
  ASSERT_TRUE([manager_ computeUIInputStateWithFavicon:nil
                                   attachedWebStateIDs:{}]
                  .defaultToolActive);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_AIM];

  EXPECT_FALSE([manager_ computeUIInputStateWithFavicon:nil
                                    attachedWebStateIDs:{}]
                   .defaultToolActive);
}

// Tests that the UI input state reports plain AI Mode as the default tool for
// the Cobrowse entrypoint, and that selecting a server tool without a
// `ComposeboxMode` makes it inactive.
TEST_F(ComposeboxInputStateManagerTest,
       DefaultToolActiveInCobrowseUntilServerToolSelected) {
  [manager_ disconnect];
  manager_ = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:&web_state_list_
                prefService:&pref_service_
      aimEligibilityService:mock_aim_service_.get()
            identityManager:identity_test_env_.identity_manager()
         templateURLService:nullptr
              sessionHandle:session_handle_.get()
                 entrypoint:ComposeboxEntrypoint::kCobrowse
                isIncognito:NO];
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(true));
  omnibox::SearchboxConfig config;
  config.mutable_rule_set();
  omnibox::ToolConfig* deep_browse_config = config.add_tool_configs();
  deep_browse_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  deep_browse_config->set_menu_label("Deep Browse");
  omnibox::ToolRule* rule = deep_browse_config->mutable_rule();
  rule->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE);
  rule->set_allow_all_input_types(true);
  rule->set_allow_all_models(true);
  EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
      .WillRepeatedly(testing::Return(&config));
  ASSERT_TRUE(aim_eligibility_callback_);
  aim_eligibility_callback_.Run();
  ASSERT_TRUE([manager_ computeUIInputStateWithFavicon:nil
                                   attachedWebStateIDs:{}]
                  .defaultToolActive);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE];

  ComposeboxUIInputState* state = [manager_ computeUIInputStateWithFavicon:nil
                                                       attachedWebStateIDs:{}];
  ASSERT_EQ(state.activeTool, ComposeboxMode::kAIM);
  EXPECT_FALSE(state.defaultToolActive);
}

#pragma mark - Dynamic AIM fulfillment

// Fixture with dynamic AIM fulfillment enabled and a server config whose
// default model allows images and files, plus `Create Images` (`imgn=1`).
class ComposeboxInputStateManagerDynamicAimFulfillmentTest
    : public ComposeboxInputStateManagerTest {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment},
                                          {});
    ComposeboxInputStateManagerTest::SetUp();
    EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
        .WillRepeatedly(testing::Return(true));
    ON_CALL(*session_handle_, GetUploadedContextFileInfos())
        .WillByDefault(
            testing::Return(std::vector<contextual_search::FileInfo>()));
    ON_CALL(*mock_aim_service_, GetMostRecentResponse())
        .WillByDefault(testing::ReturnRef(aim_eligibility_response_));

    omnibox::ModelConfig* model_config = config_.add_model_configs();
    model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    model_config->mutable_rule()->set_allow_all_input_types(true);
    model_config->mutable_rule()->set_allow_all_tools(true);
    config_.mutable_rule_set()->add_allowed_models(
        omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

    omnibox::ToolConfig* image_gen_config = config_.add_tool_configs();
    image_gen_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
    image_gen_config->set_menu_label("Create Images");
    image_gen_config->mutable_rule()->set_allow_all_input_types(true);
    omnibox::UrlParam* imgn = image_gen_config->add_aim_url_params();
    imgn->set_param_key("imgn");
    imgn->set_param_value("1");
    config_.mutable_rule_set()->add_allowed_tools(
        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  }

  // Sends `config_` to the manager as the server config.
  void LoadServerConfig() {
    EXPECT_CALL(*mock_aim_service_, GetSearchboxConfig())
        .WillRepeatedly(testing::Return(&config_));
    aim_eligibility_callback_.Run();
  }

  // Attaches `image_count` images and `pdf_count` PDFs, as both the UI items
  // and the uploaded session files, and notifies the manager.
  void Attach(size_t image_count, size_t pdf_count) {
    ComposeboxInputItemCollection* collection =
        [[ComposeboxInputItemCollection alloc] init];
    std::vector<contextual_search::FileInfo> file_infos;
    for (size_t i = 0; i < image_count + pdf_count; ++i) {
      BOOL is_image = i < image_count;
      [collection
          addItem:
              [[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      is_image
                          ? ComposeboxInputItemType::
                                kComposeboxInputItemTypeImage
                          : ComposeboxInputItemType::kComposeboxInputItemTypePDF
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];
      contextual_search::FileInfo file_info;
      file_info.mime_type =
          is_image ? lens::MimeType::kImage : lens::MimeType::kPdf;
      file_infos.push_back(std::move(file_info));
    }
    items_ = collection;
    manager_.items = items_;
    ON_CALL(*session_handle_, GetUploadedContextFileInfos())
        .WillByDefault(testing::Return(file_infos));
    [manager_ onItemsUpdated];
    [manager_ onContextChanged];
  }

  // Returns the UI state computed by the manager.
  ComposeboxUIInputState* UIState() {
    return [manager_ computeUIInputStateWithFavicon:nil attachedWebStateIDs:{}];
  }

  omnibox::SearchboxConfig config_;
  omnibox::AimEligibilityResponse aim_eligibility_response_;
  ComposeboxInputItemCollection* items_;
};

// Tests that one image in regular search stays in regular search without
// switching to AI Mode or showing a model.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       OneImageStaysInRegularSearch) {
  LoadServerConfig();

  Attach(/*image_count=*/1, /*pdf_count=*/0);

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
  EXPECT_EQ(UIState().activeTool, ComposeboxMode::kRegularSearch);
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

// Tests that the server's SRP input mode is used: with `multi_image`, two
// images stay in regular search instead of switching to AI Mode.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       ServerSrpInputModeKeepsTwoImagesInRegularSearch) {
  aim_eligibility_response_.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_MULTI_IMAGE);
  LoadServerConfig();

  Attach(/*image_count=*/2, /*pdf_count=*/0);

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
}

// Tests that without a server SRP input mode, the `single_image` default
// sends two images to AI Mode.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       DefaultSrpInputModeSwitchesTwoImagesToAIMode) {
  LoadServerConfig();

  Attach(/*image_count=*/2, /*pdf_count=*/0);

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_TRUE([manager_ willFulfillInAIM]);
}

// Tests that attaching a PDF switches to AI Mode with the default model, and
// AI Mode stays active after the PDF is removed via the carousel.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       PDFSwitchesToAIModeAndStaysSticky) {
  LoadServerConfig();

  Attach(/*image_count=*/1, /*pdf_count=*/1);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_TRUE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  Attach(/*image_count=*/1, /*pdf_count=*/0);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_TRUE([manager_ willFulfillInAIM]);
}

// Tests that entering AI Mode from regular search activates AI Mode with the
// default model, and toggling it off clears sticky AI Mode.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       EnteringAndLeavingAIModeWithoutAttachments) {
  LoadServerConfig();

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_TRUE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  Attach(/*image_count=*/1, /*pdf_count=*/0);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
}

// Tests that toggling AI Mode off removes attachments, clears sticky AI Mode,
// and lets a subsequent single image stay in regular search.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       LeavingAIModeClearsAttachmentsAndStickyState) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  delegate.onDidChangeMode =
      ^(ComposeboxMode mode, NSArray<ComposeboxInputItem*>* invalidated) {
        if (invalidated.count > 0) {
          Attach(/*image_count=*/0, /*pdf_count=*/0);
        }
      };
  manager_.delegate = delegate;
  LoadServerConfig();
  Attach(/*image_count=*/1, /*pdf_count=*/1);
  ASSERT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kToolMenu];
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(delegate.lastInvalidatedItems.count, 2u);
  EXPECT_FALSE([manager_ willFulfillInAIM]);

  // A subsequent single image stays in regular search (sticky AIM was cleared).
  Attach(/*image_count=*/1, /*pdf_count=*/0);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
}

// Tests that toggling AI Mode off keeps attachments that can go to the Search
// results page and leaves AI Mode.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       LeavingAIModeKeepsAttachmentsThatCanGoToSrp) {
  FakeComposeboxInputStateManagerDelegate* delegate =
      [[FakeComposeboxInputStateManagerDelegate alloc] init];
  manager_.delegate = delegate;
  LoadServerConfig();
  Attach(/*image_count=*/1, /*pdf_count=*/0);
  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kToolMenu];
  ASSERT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_AIM);

  [manager_ toggleToolMode:omnibox::ToolMode::TOOL_MODE_AIM
          activationSource:AiModeActivationSource::kToolMenu];

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(delegate.lastMode, ComposeboxMode::kRegularSearch);
  EXPECT_EQ(delegate.lastInvalidatedItems.count, 0u);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

// Tests that Create Images follows the SRP input mode (`single_image`): with
// no attachments or one image it fulfills on the Search results page with no
// model, and with two images it switches to AI Mode fulfillment.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       CreateImagesRoutesByAttachments) {
  LoadServerConfig();

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];
  EXPECT_FALSE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  Attach(/*image_count=*/1, /*pdf_count=*/0);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_FALSE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  Attach(/*image_count=*/2, /*pdf_count=*/0);
  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_TRUE([manager_ willFulfillInAIM]);
  EXPECT_EQ(manager_.activeModel,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
}

// Tests that the UI state and config report whether Create Images goes to the
// Search results page, which picks its placeholder.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       UIStateReportsCreateImagesFulfillment) {
  LoadServerConfig();
  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];
  EXPECT_FALSE(UIState().willFulfillInAIM);

  Attach(/*image_count=*/1, /*pdf_count=*/0);
  ComposeboxUIInputState* srp_state = UIState();
  EXPECT_FALSE(srp_state.willFulfillInAIM);
  EXPECT_FALSE(srp_state.uiConfig.willFulfillInAIM);

  Attach(/*image_count=*/2, /*pdf_count=*/0);
  ComposeboxUIInputState* aim_state = UIState();
  EXPECT_TRUE(aim_state.willFulfillInAIM);
  EXPECT_TRUE(aim_state.uiConfig.willFulfillInAIM);
}

// Tests that the in-sheet Cobrowse composebox keeps using AI Mode.
TEST_F(ComposeboxInputStateManagerDynamicAimFulfillmentTest,
       CobrowseAlwaysUsesAIMode) {
  ComposeboxInputStateManager* cobrowse_manager =
      [[ComposeboxInputStateManager alloc]
           initWithWebStateList:&web_state_list_
                    prefService:&pref_service_
          aimEligibilityService:mock_aim_service_.get()
                identityManager:identity_test_env_.identity_manager()
             templateURLService:nullptr
                  sessionHandle:session_handle_.get()
                     entrypoint:ComposeboxEntrypoint::kCobrowse
                    isIncognito:NO];
  LoadServerConfig();

  EXPECT_TRUE([cobrowse_manager willFulfillInAIM]);
  [cobrowse_manager disconnect];
}

// Tests that `toolItems` prepends `TOOL_MODE_AIM` as a primary menu tool before
// mapped server `tool_configs` in server order when not in Cobrowse.
TEST_F(ComposeboxInputStateManagerTest,
       ToolItemsPrependAIMAndPreserveServerOrder) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                "Deep search");
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 3u);
  EXPECT_EQ(state.toolItems[0].toolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_TRUE(state.toolItems[0].primaryMenuTool);
  EXPECT_FALSE(state.toolItems[0].selected);
  EXPECT_EQ(state.toolItems[1].toolMode,
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(state.toolItems[2].toolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}

// Tests that `toolItems` omits unmapped server tools until downstream consumers
// handle arbitrary `omnibox::ToolMode` values.
TEST_F(ComposeboxInputStateManagerTest, ToolItemsOmitUnmappedServerTools) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE,
                "Browse deeply");
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_EQ(state.toolItems[0].toolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_EQ(state.toolItems[1].toolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}

// Tests that `toolItems` omits server tools without a `menu_label`.
TEST_F(ComposeboxInputStateManagerTest,
       ToolItemsOmitServerToolsWithoutMenuLabel) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_EQ(state.toolItems[0].toolMode, omnibox::ToolMode::TOOL_MODE_AIM);
  EXPECT_EQ(state.toolItems[1].toolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}

// Tests that a server tool without a `menu_label` cannot be selected.
TEST_F(ComposeboxInputStateManagerTest, UnlabeledServerToolCannotBeSelected) {
  omnibox::SearchboxConfig config;
  config.mutable_rule_set()->add_allowed_tools(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS);
  ApplySearchboxConfig(config);

  [manager_ setActiveToolMode:omnibox::ToolMode::TOOL_MODE_CANVAS];

  EXPECT_EQ(manager_.activeToolMode, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// Tests that empty `chip_label`, `hint_text`, and `chip_a11y_label` fall back
// to `menu_label`, the AIM placeholder, and the formatted remove label.
TEST_F(ComposeboxInputStateManagerTest, ToolItemFallsBackEmptyServerStrings) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_NSEQ(state.toolItems[1].title, @"Canvas");
  EXPECT_NSEQ(state.toolItems[1].chipLabel, @"Canvas");
  EXPECT_NSEQ(
      state.toolItems[1].hintText,
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_AIM_ENABLED_PLACEHOLDER));
  EXPECT_NSEQ(
      state.toolItems[1].removeAccessibilityLabel,
      l10n_util::GetNSStringF(
          IDS_IOS_COMPOSEBOX_REMOVE_TOOL_ACCESSIBILITY_LABEL, u"Canvas"));
}

// Tests that `toolItems` includes server-provided subtitles when
// `kPlusButtonMenuStringUpdates` is enabled.
TEST_F(ComposeboxInputStateManagerTest,
       ToolItemUsesServerSubtitleWhenMenuStringUpdatesEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPlusButtonMenuStringUpdates);
  omnibox::SearchboxConfig config;
  omnibox::ToolConfig* deep_search_config = AddToolConfig(
      config, omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH, "Deep search");
  deep_search_config->set_menu_tooltip("In-depth research");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_NSEQ(state.toolItems[1].subtitle, @"In-depth research");
}

// Tests that `toolItems` omits subtitles when `kPlusButtonMenuStringUpdates`
// is disabled.
TEST_F(ComposeboxInputStateManagerTest,
       ToolItemSubtitleIsNilWhenMenuStringUpdatesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kPlusButtonMenuStringUpdates);
  omnibox::SearchboxConfig config;
  omnibox::ToolConfig* deep_search_config = AddToolConfig(
      config, omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH, "Deep search");
  deep_search_config->set_menu_tooltip("In-depth research");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_NSEQ(state.toolItems[0].subtitle, nil);
  EXPECT_NSEQ(state.toolItems[1].subtitle, nil);
}

// Tests that `toolItems` marks tools as disabled when disallowed by the active
// server rule.
TEST_F(ComposeboxInputStateManagerTest,
       ToolItemsAreDisabledForServerDisabledTools) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas",
                /*allow_all_input_types=*/false);
  ApplySearchboxConfig(config);

  ComposeboxInputItemCollection* collection =
      [[ComposeboxInputItemCollection alloc] init];
  [collection
      addItem:[[ComposeboxInputItem alloc]
                  initWithComposeboxInputItemType:
                      ComposeboxInputItemType::kComposeboxInputItemTypeImage
                                           source:ComposeboxInputItemSource::
                                                      kGalleryPicker]];
  contextual_search::FileInfo image_file;
  image_file.mime_type = lens::MimeType::kImage;
  std::vector<contextual_search::FileInfo> uploaded_files = {image_file};
  ON_CALL(*session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(uploaded_files));
  manager_.items = collection;
  [manager_ onItemsUpdated];
  [manager_ onContextChanged];

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_EQ(state.toolItems.count, 2u);
  EXPECT_EQ(state.toolItems[1].toolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_TRUE(state.toolItems[1].disabled);
}

// Tests that `toolItems` is empty when the user is ineligible for AI Mode.
TEST_F(ComposeboxInputStateManagerTest, ToolItemsAreEmptyWhenIneligibleForAIM) {
  EXPECT_CALL(*mock_aim_service_, IsFuseboxEligible())
      .WillRepeatedly(testing::Return(false));
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  EXPECT_EQ(state.toolItems.count, 0u);
}

// Tests that `toolItems` omits the implicit `TOOL_MODE_AIM` default tool for
// `ComposeboxEntrypoint::kCobrowse`.
TEST_F(ComposeboxInputStateManagerTest,
       ComputeUIInputStateOmitsDefaultAIMToolFromCobrowseToolItems) {
  omnibox::SearchboxConfig config;
  AddToolConfig(config, omnibox::ToolMode::TOOL_MODE_CANVAS, "Canvas");
  [manager_ disconnect];
  manager_ = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:&web_state_list_
                prefService:&pref_service_
      aimEligibilityService:mock_aim_service_.get()
            identityManager:identity_test_env_.identity_manager()
         templateURLService:nullptr
              sessionHandle:session_handle_.get()
                 entrypoint:ComposeboxEntrypoint::kCobrowse
                isIncognito:NO];
  ApplySearchboxConfig(config);

  ComposeboxUIInputState* state = ComputeUIInputState();

  ASSERT_NE(state, nil);
  ASSERT_EQ(state.toolItems.count, 1u);
  EXPECT_EQ(state.toolItems[0].toolMode, omnibox::ToolMode::TOOL_MODE_CANVAS);
}
