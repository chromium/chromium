// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/autofill/autofill_and_passwords/coordinator/shopping_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#import "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_prefs.h"
#import "components/autofill/core/common/dense_set.h"
#import "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/personal_context/core/personal_context_prefs.h"
#import "components/prefs/pref_service.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/autofill/model/ios_autofill_entity_data_manager_factory.h"
#import "ios/chrome/browser/autofill/public/autofill_settings_navigator.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_item.h"
#import "ios/chrome/browser/settings/autofill/autofill_and_passwords/coordinator/autofill_ai_base_mediator_protected.h"
#import "ios/chrome/browser/settings/autofill/autofill_and_passwords/ui/shopping_consumer.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/webdata_services/model/web_data_service_factory.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class ShoppingMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::WebDataServiceFactory::GetInstance(),
                              ios::WebDataServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));

    profile_ = std::move(builder).Build();
    autofill::EntityDataManager* entity_data_manager =
        IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());

    mediator_ = [[ShoppingMediator alloc]
        initWithEntityDataManager:entity_data_manager
                      prefService:profile_->GetPrefs()];
    consumer_ = OCMProtocolMock(@protocol(ShoppingConsumer));
  }

  void TearDown() override {
    [mediator_ disconnect];
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_{
      autofill::features::kAutofillAiWithDataSchema};
  std::unique_ptr<TestProfileIOS> profile_;
  ShoppingMediator* mediator_;
  id consumer_;
};

// Tests that setting the consumer does not crash.
TEST_F(ShoppingMediatorTest, SetsConsumerValuesSafe) {
  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  OCMExpect([consumer_ setShouldShowSuggestionsFromGemini:NO enabled:YES]);
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that pushing items correctly splits them by entity type and calls
// the corresponding consumer setters.
TEST_F(ShoppingMediatorTest, SplitsItemsByType) {
  AutofillAIEntityItem* order =
      [[AutofillAIEntityItem alloc] initWithType:kAutofillAIBaseItemTypeEntity];
  order.entityTypeName = autofill::EntityTypeName::kOrder;

  AutofillAIEntityItem* shipment =
      [[AutofillAIEntityItem alloc] initWithType:kAutofillAIBaseItemTypeEntity];
  shipment.entityTypeName = autofill::EntityTypeName::kShipment;

  OCMExpect([consumer_ setShoppingWithOrders:@[ order ]
                                   shipments:@[ shipment ]]);

  mediator_.consumer = consumer_;
  [mediator_ pushItemsToConsumer:@[ order, shipment ]];

  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that the mediator returns the correct supported entity types.
TEST_F(ShoppingMediatorTest, SupportedEntityTypes) {
  autofill::DenseSet<autofill::EntityTypeName> expected_types = {
      autofill::EntityTypeName::kOrder, autofill::EntityTypeName::kShipment};
  EXPECT_EQ([mediator_ supportedEntityTypes], expected_types);
}

// Tests that setting the consumer to nil after disconnect does not crash.
TEST_F(ShoppingMediatorTest, DoesNotCrashOnSetConsumerNilAfterDisconnect) {
  mediator_.consumer = consumer_;
  [mediator_ disconnect];

  mediator_.consumer = nil;
}

// Tests that setting a non-nil consumer after disconnect does not crash.
TEST_F(ShoppingMediatorTest, DoesNotCrashOnSetConsumerAfterDisconnect) {
  [mediator_ disconnect];

  mediator_.consumer = consumer_;
}

// Tests that calling `didToggleShopping` updates the preference.
TEST_F(ShoppingMediatorTest, TogglesShoppingPref) {
  PrefService* prefs = profile_->GetPrefs();
  prefs->SetBoolean(autofill::prefs::kAutofillAiShoppingEntitiesEnabled, false);

  [mediator_ didToggleShopping:YES];
  EXPECT_TRUE(
      prefs->GetBoolean(autofill::prefs::kAutofillAiShoppingEntitiesEnabled));

  [mediator_ didToggleShopping:NO];
  EXPECT_FALSE(
      prefs->GetBoolean(autofill::prefs::kAutofillAiShoppingEntitiesEnabled));
}

// Tests that a preference change updates the consumer toggle state.
TEST_F(ShoppingMediatorTest, PrefChangeUpdatesConsumer) {
  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, false);
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, true);
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShoppingToggleState:NO enabled:YES managed:NO]);
  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, false);
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that a preference change for address autofill updates the consumer
// toggle enabled state.
TEST_F(ShoppingMediatorTest, AutofillProfilePrefChangeUpdatesConsumer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      autofill::features::kAutofillEnableAutofillSettingsEnterprisePolicy);

  profile_->GetPrefs()->SetBoolean(autofill::prefs::kAutofillProfileEnabled,
                                   true);
  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, true);
  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShoppingToggleState:NO enabled:NO managed:NO]);
  profile_->GetPrefs()->SetBoolean(autofill::prefs::kAutofillProfileEnabled,
                                   false);
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  profile_->GetPrefs()->SetBoolean(autofill::prefs::kAutofillProfileEnabled,
                                   true);
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that a preference change for address autofill does not affect the
// consumer toggle enabled state when the enterprise policy feature is enabled.
TEST_F(ShoppingMediatorTest,
       AutofillProfilePrefChangeUpdatesConsumer_EnterprisePolicy) {
  base::test::ScopedFeatureList scoped_feature_list(
      autofill::features::kAutofillEnableAutofillSettingsEnterprisePolicy);

  profile_->GetPrefs()->SetBoolean(autofill::prefs::kAutofillProfileEnabled,
                                   true);
  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, true);
  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  profile_->GetPrefs()->SetBoolean(autofill::prefs::kAutofillProfileEnabled,
                                   false);
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that a policy preference change updates the consumer toggle managed
// state.
TEST_F(ShoppingMediatorTest, PolicyPrefChangeUpdatesConsumer) {
  using optimization_guide::EnterprisePolicyValue;
  const std::string kPolicyPref = optimization_guide::prefs::
      kAutofillPredictionImprovementsEnterprisePolicyAllowed;

  profile_->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillAiShoppingEntitiesEnabled, true);
  profile_->GetPrefs()->SetInteger(
      kPolicyPref, static_cast<int>(EnterprisePolicyValue::kAllow));
  mediator_.consumer = consumer_;

  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:YES]);
  profile_->GetPrefs()->SetInteger(
      kPolicyPref, static_cast<int>(EnterprisePolicyValue::kDisable));
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  profile_->GetPrefs()->SetInteger(
      kPolicyPref, static_cast<int>(EnterprisePolicyValue::kAllow));
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that only the entity types supported by ShoppingMediator return
// AutofillSettingsPage::kShopping from AutofillSettingsPageForEntityTypeName.
TEST_F(ShoppingMediatorTest, AutofillSettingsPageMappingIsSynced) {
  for (autofill::EntityTypeName type :
       autofill::DenseSet<autofill::EntityTypeName>::all()) {
    std::optional<AutofillSettingsPage> page =
        AutofillSettingsPageForEntityTypeName(type);
    if ([mediator_ supportedEntityTypes].contains(type)) {
      EXPECT_EQ(page, AutofillSettingsPage::kShopping);
    } else {
      EXPECT_NE(page, AutofillSettingsPage::kShopping);
    }
  }
}

// Tests that a preference change for personal context updates the consumer.
TEST_F(ShoppingMediatorTest, PersonalContextPrefChangeUpdatesConsumer) {
  profile_->GetPrefs()->SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);
  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  OCMExpect([consumer_ setShouldShowSuggestionsFromGemini:NO enabled:NO]);
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);

  OCMExpect([consumer_ setShouldShowSuggestionsFromGemini:NO enabled:YES]);
  profile_->GetPrefs()->SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      true);
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests that setting suggestions show state updates the consumer.
TEST_F(ShoppingMediatorTest, SuggestionsFromGeminiShowUpdatesConsumer) {
  OCMExpect([consumer_ setShoppingToggleState:YES enabled:YES managed:NO]);
  OCMExpect([consumer_ setShouldShowSuggestionsFromGemini:YES enabled:YES]);

  mediator_.shouldShowSuggestionsFromGemini = YES;
  mediator_.consumer = consumer_;
  EXPECT_OCMOCK_VERIFY(consumer_);
}
