// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/all_passwords_bottom_sheet_controller.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/types/optional_ref.h"
#include "base/types/pass_key.h"
#include "chrome/browser/password_manager/password_manager_test_util.h"
#include "chrome/browser/ui/android/passwords/all_passwords_bottom_sheet_view.h"
#include "chrome/browser/ui/android/passwords/all_passwords_bottom_sheet_view_impl.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-forward.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/origin_credential_store.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/browser/stub_password_manager_driver.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/safe_browsing/core/browser/password_protection/stub_password_reuse_detection_manager_client.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "net/cert/cert_status_flags.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/view_android.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using ::testing::_;
using ::testing::ByMove;
using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Pointee;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

using autofill::mojom::FocusedFieldType;
using base::test::RunOnceCallback;
using device_reauth::MockDeviceAuthenticator;
using password_manager::PasswordForm;
using password_manager::PasswordString;
using password_manager::TestPasswordStore;
using password_manager::UiCredential;

using CallbackFunctionMock = testing::MockFunction<void()>;

using DismissCallback = base::MockCallback<base::OnceCallback<void()>>;

using RequestsToFillPassword =
    AllPasswordsBottomSheetController::RequestsToFillPassword;

constexpr char kExampleCom[] = "https://example.com";
constexpr char kExampleOrg[] = "http://www.example.org";
constexpr char kExampleDe[] = "https://www.example.de";

constexpr char16_t kUsername1[] = u"alice";
constexpr char16_t kUsername2[] = u"bob";

constexpr char16_t kPassword[] = u"password123";

class MockPasswordManagerDriver
    : public password_manager::StubPasswordManagerDriver {
 public:
  MockPasswordManagerDriver() {
    ON_CALL(*this, CanShowAutofillUi).WillByDefault(testing::Return(true));
    ON_CALL(*this, IsRenderFrameHostSupported)
        .WillByDefault(testing::Return(true));
    ON_CALL(*this, HasValidURL).WillByDefault(testing::Return(true));
    ON_CALL(*this, GetLastCommittedOrigin)
        .WillByDefault(testing::ReturnRef(origin_));
    ON_CALL(*this, GetLastCommittedURL).WillByDefault(testing::ReturnRef(url_));
  }

  MOCK_METHOD(void,
              FillIntoFocusedField,
              (bool, const std::u16string&),
              (override));
  MOCK_METHOD(bool, CanShowAutofillUi, (), (const, override));
  MOCK_METHOD(bool, IsRenderFrameHostSupported, (), (override));
  MOCK_METHOD(bool, HasValidURL, (bool), (override));
  MOCK_METHOD(const url::Origin&,
              GetLastCommittedOrigin,
              (),
              (const, override));
  MOCK_METHOD(const GURL&, GetLastCommittedURL, (), (const, override));

  void SetLastCommittedOrigin(const url::Origin& origin) { origin_ = origin; }
  void SetLastCommittedURL(const GURL& url) { url_ = url; }

 private:
  url::Origin origin_;
  GURL url_;
};

class MockAllPasswordsBottomSheetView : public AllPasswordsBottomSheetView {
 public:
  MOCK_METHOD(void,
              Show,
              (const std::vector<password_manager::PasswordForm>&,
               FocusedFieldType),
              (override));
};

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(bool,
              IsFillingEnabled,
              (const url::Origin&, base::optional_ref<const GURL>),
              (const, override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (device_reauth::DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (device_reauth::DeviceAuthenticator*),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthenticator>,
              GetDeviceAuthenticator,
              (),
              (override));
};

class MockPasswordReuseDetectionManagerClient
    : public safe_browsing::StubPasswordReuseDetectionManagerClient {
 public:
  MOCK_METHOD(void, OnPasswordSelected, (const std::u16string&), (override));
};

}  // namespace

PasswordForm MakeSavedPassword(const std::string& signon_realm,
                               const std::u16string& username) {
  PasswordForm form;
  form.signon_realm = signon_realm;
  form.url = GURL(signon_realm);
  form.username_value = username;
  form.password_value = PasswordString(kPassword);
  form.in_store = PasswordForm::Store::kProfileStore;
  return form;
}

PasswordForm MakePasswordException(const std::string& signon_realm) {
  PasswordForm form;
  form.blocked_by_user = true;
  form.signon_realm = signon_realm;
  form.url = GURL(signon_realm);
  form.in_store = PasswordForm::Store::kProfileStore;
  return form;
}

class AllPasswordsBottomSheetControllerTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  AllPasswordsBottomSheetControllerTest() {
    scoped_feature_list_.InitWithFeatures(
        {password_manager::features::kBiometricTouchToFill}, {});
  }

  void SetUpValidHttpsPage() {
    NavigateAndCommit(GURL(kExampleCom));
    web_contents()->WasShown();
    content::NavigationEntry* entry =
        web_contents()->GetController().GetLastCommittedEntry();
    ASSERT_TRUE(entry);
    entry->GetSSL().certificate =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    ASSERT_TRUE(entry->GetSSL().certificate);
    driver_.SetLastCommittedOrigin(url::Origin::Create(GURL(kExampleCom)));
    ON_CALL(*mock_pwd_manager_client_, IsFillingEnabled)
        .WillByDefault(Return(true));
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    SetUpValidHttpsPage();
    profile_store_ = CreateAndUseTestPasswordStore(profile());
    profile_store_->Init();
    createAllPasswordsController(FocusedFieldType::kFillablePasswordField);
  }

  void createAllPasswordsController(
      autofill::mojom::FocusedFieldType focused_field_type,
      base::WeakPtr<password_manager::PasswordManagerDriver> driver) {
    std::unique_ptr<MockAllPasswordsBottomSheetView> mock_view_unique_ptr =
        std::make_unique<MockAllPasswordsBottomSheetView>();
    mock_view_ = mock_view_unique_ptr.get();
    all_passwords_controller_ =
        std::make_unique<AllPasswordsBottomSheetController>(
            base::PassKey<AllPasswordsBottomSheetControllerTest>(),
            web_contents(), std::move(mock_view_unique_ptr), driver,
            profile_store_.get(), account_store_.get(),
            dissmissal_callback_.Get(), focused_field_type,
            mock_pwd_manager_client_.get(),
            mock_pwd_reuse_detection_manager_client_.get());
  }

  void createAllPasswordsController(
      autofill::mojom::FocusedFieldType focused_field_type) {
    createAllPasswordsController(focused_field_type, driver_.AsWeakPtr());
  }

  void TearDown() override {
    profile_store_->ShutdownOnUIThread();
    if (account_store_) {
      account_store_->ShutdownOnUIThread();
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }

  MockPasswordManagerDriver& driver() { return driver_; }

  TestPasswordStore& profile_store() { return *profile_store_; }
  TestPasswordStore& account_store() { return *account_store_; }

  MockAllPasswordsBottomSheetView& view() { return *mock_view_; }

  AllPasswordsBottomSheetController* all_passwords_controller() {
    return all_passwords_controller_.get();
  }

  DismissCallback& dismissal_callback() { return dissmissal_callback_; }

  void RunUntilIdle() { task_environment()->RunUntilIdle(); }

  MockPasswordManagerClient& client() {
    return *mock_pwd_manager_client_.get();
  }

  MockPasswordReuseDetectionManagerClient&
  password_reuse_detection_manager_client() {
    return *mock_pwd_reuse_detection_manager_client_.get();
  }

 protected:
  NiceMock<MockPasswordManagerDriver> driver_;
  scoped_refptr<TestPasswordStore> profile_store_;
  scoped_refptr<TestPasswordStore> account_store_;

  raw_ptr<MockAllPasswordsBottomSheetView> mock_view_;
  DismissCallback dissmissal_callback_;
  std::unique_ptr<AllPasswordsBottomSheetController> all_passwords_controller_;
  std::unique_ptr<NiceMock<MockPasswordManagerClient>>
      mock_pwd_manager_client_ =
          std::make_unique<NiceMock<MockPasswordManagerClient>>();
  std::unique_ptr<MockPasswordReuseDetectionManagerClient>
      mock_pwd_reuse_detection_manager_client_ =
          std::make_unique<MockPasswordReuseDetectionManagerClient>();
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(AllPasswordsBottomSheetControllerTest, Show) {
  auto form1 = MakeSavedPassword(kExampleCom, kUsername1);
  auto form2 = MakeSavedPassword(kExampleCom, kUsername2);
  auto form3 = MakeSavedPassword(kExampleOrg, kUsername1);
  auto form4 = MakeSavedPassword(kExampleOrg, kUsername2);

  profile_store().AddLogin(password_manager::FromPasswordForm(form1));
  profile_store().AddLogin(password_manager::FromPasswordForm(form2));
  profile_store().AddLogin(password_manager::FromPasswordForm(form3));
  profile_store().AddLogin(password_manager::FromPasswordForm(form4));
  // Exceptions are not shown. Sites where saving is disabled still show pwds.
  profile_store().AddLogin(
      password_manager::FromPasswordForm(MakePasswordException(kExampleDe)));
  profile_store().AddLogin(
      password_manager::FromPasswordForm(MakePasswordException(kExampleCom)));

  EXPECT_CALL(view(), Show(UnorderedElementsAre(Eq(form1), Eq(form2), Eq(form3),
                                                Eq(form4)),
                           FocusedFieldType::kFillablePasswordField));
  all_passwords_controller()->Show();

  // Show method uses the store which has async work.
  RunUntilIdle();
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       CallingShowMultipleTimesHasNoEffect) {
  auto form1 = MakeSavedPassword(kExampleCom, kUsername1);
  auto form2 = MakeSavedPassword(kExampleCom, kUsername2);

  profile_store().AddLogin(password_manager::FromPasswordForm(form1));
  profile_store().AddLogin(password_manager::FromPasswordForm(form2));

  EXPECT_CALL(view(), Show(UnorderedElementsAre(Eq(form1), Eq(form2)),
                           FocusedFieldType::kFillablePasswordField))
      .Times(1);
  all_passwords_controller()->Show();
  all_passwords_controller()->Show();
  all_passwords_controller()->Show();

  // Show method uses the store which has async work.
  RunUntilIdle();
}

TEST_F(AllPasswordsBottomSheetControllerTest, FillsUsernameWithoutAuth) {
  createAllPasswordsController(FocusedFieldType::kFillableUsernameField);

  EXPECT_CALL(client(), GetDeviceAuthenticator).Times(0);
  EXPECT_CALL(driver(),
              FillIntoFocusedField(false, std::u16string(kUsername1)));
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       FillsOnlyUsernameIfNotPasswordFillRequested) {
  EXPECT_CALL(client(), GetDeviceAuthenticator).Times(0);

  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kUsername1)));

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

class AllPasswordsBottomSheetControllerReauthTest
    : public base::test::WithFeatureOverride,
      public AllPasswordsBottomSheetControllerTest {
 public:
  AllPasswordsBottomSheetControllerReauthTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kDeviceReauthRefactor) {}

  bool is_refactor_enabled() const { return IsParamFeatureEnabled(); }
};

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       FillsPasswordIfAuthNotAvailable) {
  // Auth is required to fill passwords in Android automotive.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP();
  }

  auto authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();
  EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage).Times(0);
  EXPECT_CALL(*authenticator_ptr, Cancel).Times(0);
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(false));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  if (is_refactor_enabled()) {
    EXPECT_CALL(client(), GetDeviceAuthenticator).Times(0);
  } else {
    EXPECT_CALL(client(), GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(std::move(authenticator))));
  }
  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kPassword)));
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       FillsPasswordIfAuthSuccessful) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(true));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kPassword)));
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       DoesntFillPasswordIfAuthFailed) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(false));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kPassword)))
      .Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       DoesNotFillPasswordAfterReauthWhenCannotShowAutofillUi) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
  ASSERT_TRUE(auth_callback);

  ON_CALL(driver(), CanShowAutofillUi).WillByDefault(Return(false));
  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(password_reuse_detection_manager_client(), OnPasswordSelected)
      .Times(0);
  EXPECT_CALL(dismissal_callback(), Run());
  std::move(auth_callback).Run(true);
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest, CancelsAuthIfDestroyed) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage);
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kPassword)))
      .Times(0);

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));

  EXPECT_CALL(*authenticator_ptr, Cancel());
}

// Verifies that destroying the controller while reauthentication is in progress
// cancels authentication without invoking `dismissal_callback_` when `Cancel()`
// synchronously runs the authentication callback.
TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       DoesNotInvokeDismissalCallbackWhenCanceledDuringDestruction) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();
  auto* authenticator_ptr = authenticator.get();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator_ptr, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  EXPECT_CALL(driver(), FillIntoFocusedField(/*is_password=*/true,
                                             std::u16string(kPassword)))
      .Times(0);
  EXPECT_CALL(dismissal_callback(), Run()).Times(0);

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
  ASSERT_TRUE(auth_callback);

  testing::Mock::VerifyAndClearExpectations(authenticator_ptr);
  EXPECT_CALL(*authenticator_ptr, Cancel()).WillOnce([&auth_callback]() {
    EXPECT_TRUE(auth_callback.IsCancelled());
    std::move(auth_callback).Run(/*success=*/false);
  });

  mock_view_ = nullptr;
  all_passwords_controller_.reset();
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       FillsPasswordWhenTabHiddenAfterAuth) {
  auto authenticator = std::make_unique<MockDeviceAuthenticator>();
  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(*authenticator, AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));
  EXPECT_CALL(client(), GetDeviceAuthenticator)
      .WillOnce(Return(ByMove(std::move(authenticator))));

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
  ASSERT_TRUE(auth_callback);

  // Hiding the tab while the system reauth prompt is active must not block
  // filling once authentication succeeds.
  web_contents()->WasHidden();
  EXPECT_CALL(driver(), FillIntoFocusedField(true, std::u16string(kPassword)));
  EXPECT_CALL(dismissal_callback(), Run());
  std::move(auth_callback).Run(true);
}

TEST_P(AllPasswordsBottomSheetControllerReauthTest,
       DoesNotFillOrPromptWhenTabIsHiddenOnSelection) {
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  web_contents()->WasHidden();

  EXPECT_CALL(client(), IsReauthBeforeFillingRequired).Times(0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy).Times(0);
  EXPECT_CALL(client(), GetDeviceAuthenticator).Times(0);
  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    AllPasswordsBottomSheetControllerReauthTest);

TEST_F(AllPasswordsBottomSheetControllerTest, OnDismiss) {
  EXPECT_CALL(dismissal_callback(), Run());
  all_passwords_controller()->OnDismiss();
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       OnCredentialSelectedTriggersPhishGuard) {
  if (base::android::device_info::is_automotive()) {
    auto authenticator = std::make_unique<MockDeviceAuthenticator>();
    ON_CALL(client(), IsReauthBeforeFillingRequired)
        .WillByDefault(Return(true));
    ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
        .WillByDefault(Return(true));
    ON_CALL(*authenticator, AuthenticateWithMessage)
        .WillByDefault(
            base::test::RunOnceCallbackRepeatedly<1>(/*auth_succeeded=*/true));
    EXPECT_CALL(client(), GetDeviceAuthenticator)
        .WillOnce(Return(ByMove(std::move(authenticator))));
  }

  EXPECT_CALL(password_reuse_detection_manager_client(),
              OnPasswordSelected(std::u16string(kPassword)));

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       PhishGuardIsNotCalledForUsernameInPasswordField) {
  EXPECT_CALL(password_reuse_detection_manager_client(), OnPasswordSelected)
      .Times(0);

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       PhishGuardIsNotCalledForUsername) {
  createAllPasswordsController(FocusedFieldType::kFillableUsernameField);
  EXPECT_CALL(password_reuse_detection_manager_client(), OnPasswordSelected)
      .Times(0);

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       FillsUsernameIfPasswordFillRequestedInNonPasswordField) {
  createAllPasswordsController(FocusedFieldType::kFillableUsernameField);
  EXPECT_CALL(driver(), FillIntoFocusedField(_, _)).Times(0);

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(true));
}

class AllPasswordsBottomSheetControllerAccountStoreTest
    : public AllPasswordsBottomSheetControllerTest {
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    SetUpValidHttpsPage();
    profile_store_ = CreateAndUseTestPasswordStore(profile());
    profile_store_->Init();
    account_store_ = CreateAndUseTestAccountPasswordStore(profile());
    account_store_->Init();
    createAllPasswordsController(FocusedFieldType::kFillablePasswordField);
  }
};

TEST_F(AllPasswordsBottomSheetControllerAccountStoreTest,
       PasswordsFromBothStores) {
  auto form1 = MakeSavedPassword(kExampleCom, kUsername1);
  auto form2 = MakeSavedPassword(kExampleCom, kUsername2);
  auto form3 = MakeSavedPassword(kExampleOrg, kUsername1);
  auto form4 = MakeSavedPassword(kExampleOrg, kUsername2);

  profile_store().AddLogin(password_manager::FromPasswordForm(form1));
  account_store().AddLogin(password_manager::FromPasswordForm(form2));
  account_store().AddLogin(password_manager::FromPasswordForm(form3));
  profile_store().AddLogin(password_manager::FromPasswordForm(form4));
  // Exceptions are not shown.
  profile_store().AddLogin(
      password_manager::FromPasswordForm(MakePasswordException(kExampleCom)));
  account_store().AddLogin(
      password_manager::FromPasswordForm(MakePasswordException(kExampleCom)));

  form2.in_store = password_manager::PasswordForm::Store::kAccountStore;
  form3.in_store = password_manager::PasswordForm::Store::kAccountStore;

  EXPECT_CALL(view(), Show(UnorderedElementsAre(Eq(form1), Eq(form2), Eq(form3),
                                                Eq(form4)),
                           FocusedFieldType::kFillablePasswordField));
  all_passwords_controller()->Show();

  // Show method uses the store which has async work.
  RunUntilIdle();
}

TEST_F(AllPasswordsBottomSheetControllerAccountStoreTest,
       PasswordsFromAccountStoreOnly) {
  auto form1 = MakeSavedPassword(kExampleCom, kUsername1);
  auto form2 = MakeSavedPassword(kExampleCom, kUsername2);

  account_store().AddLogin(password_manager::FromPasswordForm(form1));
  account_store().AddLogin(password_manager::FromPasswordForm(form2));
  // Exceptions are not shown.
  account_store().AddLogin(
      password_manager::FromPasswordForm(MakePasswordException(kExampleCom)));

  form1.in_store = password_manager::PasswordForm::Store::kAccountStore;
  form2.in_store = password_manager::PasswordForm::Store::kAccountStore;

  EXPECT_CALL(view(), Show(UnorderedElementsAre(Eq(form1), Eq(form2)),
                           FocusedFieldType::kFillablePasswordField));
  all_passwords_controller()->Show();

  // Show method uses the store which has async work.
  RunUntilIdle();
}

TEST_F(AllPasswordsBottomSheetControllerAccountStoreTest, BothStoresEmpty) {
  EXPECT_CALL(view(), Show(testing::IsEmpty(),
                           FocusedFieldType::kFillablePasswordField));
  all_passwords_controller()->Show();

  // Show method uses the store which has async work.
  RunUntilIdle();
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotShowWhenDriverIsNull) {
  base::RunLoop run_loop;
  auto local_driver = std::make_unique<MockPasswordManagerDriver>();
  createAllPasswordsController(FocusedFieldType::kFillablePasswordField,
                               local_driver->AsWeakPtr());
  local_driver.reset();

  EXPECT_CALL(view(), Show).Times(0);
  EXPECT_CALL(dismissal_callback(), Run())
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  all_passwords_controller()->Show();
  run_loop.Run();
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       DoesNotShowWhenCannotShowAutofillUi) {
  base::RunLoop run_loop;
  EXPECT_CALL(driver(), CanShowAutofillUi).WillRepeatedly(Return(false));
  EXPECT_CALL(view(), Show).Times(0);
  EXPECT_CALL(dismissal_callback(), Run())
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  all_passwords_controller()->Show();
  run_loop.Run();
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotShowWhenOriginChanged) {
  base::RunLoop run_loop;
  url::Origin new_origin = url::Origin::Create(GURL("https://different.com"));
  driver().SetLastCommittedOrigin(new_origin);

  EXPECT_CALL(view(), Show).Times(0);
  EXPECT_CALL(dismissal_callback(), Run())
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  all_passwords_controller()->Show();
  run_loop.Run();
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotFillWhenOriginChanged) {
  url::Origin new_origin = url::Origin::Create(GURL("https://different.com"));
  driver().SetLastCommittedOrigin(new_origin);

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       DoesNotFillWhenCannotShowAutofillUi) {
  createAllPasswordsController(FocusedFieldType::kFillableNonSearchField);
  EXPECT_CALL(driver(), CanShowAutofillUi).WillOnce(Return(false));

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       GetFrameOriginUrlReturnsOriginUrlWhenDriverIsNull) {
  url::Origin expected_origin =
      url::Origin::Create(GURL("https://example.com/login"));
  auto local_driver = std::make_unique<MockPasswordManagerDriver>();
  local_driver->SetLastCommittedOrigin(expected_origin);
  createAllPasswordsController(FocusedFieldType::kFillablePasswordField,
                               local_driver->AsWeakPtr());

  local_driver.reset();
  EXPECT_EQ(expected_origin.GetURL(),
            all_passwords_controller()->GetFrameOriginUrl());
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotShowWhenTabIsHidden) {
  base::RunLoop run_loop;
  web_contents()->WasHidden();

  EXPECT_CALL(view(), Show).Times(0);
  EXPECT_CALL(dismissal_callback(), Run())
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  all_passwords_controller()->Show();
  run_loop.Run();
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotFillWhenSiteNotSecure) {
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  entry->GetSSL().cert_status = net::CERT_STATUS_DATE_INVALID;

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotFillWhenFillingDisabled) {
  EXPECT_CALL(client(), IsFillingEnabled).WillOnce(Return(false));

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       DoesNotFillWhenFrameNotSupported) {
  EXPECT_CALL(driver(), IsRenderFrameHostSupported).WillOnce(Return(false));

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest, DoesNotFillWhenUrlInvalid) {
  EXPECT_CALL(driver(), HasValidURL(/*may_kill_renderer=*/false))
      .WillOnce(Return(false));

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       DoesNotFillWhenFrameOriginIsNotCryptographic) {
  // Main frame is SECURE HTTPS while the target frame has an http:// origin
  // (e.g., an insecure iframe).
  driver().SetLastCommittedOrigin(url::Origin::Create(GURL(kExampleOrg)));
  createAllPasswordsController(FocusedFieldType::kFillablePasswordField);

  EXPECT_CALL(driver(), FillIntoFocusedField).Times(0);
  EXPECT_CALL(dismissal_callback(), Run());

  all_passwords_controller()->OnCredentialSelected(
      kUsername1, kPassword, RequestsToFillPassword(false));
}

TEST_F(AllPasswordsBottomSheetControllerTest,
       DismissesWhenViewImplHasNoWindowAndroid) {
  ASSERT_TRUE(!all_passwords_controller()->GetNativeView() ||
              !all_passwords_controller()->GetNativeView()->GetWindowAndroid());
  auto view = std::make_unique<AllPasswordsBottomSheetViewImpl>(
      all_passwords_controller());

  EXPECT_CALL(dismissal_callback(), Run()).WillOnce([this, &view]() {
    view.reset();
    mock_view_ = nullptr;
    all_passwords_controller_.reset();
  });

  view->Show(/*credentials=*/{}, FocusedFieldType::kFillablePasswordField);
  EXPECT_EQ(view, nullptr);
  EXPECT_EQ(all_passwords_controller(), nullptr);
}
