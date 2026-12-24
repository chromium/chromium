// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/keyboard_accessory/android/address_accessory_controller_impl.h"

#include <algorithm>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/keyboard_accessory/android/accessory_controller.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_data.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_enums.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/content/browser/test_content_autofill_driver.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/origin.h"

namespace autofill {
namespace {
using autofill::UserInfo;
using base::ASCIIToUTF16;
using testing::_;
using testing::ByMove;
using testing::Mock;
using testing::NiceMock;
using testing::Return;
using testing::SaveArg;
using testing::StrictMock;
using IsFillingSourceAvailable = AccessoryController::IsFillingSourceAvailable;

constexpr char kExampleSite[] = "https://example.com";

std::u16string addresses_empty_str() {
  return l10n_util::GetStringUTF16(IDS_AUTOFILL_ADDRESS_SHEET_EMPTY_MESSAGE);
}

std::u16string manage_addresses_str() {
  return l10n_util::GetStringUTF16(
      IDS_AUTOFILL_ADDRESS_SHEET_ALL_ADDRESSES_LINK);
}

// Creates a AccessorySheetData::Builder with a "Manage Addresses" footer.
AccessorySheetData::Builder AddressAccessorySheetDataBuilder(
    const std::u16string& userInfoTitle) {
  return AccessorySheetData::Builder(AccessoryTabType::ADDRESSES, userInfoTitle)
      .AppendFooterCommand(manage_addresses_str(),
                           AccessoryAction::MANAGE_ADDRESSES);
}

std::unique_ptr<KeyedService> BuildTestPersonalDataManager(
    content::BrowserContext* context) {
  auto personal_data_manager = std::make_unique<TestPersonalDataManager>();
  personal_data_manager->test_address_data_manager().SetAutofillProfileEnabled(
      true);
  return personal_data_manager;
}

class MockAutofillClient : public TestContentAutofillClient {
 public:
  using autofill::TestContentAutofillClient::TestContentAutofillClient;
  MOCK_METHOD(url::Origin,
              GetLastCommittedPrimaryMainFrameOrigin,
              (),
              (const, override));
};

class MockAutofillDriver : public TestContentAutofillDriver {
 public:
  using TestContentAutofillDriver::TestContentAutofillDriver;
  MOCK_METHOD(void,
              ApplyFieldAction,
              (mojom::FieldActionType,
               mojom::ActionPersistence,
               const FieldGlobalId&,
               const std::u16string&,
               IsSensitiveValue),
              (override));
};

}  // namespace

class AddressAccessoryControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    NavigateAndCommit(GURL(kExampleSite));
    FocusWebContentsOnMainFrame();

    PersonalDataManagerFactory::GetInstance()->SetTestingFactory(
        GetBrowserContext(),
        base::BindRepeating(&BuildTestPersonalDataManager));

    AddressAccessoryControllerImpl::CreateForWebContents(web_contents());
    controller()->RegisterFillingSourceObserver(filling_source_observer_.Get());

    ON_CALL(autofill_client(), GetLastCommittedPrimaryMainFrameOrigin)
        .WillByDefault(Return(url::Origin::Create(GURL(kExampleSite))));
  }

  void TearDown() override {
    personal_data_manager()->test_address_data_manager().ClearProfiles();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  AddressAccessoryControllerImpl* controller() {
    return AddressAccessoryControllerImpl::FromWebContents(web_contents());
  }

  TestPersonalDataManager* personal_data_manager() {
    return static_cast<TestPersonalDataManager*>(
        PersonalDataManagerFactory::GetForBrowserContext(profile()));
  }

  MockAutofillClient& autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

  MockAutofillDriver& main_frame_autofill_driver() {
    return *autofill_driver_injector_[web_contents()];
  }


  test::AutofillUnitTestEnvironment test_environment_;
  base::MockCallback<AccessoryController::FillingSourceObserver>
      filling_source_observer_;
  TestAutofillClientInjector<NiceMock<MockAutofillClient>>
      autofill_client_injector_;
  TestAutofillDriverInjector<NiceMock<MockAutofillDriver>>
      autofill_driver_injector_;
};

TEST_F(AddressAccessoryControllerTest, ProvidesEmptySuggestionsMessage) {
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(false)));
  controller()->RefreshSuggestions();

  EXPECT_EQ(controller()->GetSheetData(),
            AddressAccessorySheetDataBuilder(addresses_empty_str()).Build());
}

TEST_F(AddressAccessoryControllerTest, IsNotRecreatedForSameWebContents) {
  AddressAccessoryControllerImpl* initial_controller =
      AddressAccessoryControllerImpl::FromWebContents(web_contents());
  EXPECT_NE(nullptr, initial_controller);
  AddressAccessoryControllerImpl::CreateForWebContents(web_contents());
  EXPECT_EQ(AddressAccessoryControllerImpl::FromWebContents(web_contents()),
            initial_controller);
}

TEST_F(AddressAccessoryControllerTest, ProvidesEmptySheetBeforeInitialRefresh) {
  EXPECT_EQ(controller()->GetSheetData(),
            AddressAccessorySheetDataBuilder(addresses_empty_str()).Build());

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(false)));
  controller()->RefreshSuggestions();

  EXPECT_EQ(controller()->GetSheetData(),
            AddressAccessorySheetDataBuilder(addresses_empty_str()).Build());
}

TEST_F(AddressAccessoryControllerTest, RefreshSuggestionsCallsUI) {
  AutofillProfile canadian = test::GetFullValidProfileForCanada();
  personal_data_manager()->address_data_manager().AddProfile(canadian);

  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  controller()->RefreshSuggestions();

  EXPECT_EQ(
      controller()->GetSheetData(),
      AddressAccessorySheetDataBuilder(/*userInfoTitle=*/std::u16string())
          .AddUserInfo()
          .AppendSimpleField(AccessorySuggestionType::kNameFull,
                             canadian.GetRawInfo(FieldType::NAME_FULL))
          .AppendSimpleField(AccessorySuggestionType::kCompanyName,
                             canadian.GetRawInfo(FieldType::COMPANY_NAME))
          .AppendSimpleField(AccessorySuggestionType::kAddressLine1,
                             canadian.GetRawInfo(FieldType::ADDRESS_HOME_LINE1))
          .AppendSimpleField(AccessorySuggestionType::kAddressLine2,
                             canadian.GetRawInfo(FieldType::ADDRESS_HOME_LINE2))
          .AppendSimpleField(AccessorySuggestionType::kZip,
                             canadian.GetRawInfo(FieldType::ADDRESS_HOME_ZIP))
          .AppendSimpleField(AccessorySuggestionType::kCity,
                             canadian.GetRawInfo(FieldType::ADDRESS_HOME_CITY))
          .AppendSimpleField(AccessorySuggestionType::kState,
                             canadian.GetRawInfo(FieldType::ADDRESS_HOME_STATE))
          .AppendSimpleField(
              AccessorySuggestionType::kCountry,
              canadian.GetRawInfo(FieldType::ADDRESS_HOME_COUNTRY))
          .AppendSimpleField(
              AccessorySuggestionType::kPhoneNumber,
              canadian.GetRawInfo(FieldType::PHONE_HOME_WHOLE_NUMBER))
          .AppendSimpleField(AccessorySuggestionType::kEmailAddress,
                             canadian.GetRawInfo(FieldType::EMAIL_ADDRESS))
          .Build());
}

TEST_F(AddressAccessoryControllerTest, TriggersRefreshWhenDataChanges) {
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(false)));
  EXPECT_CALL(filling_source_observer_,
              Run(controller(), IsFillingSourceAvailable(true)));
  // A refresh without data stores an empty sheet and registers an observer.
  controller()->RefreshSuggestions();

  EXPECT_EQ(controller()->GetSheetData(),
            AddressAccessorySheetDataBuilder(addresses_empty_str()).Build());

  // When new data is added, a refresh is automatically triggered.
  AutofillProfile email = test::GetIncompleteProfile2();
  personal_data_manager()->address_data_manager().AddProfile(email);
  EXPECT_EQ(
      controller()->GetSheetData(),
      AddressAccessorySheetDataBuilder(/*userInfoTitle=*/std::u16string())
          .AddUserInfo()
          /*name full:*/
          .AppendSimpleField(AccessorySuggestionType::kNameFull,
                             std::u16string())
          /*company name:*/
          .AppendSimpleField(AccessorySuggestionType::kCompanyName,
                             std::u16string())
          /*address line1:*/
          .AppendSimpleField(AccessorySuggestionType::kAddressLine1,
                             std::u16string())
          /*address line2:*/
          .AppendSimpleField(AccessorySuggestionType::kAddressLine2,
                             std::u16string())
          /*address zip:*/
          .AppendSimpleField(AccessorySuggestionType::kZip, std::u16string())
          /*address city:*/
          .AppendSimpleField(AccessorySuggestionType::kCity, std::u16string())
          /*address state:*/
          .AppendSimpleField(AccessorySuggestionType::kState, std::u16string())
          /*address country:*/
          .AppendSimpleField(AccessorySuggestionType::kCountry,
                             std::u16string())
          /*phone number:*/
          .AppendSimpleField(AccessorySuggestionType::kPhoneNumber,
                             std::u16string())
          .AppendSimpleField(AccessorySuggestionType::kEmailAddress,
                             email.GetRawInfo(FieldType::EMAIL_ADDRESS))
          .Build());
}

TEST_F(AddressAccessoryControllerTest, FillsFieldOfFocusedFrame) {
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*main_rfh()->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(main_frame_autofill_driver(),
              ApplyFieldAction(mojom::FieldActionType::kReplaceAll,
                               mojom::ActionPersistence::kFill, field_id,
                               std::u16string(u"Main Street 1"),
                               IsSensitiveValue(false)));
  controller()->OnFillingTriggered(
      field_id, AccessorySheetField::Builder()
                    .SetSuggestionType(AccessorySuggestionType::kAddressLine1)
                    .SetDisplayText(u"Main Street 1")
                    .SetSelectable(true)
                    .Build());
}

// The field id handed to the controller can name a frame that lost focus in
// the meantime. Address data must not go there.
TEST_F(AddressAccessoryControllerTest, DoesNotFillFieldOfUnfocusedFrame) {
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  ASSERT_EQ(web_contents()->GetFocusedFrame(), main_rfh());
  FieldGlobalId field_id{
      .frame_token = LocalFrameToken(*child->GetFrameToken()),
      .renderer_id = FieldRendererId(123)};

  EXPECT_CALL(main_frame_autofill_driver(), ApplyFieldAction).Times(0);
  controller()->OnFillingTriggered(
      field_id, AccessorySheetField::Builder()
                    .SetSuggestionType(AccessorySuggestionType::kAddressLine1)
                    .SetDisplayText(u"Main Street 1")
                    .SetSelectable(true)
                    .Build());
}

}  // namespace autofill
