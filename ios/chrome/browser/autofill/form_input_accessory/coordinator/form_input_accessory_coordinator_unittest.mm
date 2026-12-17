// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_coordinator.h"

#import <UIKit/UIKit.h>

#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#import "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "ios/chrome/browser/autofill/autofill_ai/ui/autofill_ai_source_item.h"
#import "ios/chrome/browser/autofill/autofill_ai/ui/autofill_ai_sources_view_controller.h"
#import "ios/chrome/browser/autofill/form_input_accessory/public/autofill_suggestion_context_menu_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller_delegate.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_password_coordinator.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/model/ios_autofill_entity_data_manager_factory.h"
#import "ios/chrome/browser/autofill/public/autofill_settings_navigator.h"
#import "ios/chrome/browser/device_reauth/model/fake_reauthentication_service_util.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/webdata_services/model/web_data_service_factory.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

// Category exposing protocol conformance and private methods of
// `FormInputAccessoryCoordinator` for unit tests.
@interface FormInputAccessoryCoordinator (Testing) <
    AutofillAiSourcesViewControllerDelegate,
    AutofillSuggestionContextMenuHandler,
    FormInputAccessoryViewControllerDelegate,
    PasswordCoordinatorDelegate>

@property(nonatomic, strong) ManualFillInjectionHandler* injectionHandler;

- (void)showConfirmationDialogToUseOtherPassword;
- (void)showAllPasswordsForConfirmedOrigin:(const url::Origin&)confirmedOrigin
                                   frameID:(const std::string&)frameID;
@end

namespace {

using autofill::EntityInstance;
using autofill::Suggestion;
using autofill::SuggestionType;
using GmailSourceMetadata =
    EntityInstance::PersonalContextRecordTypePayload::GmailSourceMetadata;
using PersonalContextRecordTypePayload =
    EntityInstance::PersonalContextRecordTypePayload;
using Source = EntityInstance::PersonalContextRecordTypePayload::Source;

constexpr char kPassportGuid[] = "00000000-0000-4000-8000-000000000001";
constexpr char kDriversLicenseGuid[] = "00000000-0000-4000-8000-000000000002";
constexpr char kNationalIdCardGuid[] = "00000000-0000-4000-8000-000000000003";
constexpr char kVehicleGuid[] = "00000000-0000-4000-8000-000000000004";
constexpr char kKnownTravelerGuid[] = "00000000-0000-4000-8000-000000000005";
constexpr char kRedressNumberGuid[] = "00000000-0000-4000-8000-000000000006";
constexpr char kFlightReservationGuid[] =
    "00000000-0000-4000-8000-000000000007";
constexpr char kOrderGuid[] = "00000000-0000-4000-8000-000000000008";
constexpr char kShipmentGuid[] = "00000000-0000-4000-8000-000000000009";
constexpr char kTestSourceUrl[] = "https://mail.google.com/mail/u/0/#inbox/1";
constexpr char kExampleOriginUrl[] = "https://example.com/";
constexpr char kMainFrameID[] = "frame-1";

// Creates a `FormSuggestion` of `type` with an empty payload.
FormSuggestion* CreateSuggestion(SuggestionType type) {
  return [FormSuggestion suggestionWithValue:@"Test"
                          displayDescription:nil
                                        icon:nil
                                        type:type
                                     payload:Suggestion::Payload()
                              requiresReauth:NO];
}

// Creates an Autofill AI `FormSuggestion` referencing `guid`.
FormSuggestion* CreateAutofillAiSuggestion(std::string_view guid) {
  Suggestion::AutofillAiPayload payload(
      EntityInstance::EntityId{std::string(guid)});
  return [FormSuggestion suggestionWithValue:@"Test"
                          displayDescription:@"Subtitle"
                                        icon:nil
                                        type:SuggestionType::kFillAutofillAi
                                     payload:payload
                              requiresReauth:NO];
}

struct OpenSettingsTestCase {
  SuggestionType suggestion_type;
  std::string_view entity_guid;
  AutofillSettingsPage expected_page;
};

constexpr OpenSettingsTestCase kOpenSettingsTestCases[] = {
    {SuggestionType::kPasswordEntry, "",
     AutofillSettingsPage::kPasswordManager},
    {SuggestionType::kBackupPasswordEntry, "",
     AutofillSettingsPage::kPasswordManager},
    {SuggestionType::kCreditCardEntry, "", AutofillSettingsPage::kCreditCards},
    {SuggestionType::kVirtualCreditCardEntry, "",
     AutofillSettingsPage::kCreditCards},
    {SuggestionType::kAddressEntry, "", AutofillSettingsPage::kAddresses},
    {SuggestionType::kFillAutofillAi, kPassportGuid,
     AutofillSettingsPage::kIdentityDocs},
    {SuggestionType::kFillAutofillAi, kDriversLicenseGuid,
     AutofillSettingsPage::kIdentityDocs},
    {SuggestionType::kFillAutofillAi, kNationalIdCardGuid,
     AutofillSettingsPage::kIdentityDocs},
    {SuggestionType::kFillAutofillAi, kVehicleGuid,
     AutofillSettingsPage::kTravel},
    {SuggestionType::kFillAutofillAi, kKnownTravelerGuid,
     AutofillSettingsPage::kTravel},
    {SuggestionType::kFillAutofillAi, kRedressNumberGuid,
     AutofillSettingsPage::kTravel},
    {SuggestionType::kFillAutofillAi, kFlightReservationGuid,
     AutofillSettingsPage::kTravel},
    {SuggestionType::kFillAutofillAi, kOrderGuid,
     AutofillSettingsPage::kShopping},
    {SuggestionType::kFillAutofillAi, kShipmentGuid,
     AutofillSettingsPage::kShopping},
};

}  // namespace

// `ManualFillInjectionHandler` subclass returning a configurable active frame
// origin and frame ID.
@interface FakeOriginManualFillInjectionHandler : ManualFillInjectionHandler
// Security origin reported by `-activeWebFrameOrigin`.
@property(nonatomic, assign) url::Origin activeOrigin;
// Frame ID reported by `-activeWebFrameID`.
@property(nonatomic, assign) std::string activeFrameID;
// Number of times `-recordFocusedFrame` was called.
@property(nonatomic, assign) int recordFocusedFrameCount;
@end

@implementation FakeOriginManualFillInjectionHandler

- (url::Origin)activeWebFrameOrigin {
  return self.activeOrigin;
}

- (std::string)activeWebFrameID {
  return self.activeFrameID;
}

- (void)recordFocusedFrame {
  self.recordFocusedFrameCount++;
  [super recordFocusedFrame];
}

@end

class FormInputAccessoryCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::WebDataServiceFactory::GetInstance(),
                              ios::WebDataServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(ReauthenticationServiceFactory::GetInstance(),
                              base::BindOnce(&CreateFakeReauthService));
    profile_ = std::move(builder).Build();

    scene_state_ = [[SceneState alloc] init];
    scene_state_.activationLevel = SceneActivationLevelForegroundActive;
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(profile_.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    mock_navigator_ =
        OCMStrictProtocolMock(@protocol(AutofillSettingsNavigator));
    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    coordinator_ = [[FormInputAccessoryCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
    coordinator_.navigator = mock_navigator_;
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    web_state_ = nullptr;
    base_view_controller_ = nil;
    PlatformTest::TearDown();
  }

  // Installs a `FakeOriginManualFillInjectionHandler` returning `origin` and
  // `frame_id` on `coordinator_`.
  FakeOriginManualFillInjectionHandler* SetActiveFrame(
      const url::Origin& origin,
      std::string_view frame_id) {
    FakeOriginManualFillInjectionHandler* injection_handler =
        [[FakeOriginManualFillInjectionHandler alloc]
              initWithWebStateList:browser_->GetWebStateList()
              securityAlertHandler:nil
            reauthenticationModule:nil
              formSuggestionClient:nil
            autofillProviderGetter:base::BindRepeating(
                                       [](web::WebState* web_state)
                                           -> id<FormSuggestionProvider> {
                                         return nil;
                                       })];
    injection_handler.activeOrigin = origin;
    injection_handler.activeFrameID = std::string(frame_id);
    coordinator_.injectionHandler = injection_handler;
    return injection_handler;
  }

  // Populates `EntityDataManager` with one test entity for each Autofill AI
  // entity type.
  void PopulateAllEntityTypes() {
    autofill::EntityDataManager* entity_manager =
        IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
    ASSERT_NE(entity_manager, nullptr);
    entity_manager->SetPersonalContextEntitiesForTesting({
        autofill::test::GetPassportEntityInstance(
            {.guid = kPassportGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetDriversLicenseEntityInstance(
            {.guid = kDriversLicenseGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetNationalIdCardEntityInstance(
            {.guid = kNationalIdCardGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetVehicleEntityInstance(
            {.guid = kVehicleGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetKnownTravelerNumberInstance(
            {.guid = kKnownTravelerGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetRedressNumberEntityInstance(
            {.guid = kRedressNumberGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetFlightReservationEntityInstance(
            {.guid = kFlightReservationGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetOrderEntityInstance(
            {.guid = kOrderGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
        autofill::test::GetShipmentEntityInstance(
            {.guid = kShipmentGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
    });
  }

  // Populates `EntityDataManager` with a personal context passport entity.
  void PopulatePersonalContextPassport() {
    autofill::EntityDataManager* entity_manager =
        IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
    ASSERT_NE(entity_manager, nullptr);
    entity_manager->SetPersonalContextEntitiesForTesting({
        autofill::test::GetPassportEntityInstance(
            {.guid = kPassportGuid,
             .record_type = EntityInstance::RecordType::kPersonalContext}),
    });
  }

  // Populates `EntityDataManager` with an order entity containing a source and
  // a shipment entity without sources.
  void PopulateEntitiesForSourceAttribution() {
    autofill::EntityDataManager* entity_manager =
        IOSAutofillEntityDataManagerFactory::GetForProfile(profile_.get());
    ASSERT_NE(entity_manager, nullptr);
    entity_manager->SetPersonalContextEntitiesForTesting({
        autofill::test::GetOrderEntityInstance(
            {.guid = kOrderGuid,
             .record_type =
                 PersonalContextRecordTypePayload{
                     .sources = {Source{
                         .url = GURL(kTestSourceUrl),
                         .metadata =
                             GmailSourceMetadata{.title =
                                                     "Order confirmation"}}}}}),
        autofill::test::GetShipmentEntityInstance(
            {.guid = kShipmentGuid,
             .record_type = PersonalContextRecordTypePayload{.sources = {}}}),
    });
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      autofill::features::kAutofillAiWithDataSchema};
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_ = nil;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  UIViewController* base_view_controller_;
  ScopedKeyWindow scoped_key_window_;
  id mock_navigator_;
  id mock_scene_handler_;
  FormInputAccessoryCoordinator* coordinator_;
};

// Parameterized fixture, kept separate from `FormInputAccessoryCoordinatorTest`
// because `TEST_F` and `TEST_P` cannot share the same test suite name.
class FormInputAccessoryCoordinatorParamTest
    : public FormInputAccessoryCoordinatorTest,
      public testing::WithParamInterface<OpenSettingsTestCase> {};

// Tests that `openSettingsForSuggestion:` redirects to the expected settings
// page.
TEST_P(FormInputAccessoryCoordinatorParamTest, OpenSettingsForSuggestion) {
  const OpenSettingsTestCase& test_case = GetParam();
  PopulateAllEntityTypes();

  FormSuggestion* suggestion =
      test_case.suggestion_type == SuggestionType::kFillAutofillAi
          ? CreateAutofillAiSuggestion(test_case.entity_guid)
          : CreateSuggestion(test_case.suggestion_type);

  OCMExpect([mock_navigator_ openSettingsForPage:test_case.expected_page]);
  [coordinator_ openSettingsForSuggestion:suggestion];
  EXPECT_OCMOCK_VERIFY(mock_navigator_);
}

INSTANTIATE_TEST_SUITE_P(All,
                         FormInputAccessoryCoordinatorParamTest,
                         testing::ValuesIn(kOpenSettingsTestCases));

// Tests that `isPersonalContextSuggestion:` returns YES only for a suggestion
// matching a stored personal context entity.
TEST_F(FormInputAccessoryCoordinatorTest, IsPersonalContextSuggestion) {
  PopulatePersonalContextPassport();

  FormSuggestion* personal_context_suggestion =
      CreateAutofillAiSuggestion(kPassportGuid);
  FormSuggestion* unknown_entity_suggestion =
      CreateAutofillAiSuggestion(kDriversLicenseGuid);

  EXPECT_TRUE(
      [coordinator_ isPersonalContextSuggestion:personal_context_suggestion]);
  EXPECT_FALSE(
      [coordinator_ isPersonalContextSuggestion:unknown_entity_suggestion]);
}

// Tests that `canSuppressPersonalContextSuggestion:` returns YES only for a
// suggestion matching a stored personal context entity when
// `kAutofillAmbientAutofillSuppression` is enabled.
TEST_F(FormInputAccessoryCoordinatorTest,
       CanSuppressPersonalContextSuggestion_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list(
      autofill::features::kAutofillAmbientAutofillSuppression);
  PopulatePersonalContextPassport();

  FormSuggestion* personal_context_suggestion =
      CreateAutofillAiSuggestion(kPassportGuid);
  FormSuggestion* unknown_entity_suggestion =
      CreateAutofillAiSuggestion(kDriversLicenseGuid);

  EXPECT_TRUE([coordinator_
      canSuppressPersonalContextSuggestion:personal_context_suggestion]);
  EXPECT_FALSE([coordinator_
      canSuppressPersonalContextSuggestion:unknown_entity_suggestion]);
}

// Tests that `canSuppressPersonalContextSuggestion:` returns NO when
// `kAutofillAmbientAutofillSuppression` is disabled.
TEST_F(FormInputAccessoryCoordinatorTest,
       CanSuppressPersonalContextSuggestion_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillAmbientAutofillSuppression);
  PopulatePersonalContextPassport();

  FormSuggestion* personal_context_suggestion =
      CreateAutofillAiSuggestion(kPassportGuid);

  EXPECT_FALSE([coordinator_
      canSuppressPersonalContextSuggestion:personal_context_suggestion]);
}

// Tests that `hasSourcesForSuggestion:` returns YES only for a personal context
// entity with non-empty sources.
TEST_F(FormInputAccessoryCoordinatorTest, HasSourcesForSuggestion) {
  PopulateEntitiesForSourceAttribution();

  FormSuggestion* suggestion_with_sources =
      CreateAutofillAiSuggestion(kOrderGuid);
  FormSuggestion* suggestion_without_sources =
      CreateAutofillAiSuggestion(kShipmentGuid);

  EXPECT_TRUE([coordinator_ hasSourcesForSuggestion:suggestion_with_sources]);
  EXPECT_FALSE(
      [coordinator_ hasSourcesForSuggestion:suggestion_without_sources]);
}

// Tests that `openSourcesForSuggestion:` records
// `Autofill.Ai.AttributionSheet.Shown` as true when presenting the sources
// sheet and false when no valid sources exist.
TEST_F(FormInputAccessoryCoordinatorTest,
       OpenSourcesForSuggestion_RecordsShownMetric) {
  PopulateEntitiesForSourceAttribution();

  {
    base::HistogramTester histogram_tester;
    FormSuggestion* suggestion_without_sources =
        CreateAutofillAiSuggestion(kShipmentGuid);
    [coordinator_ openSourcesForSuggestion:suggestion_without_sources];
    EXPECT_EQ(base_view_controller_.presentedViewController, nil);
    histogram_tester.ExpectUniqueSample("Autofill.Ai.AttributionSheet.Shown",
                                        false, 1);
  }

  {
    base::HistogramTester histogram_tester;
    FormSuggestion* suggestion_with_sources =
        CreateAutofillAiSuggestion(kOrderGuid);
    [coordinator_ openSourcesForSuggestion:suggestion_with_sources];
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          UIViewController* presented =
              base_view_controller_.presentedViewController;
          return presented && !presented.beingPresented;
        }));
    histogram_tester.ExpectUniqueSample("Autofill.Ai.AttributionSheet.Shown",
                                        true, 1);
  }
}

// Tests that selecting a source item in
// `AutofillAiSourcesViewControllerDelegate` opens the source URL in a new tab
// and records `Autofill.Ai.AttributionSheet.SourceClicked`.
TEST_F(FormInputAccessoryCoordinatorTest, OpenSourceItem) {
  base::HistogramTester histogram_tester;
  AutofillAiSourceItem* gmail_item =
      [[AutofillAiSourceItem alloc] initWithTitle:@"Order confirmation"
                                         subtitle:nil
                                              URL:GURL(kTestSourceUrl)
                                             type:AutofillAiSourceType::kGmail
                                             icon:nil];

  OCMExpect([mock_scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == GURL(kTestSourceUrl);
      }]]);

  [coordinator_ sourcesViewController:nil didSelectSourceItem:gmail_item];

  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.AttributionSheet.SourceClicked",
      AutofillAiSourceType::kGmail, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.AttributionSheet.SourceClicked",
      AutofillAiSourceType::kPhotos, 0);

  const GURL photos_url("https://photos.google.com/photo/1");
  AutofillAiSourceItem* photos_item =
      [[AutofillAiSourceItem alloc] initWithTitle:@"May 1, 2026"
                                         subtitle:nil
                                              URL:photos_url
                                             type:AutofillAiSourceType::kPhotos
                                             icon:nil];

  OCMExpect([mock_scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == photos_url;
      }]]);

  [coordinator_ sourcesViewController:nil didSelectSourceItem:photos_item];

  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.AttributionSheet.SourceClicked",
      AutofillAiSourceType::kGmail, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.Ai.AttributionSheet.SourceClicked",
      AutofillAiSourceType::kPhotos, 1);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that `inputView` returns `nil` without querying
// `+[ManualFillUtil shouldUsePopover:]` when no manual fill custom input view
// controller is active.
TEST_F(FormInputAccessoryCoordinatorTest,
       InputViewSkipsPopoverCheckWhenManualFillClosed) {
  id mock_manual_fill_util = OCMClassMock([ManualFillUtil class]);
  OCMReject([mock_manual_fill_util shouldUsePopover:OCMOCK_ANY]);

  EXPECT_EQ([coordinator_ inputView], nil);

  EXPECT_OCMOCK_VERIFY(mock_manual_fill_util);
  [mock_manual_fill_util stopMocking];
}

// Tests that `inputView` returns the active manual fill input view in compact
// mode and `nil` when `shouldUsePopover:` transitions to `YES`.
TEST_F(FormInputAccessoryCoordinatorTest,
       InputViewReflectsPopoverModeWhenManualFillOpen) {
  id mock_manual_fill_util = OCMClassMock([ManualFillUtil class]);
  __block BOOL should_use_popover = NO;
  OCMStub([mock_manual_fill_util shouldUsePopover:OCMOCK_ANY])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&should_use_popover];
      });

  UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
  [coordinator_
      formInputAccessoryViewController:nil
              didPressManualFillButton:button
                           forDataType:manual_fill::ManualFillDataType::
                                           kPaymentMethod];

  EXPECT_NE([coordinator_ inputView], nil);

  should_use_popover = YES;
  EXPECT_EQ([coordinator_ inputView], nil);

  [mock_manual_fill_util stopMocking];
}

// Tests that the alert names the saved password and active-frame origins, and
// only runs completion when focus remains on the active `(origin, frameID)`.
TEST_F(FormInputAccessoryCoordinatorTest, ConfirmGroupedPasswordPresentsAlert) {
  coordinator_.injectionHandler = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:browser_->GetWebStateList()
        securityAlertHandler:nil
      reauthenticationModule:nil
        formSuggestionClient:nil
      autofillProviderGetter:base::NullCallback()];
  auto* web_state = static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState());
  web_state->SetCurrentURL(GURL("https://example.net/"));

  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto iframe = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://example.com/")));
  auto same_origin_iframe = web::FakeWebFrame::Create(
      "same_origin_child_frame_id", /*is_main_frame=*/false,
      url::Origin::Create(GURL("https://example.com/")));
  auto other_frame = web::FakeWebFrame::Create(
      web::kChildFakeFrameId2, /*is_main_frame=*/false,
      url::Origin::Create(GURL("https://other.com/")));
  web::WebFrame* iframe_ptr = iframe.get();
  web::WebFrame* same_origin_iframe_ptr = same_origin_iframe.get();
  web::WebFrame* other_frame_ptr = other_frame.get();
  frames_manager->AddWebFrame(std::move(iframe));
  frames_manager->AddWebFrame(std::move(same_origin_iframe));
  frames_manager->AddWebFrame(std::move(other_frame));
  web_state->SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                 std::move(frames_manager));

  autofill::FormActivityParams params;
  params.type = autofill::FormActivityParams::ActivityType::kFocus;
  params.has_user_gesture = true;
  autofill::TestFormActivityTabHelper tab_helper(web_state);
  tab_helper.FormActivityRegistered(iframe_ptr, params);
  [coordinator_.injectionHandler recordFocusedFrame];

  __block BOOL confirmed = NO;
  [coordinator_ showGroupedPasswordConfirmationForOrigin:@"example.org"
                                              completion:^{
                                                confirmed = YES;
                                              }];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        UIViewController* presented =
            base_view_controller_.presentedViewController;
        return presented && !presented.beingPresented;
      }));

  UIAlertController* alert = base::apple::ObjCCast<UIAlertController>(
      base_view_controller_.presentedViewController);
  ASSERT_TRUE(alert);
  EXPECT_TRUE([alert.title containsString:@"example.org"]);
  EXPECT_TRUE([alert.message containsString:@"example.org"]);
  EXPECT_TRUE([alert.message containsString:@"example.com"]);
  EXPECT_FALSE([alert.message containsString:@"example.net"]);
  ASSERT_EQ(alert.actions.count, 2u);
  EXPECT_EQ(alert.preferredAction, alert.actions[1]);

  // Invoke the confirm action directly (UIAlertAction has no public trigger).
  void (^handler)(UIAlertAction*) = [alert.actions[1] valueForKey:@"handler"];
  ASSERT_TRUE(handler);

  // Confirming after focus moved to a cross-origin frame skips completion.
  tab_helper.FormActivityRegistered(other_frame_ptr, params);
  handler(alert.actions[1]);
  EXPECT_FALSE(confirmed);

  // Confirming after focus moved to a different same-origin frame also skips
  // completion.
  tab_helper.FormActivityRegistered(same_origin_iframe_ptr, params);
  handler(alert.actions[1]);
  EXPECT_FALSE(confirmed);

  // Confirming while focus is on the active frame runs completion.
  tab_helper.FormActivityRegistered(iframe_ptr, params);
  handler(alert.actions[1]);
  EXPECT_TRUE(confirmed);
}

// Tests that grouped password confirmation succeeds after focus switches to a
// different frame from the one originally recorded when manual fill opened.
TEST_F(FormInputAccessoryCoordinatorTest,
       ConfirmGroupedPasswordAfterFocusSwitch) {
  coordinator_.injectionHandler = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:browser_->GetWebStateList()
        securityAlertHandler:nil
      reauthenticationModule:nil
        formSuggestionClient:nil
      autofillProviderGetter:base::NullCallback()];
  auto* web_state = static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState());
  web_state->SetCurrentURL(GURL("https://example.net/"));

  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto initial_frame = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://example.com/")));
  auto second_frame = web::FakeWebFrame::Create(
      web::kChildFakeFrameId2, /*is_main_frame=*/false,
      url::Origin::Create(GURL("https://other.com/")));
  web::WebFrame* initial_frame_ptr = initial_frame.get();
  web::WebFrame* second_frame_ptr = second_frame.get();
  frames_manager->AddWebFrame(std::move(initial_frame));
  frames_manager->AddWebFrame(std::move(second_frame));
  web_state->SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                 std::move(frames_manager));

  autofill::FormActivityParams params;
  params.type = autofill::FormActivityParams::ActivityType::kFocus;
  params.has_user_gesture = true;
  autofill::TestFormActivityTabHelper tab_helper(web_state);
  tab_helper.FormActivityRegistered(initial_frame_ptr, params);
  [coordinator_.injectionHandler recordFocusedFrame];

  // Focus moves to a second frame without re-recording the initial frame.
  tab_helper.FormActivityRegistered(second_frame_ptr, params);

  __block BOOL confirmed = NO;
  [coordinator_ showGroupedPasswordConfirmationForOrigin:@"example.org"
                                              completion:^{
                                                confirmed = YES;
                                              }];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        UIViewController* presented =
            base_view_controller_.presentedViewController;
        return presented && !presented.beingPresented;
      }));

  UIAlertController* alert = base::apple::ObjCCast<UIAlertController>(
      base_view_controller_.presentedViewController);
  ASSERT_TRUE(alert);
  EXPECT_TRUE([alert.message containsString:@"other.com"]);
  EXPECT_FALSE([alert.message containsString:@"example.com"]);

  void (^handler)(UIAlertAction*) = [alert.actions[1] valueForKey:@"handler"];
  ASSERT_TRUE(handler);
  handler(alert.actions[1]);
  EXPECT_TRUE(confirmed);
}

// Tests that no alert is shown when the injection handler is nil, no frame is
// active, or the active frame origin is opaque.
TEST_F(FormInputAccessoryCoordinatorTest,
       ConfirmGroupedPasswordSkipsAlertWhenFrameInvalid) {
  // Nil injection handler.
  coordinator_.injectionHandler = nil;
  [coordinator_ showGroupedPasswordConfirmationForOrigin:@"example.org"
                                              completion:^{
                                              }];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  coordinator_.injectionHandler = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:browser_->GetWebStateList()
        securityAlertHandler:nil
      reauthenticationModule:nil
        formSuggestionClient:nil
      autofillProviderGetter:base::NullCallback()];
  auto* web_state = static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState());
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
  web_state->SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                 std::move(frames_manager));

  // No active focused frame yet.
  [coordinator_ showGroupedPasswordConfirmationForOrigin:@"example.org"
                                              completion:^{
                                              }];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  // Active frame has an opaque origin.
  auto frame = web::FakeWebFrame::CreateMainWebFrame(url::Origin());
  web::WebFrame* frame_ptr = frame.get();
  frames_manager_ptr->AddWebFrame(std::move(frame));
  autofill::FormActivityParams params;
  params.type = autofill::FormActivityParams::ActivityType::kFocus;
  params.has_user_gesture = true;
  autofill::TestFormActivityTabHelper(web_state).FormActivityRegistered(
      frame_ptr, params);
  ASSERT_FALSE([coordinator_.injectionHandler activeWebFrameID].empty());
  ASSERT_TRUE([coordinator_.injectionHandler activeWebFrameOrigin].opaque());
  [coordinator_ showGroupedPasswordConfirmationForOrigin:@"example.org"
                                              completion:^{
                                              }];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
}

// Tests that `showConfirmationDialogToUseOtherPassword` presents a confirmation
// alert displaying the top-level committed URL for a valid active frame.
TEST_F(FormInputAccessoryCoordinatorTest,
       OtherPasswordDialogPresentsTopLevelURLForValidActiveFrame) {
  web_state_->SetCurrentURL(GURL("https://top-level.example/login"));
  FakeOriginManualFillInjectionHandler* injection_handler = SetActiveFrame(
      url::Origin::Create(GURL("https://iframe.example/")), "iframe-1");

  [coordinator_ showConfirmationDialogToUseOtherPassword];

  EXPECT_EQ(injection_handler.recordFocusedFrameCount, 1);
  UIAlertController* alert_controller =
      base::apple::ObjCCast<UIAlertController>(
          base_view_controller_.presentedViewController);
  ASSERT_NE(alert_controller, nil);
  EXPECT_TRUE([alert_controller.message containsString:@"top-level.example"]);
  EXPECT_FALSE([alert_controller.message containsString:@"iframe.example"]);
}

// Tests that `showConfirmationDialogToUseOtherPassword` fails closed without
// presenting an alert when the active web frame origin is opaque or its frame
// ID is empty.
TEST_F(FormInputAccessoryCoordinatorTest,
       OtherPasswordDialogFailsClosedForOpaqueOriginOrEmptyFrameID) {
  web_state_->SetCurrentURL(GURL("https://top-level.example/login"));

  FakeOriginManualFillInjectionHandler* injection_handler =
      SetActiveFrame(url::Origin(), kMainFrameID);
  [coordinator_ showConfirmationDialogToUseOtherPassword];
  EXPECT_EQ(injection_handler.recordFocusedFrameCount, 0);
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  injection_handler =
      SetActiveFrame(url::Origin::Create(GURL(kExampleOriginUrl)), "");
  [coordinator_ showConfirmationDialogToUseOtherPassword];
  EXPECT_EQ(injection_handler.recordFocusedFrameCount, 0);
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  // Opaque top-level URL (e.g., `about:blank`) must also fail closed even when
  // the active frame is valid.
  web_state_->SetCurrentURL(GURL("about:blank"));
  injection_handler = SetActiveFrame(
      url::Origin::Create(GURL(kExampleOriginUrl)), kMainFrameID);
  [coordinator_ showConfirmationDialogToUseOtherPassword];
  EXPECT_EQ(injection_handler.recordFocusedFrameCount, 0);
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
}

// Tests that `showAllPasswordsForConfirmedOrigin:frameID:` presents All
// Passwords when the active web frame matches the confirmed origin and frame
// ID.
TEST_F(FormInputAccessoryCoordinatorTest,
       OtherPasswordContinuePresentsForMatchingActiveFrame) {
  const url::Origin confirmed_origin =
      url::Origin::Create(GURL(kExampleOriginUrl));
  SetActiveFrame(confirmed_origin, kMainFrameID);

  [coordinator_ showAllPasswordsForConfirmedOrigin:confirmed_origin
                                           frameID:std::string(kMainFrameID)];

  EXPECT_TRUE([base_view_controller_.presentedViewController
      isKindOfClass:[UINavigationController class]]);
}

// Tests that `showAllPasswordsForConfirmedOrigin:frameID:` fails closed when
// the active web frame's origin changes, its frame ID changes (even within the
// same origin), or the confirmed snapshot is invalid.
TEST_F(FormInputAccessoryCoordinatorTest,
       OtherPasswordContinueFailsClosedWhenFrameOrOriginChanges) {
  const url::Origin confirmed_origin =
      url::Origin::Create(GURL(kExampleOriginUrl));

  // Cross-origin frame under the same frame ID must fail closed.
  SetActiveFrame(url::Origin::Create(GURL("https://other.test/")),
                 kMainFrameID);
  [coordinator_ showAllPasswordsForConfirmedOrigin:confirmed_origin
                                           frameID:std::string(kMainFrameID)];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  // Same-origin frame switch to a different frame ID must fail closed.
  SetActiveFrame(confirmed_origin, "frame-2");
  [coordinator_ showAllPasswordsForConfirmedOrigin:confirmed_origin
                                           frameID:std::string(kMainFrameID)];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  // Matching opaque origin (same nonce) must still fail closed.
  const url::Origin opaque_origin;
  SetActiveFrame(opaque_origin, kMainFrameID);
  [coordinator_ showAllPasswordsForConfirmedOrigin:opaque_origin
                                           frameID:std::string(kMainFrameID)];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);

  // Matching empty frame ID must still fail closed.
  SetActiveFrame(confirmed_origin, "");
  [coordinator_ showAllPasswordsForConfirmedOrigin:confirmed_origin frameID:""];
  EXPECT_EQ(base_view_controller_.presentedViewController, nil);
}
