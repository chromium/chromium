// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/autofill/autofill_ai/coordinator/autofill_ai_entity_edit_coordinator.h"

#import "base/containers/flat_set.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#import "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#import "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/autofill/model/ios_autofill_entity_data_manager_factory.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/coordinator/autofill_ai_entity_edit_coordinator+testing.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/coordinator/autofill_ai_entity_edit_mediator.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/coordinator/fake_autofill_ai_entity_edit_consumer.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_consumer.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_table_view_controller_delegate.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/utils/autofill_ai_entity_instance_builder.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/webdata_services/model/web_data_service_factory.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class AutofillAIEntityEditCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::WebDataServiceFactory::GetInstance(),
                              ios::WebDataServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));

    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_navigation_controller_ = OCMClassMock([UINavigationController class]);
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    base_navigation_controller_ = nil;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_{
      autofill::features::kAutofillAiWithDataSchema};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  id base_navigation_controller_;
  AutofillAIEntityEditCoordinator* coordinator_;
};

// Tests that the coordinator initializes and manages the view controller.
TEST_F(AutofillAIEntityEditCoordinatorTest, StartsAndStops) {
  autofill::EntityInstance instance =
      autofill::test::GetPassportEntityInstance();

  // Add the instance to the EntityDataManager so the coordinator can fetch it.
  autofill::EntityDataManager* entity_data_manager =
      IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
  entity_data_manager->AddOrUpdateEntityInstance(instance);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, true, ^{
        return entity_data_manager->GetEntityInstance(instance.guid())
            .has_value();
      }));

  coordinator_ = [[AutofillAIEntityEditCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller_
                               browser:browser_.get()
                              entityID:instance.guid()];

  [[base_navigation_controller_ expect] pushViewController:[OCMArg any]
                                                  animated:YES];

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(base_navigation_controller_);

  [coordinator_ stop];
}

// Tests that the mediator correctly sets the entity instance on the consumer.
TEST_F(AutofillAIEntityEditCoordinatorTest, MediatorSetsConsumer) {
  autofill::EntityInstance instance =
      autofill::test::GetVehicleEntityInstance();

  // Add the instance to the EntityDataManager so the coordinator can fetch it.
  autofill::EntityDataManager* entity_data_manager =
      IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
  entity_data_manager->AddOrUpdateEntityInstance(instance);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, true, ^{
        return entity_data_manager->GetEntityInstance(instance.guid())
            .has_value();
      }));

  coordinator_ = [[AutofillAIEntityEditCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller_
                               browser:browser_.get()
                              entityID:instance.guid()];

  [coordinator_ start];

  AutofillAIEntityEditMediator* mediator = coordinator_.mediator;
  ASSERT_TRUE(mediator);

  FakeAutofillAIEntityEditConsumer* consumer =
      [[FakeAutofillAIEntityEditConsumer alloc] init];
  mediator.consumer = consumer;

  EXPECT_EQ(consumer.mode, AutofillAIEntityEditMode::kViewAndEdit);
  EXPECT_GT(consumer.title.length, 0u);
  EXPECT_GT(consumer.editItems.count, 0u);
}

// Tests that the coordinator can create a new entity and presents it modally.
TEST_F(AutofillAIEntityEditCoordinatorTest, CreateNewEntity) {
  autofill::EntityType type =
      autofill::EntityType(autofill::EntityTypeName::kVehicle);

  coordinator_ = [[AutofillAIEntityEditCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller_
                               browser:browser_.get()
                            entityType:type];

  // Expect modal presentation for new entities.
  [[base_navigation_controller_ expect] presentViewController:[OCMArg any]
                                                     animated:YES
                                                   completion:nil];

  [coordinator_ start];

  EXPECT_OCMOCK_VERIFY(base_navigation_controller_);

  AutofillAIEntityEditMediator* mediator = coordinator_.mediator;
  ASSERT_TRUE(mediator);

  FakeAutofillAIEntityEditConsumer* consumer =
      [[FakeAutofillAIEntityEditConsumer alloc] init];
  mediator.consumer = consumer;

  EXPECT_GT(consumer.title.length, 0u);
  EXPECT_GE(consumer.editItems.count, 0u);
  // TODO(crbug.com/480933727): Add more verifications when the new entity is
  // created with pre-populated values.

  [coordinator_ stop];
}

// Tests that tapping the custom Wallet edit button dispatches a SceneCommand
// to open the Google Wallet URL in a new tab.
TEST_F(AutofillAIEntityEditCoordinatorTest, OpenWalletURLForServerWalletItem) {
  // Mock the SceneCommands protocol to verify URL routing.
  id mock_scene_commands = OCMStrictProtocolMock(@protocol(SceneCommands));
  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:mock_scene_commands
                   forProtocol:@protocol(SceneCommands)];

  // Create an explicit Server Wallet entity instance.
  autofill::EntityType type(autofill::EntityTypeName::kVehicle);
  autofill::EntityInstanceBuilder builder(type);
  builder.SetRecordTypeData(autofill::EntityInstance::WalletRecordTypePayload{
      .management_url = GURL()});

  for (autofill::AttributeType attr_type : type.attributes()) {
    builder.AddAttribute(autofill::AttributeInstance(attr_type));
  }

  autofill::EntityInstance wallet_instance = builder.Build();

  autofill::EntityDataManager* entity_data_manager =
      IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
  entity_data_manager->AddOrUpdateEntityInstance(wallet_instance);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, true, ^{
        return entity_data_manager->GetEntityInstance(wallet_instance.guid())
            .has_value();
      }));

  coordinator_ = [[AutofillAIEntityEditCoordinator alloc]
      initWithBaseNavigationController:base_navigation_controller_
                               browser:browser_.get()
                              entityID:wallet_instance.guid()];
  [coordinator_ start];

  // Expect that a command containing the Wallet URL is dispatched.
  OCMExpect([mock_scene_commands
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL.spec().find("wallet.google.com") !=
               std::string::npos;
      }]]);

  // Simulate the delegate callback triggered by the View Controller.
  id<AutofillAIEntityEditTableViewControllerDelegate> coordinator_as_delegate =
      (id<AutofillAIEntityEditTableViewControllerDelegate>)coordinator_;
  [coordinator_as_delegate didTapEditInWalletButton:nil];

  EXPECT_OCMOCK_VERIFY(mock_scene_commands);
}
