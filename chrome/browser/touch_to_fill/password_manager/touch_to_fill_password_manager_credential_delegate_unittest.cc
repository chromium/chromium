// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_credential_delegate.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_bridge.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_controller_test_helper.h"
#include "chrome/browser/password_manager/android/password_manager_launcher_android.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_controller.h"
#include "chrome/browser/touch_to_fill/password_manager/touch_to_fill_password_manager_view.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "components/password_manager/content/browser/mock_keyboard_replacing_surface_visibility_controller.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/mock_password_credential_filler.h"
#include "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#include "components/password_manager/core/browser/origin_credential_store.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/webauthn/android/mock_webauthn_cred_man_delegate.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using base::test::RunOnceCallback;
using device_reauth::MockDeviceAuthenticator;
using password_manager::MockPasswordCredentialFiller;
using password_manager::PasskeyCredential;
using password_manager::SubmissionReadinessState;
using password_manager::UiCredential;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Return;
using ::testing::WithArg;
using webauthn::MockWebAuthnCredManDelegate;
using webauthn::WebAuthnCredManDelegate;
using Credential = TouchToFillPasswordManagerView::Credential;
using IsBackupCredential = UiCredential::IsBackupCredential;
using IsOriginSecure = TouchToFillPasswordManagerView::IsOriginSecure;

constexpr char kExampleCom[] = "https://example.com/";

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(void,
              StartSubmissionTrackingAfterTouchToFill,
              (const std::u16string& filled_username),
              (override));
  MOCK_METHOD(void,
              NavigateToManagePasswordsPage,
              (password_manager::ManagePasswordsReferrer),
              (override));
  MOCK_METHOD(password_manager::WebAuthnCredentialsDelegate*,
              GetWebAuthnCredentialsDelegateForDriver,
              (password_manager::PasswordManagerDriver*),
              (override));
  MOCK_METHOD(void,
              MarkSharedCredentialsAsNotified,
              (const url::Origin&),
              (override));
  MOCK_METHOD(std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker>,
              GetDeviceAuthAvailabilityChecker,
              (),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequired,
              (device_reauth::DeviceAuthAvailabilityChecker*),
              (override));
  MOCK_METHOD(bool,
              IsReauthBeforeFillingRequiredLegacy,
              (device_reauth::DeviceAuthenticator*),
              (override));
};

struct MockTouchToFillView : TouchToFillPasswordManagerView {
  MOCK_METHOD(bool,
              Show,
              (const GURL&,
               const std::u16string&,
               IsOriginSecure,
               base::span<const Credential>,
               int),
              (override));
  MOCK_METHOD(void, OnCredentialSelected, (const UiCredential&));
  MOCK_METHOD(void, OnDismiss, ());
};

struct MakeUiCredentialParams {
  std::string_view username;
  std::string_view password;
  std::string_view origin = kExampleCom;
  password_manager_util::GetLoginMatchType match_type =
      password_manager_util::GetLoginMatchType::kExact;
  base::TimeDelta time_since_last_use;
  IsBackupCredential backup = IsBackupCredential(false);
};

UiCredential MakeUiCredential(MakeUiCredentialParams params) {
  return UiCredential(
      base::UTF8ToUTF16(params.username),
      password_manager::PasswordString(base::UTF8ToUTF16(params.password)),
      url::Origin::Create(GURL(params.origin)), std::string(params.origin),
      params.match_type, base::Time::Now() - params.time_since_last_use,
      params.backup);
}

}  // namespace
// The anonymous namespace needs to end here because of `friend`ships between
// the tests and the production code.

class TouchToFillControllerAutofillTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  using UkmBuilder = ukm::builders::TouchToFill_Shown;

  TouchToFillControllerAutofillTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    // By default, disable biometric authentication.
    ON_CALL(client(), IsReauthBeforeFillingRequired)
        .WillByDefault(Return(false));
    ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
        .WillByDefault(Return(false));
  }

  std::unique_ptr<MockPasswordCredentialFiller> CreateMockFiller() {
    std::unique_ptr<MockPasswordCredentialFiller> filler =
        std::make_unique<MockPasswordCredentialFiller>();
    // the Mock filler will be passed to
    // TouchToFillPasswordManagerCredentialDelegate. cache the raw pointer here
    // to interact with the mock after passing.
    weak_filler_ = filler.get();
    ON_CALL(*filler, GetFrameUrl()).WillByDefault(Return(GURL(kExampleCom)));
    ON_CALL(*filler, GetFrameOrigin())
        .WillByDefault(Return(url::Origin::Create(GURL(kExampleCom))));
    return filler;
  }

  bool Show(base::span<const Credential> credentials,
            std::unique_ptr<TouchToFillPasswordManagerCredentialDelegate>
                touch_to_fill_delegate,
            WebAuthnCredManDelegate* cred_man_delegate) {
    std::vector<Credential> credentials_copy(credentials.begin(),
                                             credentials.end());
    touch_to_fill_controller_->InitData(std::move(credentials_copy),
                                        /*frame_driver=*/nullptr);
    return touch_to_fill_controller_->Show(std::move(touch_to_fill_delegate),
                                           cred_man_delegate);
  }

  MockPasswordManagerClient& client() { return client_; }

  MockTouchToFillView& view() { return *mock_view_; }

  MockPasswordCredentialFiller* last_mock_filler() {
    EXPECT_NE(weak_filler_, nullptr) << "Call CreateMockFiller first!";
    return weak_filler_;
  }

  MockDeviceAuthenticator* authenticator() { return authenticator_; }

  ukm::TestAutoSetUkmRecorder& test_recorder() { return test_recorder_; }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  TouchToFillPasswordManagerController& touch_to_fill_controller() {
    return *touch_to_fill_controller_;
  }

  void ResetController() {
    mock_view_ = nullptr;
    authenticator_ = nullptr;
    weak_filler_ = nullptr;
    grouped_credential_sheet_helper_.reset();
    touch_to_fill_controller_.reset();
  }

  std::unique_ptr<TouchToFillPasswordManagerCredentialDelegate>
  MakeTouchToFillPasswordManagerDelegate(
      SubmissionReadinessState submission_readiness,
      std::unique_ptr<MockPasswordCredentialFiller> filler,
      const password_manager::PasswordForm* form_to_fill,
      autofill::FieldRendererId focused_field_renderer_id,
      TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption
          should_show_hybrid_option) {
    ON_CALL(*filler, GetSubmissionReadinessState())
        .WillByDefault(Return(submission_readiness));
    auto authenticator = std::make_unique<MockDeviceAuthenticator>();
    authenticator_ = authenticator.get();

    return std::make_unique<TouchToFillPasswordManagerCredentialDelegate>(
        base::PassKey<TouchToFillControllerAutofillTest>(), &client_,
        web_contents(), std::move(authenticator),
        webauthn_credentials_delegate_.AsWeakPtr(), std::move(filler),
        form_to_fill, focused_field_renderer_id, should_show_hybrid_option);
  }

  password_manager::MockWebAuthnCredentialsDelegate&
  webauthn_credentials_delegate() {
    return webauthn_credentials_delegate_;
  }

  password_manager::MockKeyboardReplacingSurfaceVisibilityController&
  visibility_controller() {
    return *visibility_controller_;
  }

  const password_manager::PasswordForm* form_to_fill() {
    return &form_to_fill_;
  }

  AcknowledgeGroupedCredentialSheetControllerTestHelper&
  acknowledge_grouped_credential_sheet_helper() {
    return *grouped_credential_sheet_helper_;
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_android_.get()->get()->AddChild(web_contents()->GetNativeView());
    auto mock_view = std::make_unique<MockTouchToFillView>();
    mock_view_ = mock_view.get();
    visibility_controller_ = std::make_unique<
        password_manager::MockKeyboardReplacingSurfaceVisibilityController>();
    grouped_credential_sheet_helper_.emplace();
    touch_to_fill_controller_ =
        std::make_unique<TouchToFillPasswordManagerController>(
            profile(), visibility_controller_->AsWeakPtr(),
            grouped_credential_sheet_helper_->CreateController());
    touch_to_fill_controller().set_view(std::move(mock_view));
    form_to_fill_.password_element_renderer_id = autofill::FieldRendererId(1);
    form_to_fill_.username_element_renderer_id = autofill::FieldRendererId(2);
  }

 private:
  raw_ptr<MockTouchToFillView> mock_view_ = nullptr;
  raw_ptr<MockDeviceAuthenticator> authenticator_;
  MockPasswordManagerClient client_;
  password_manager::MockWebAuthnCredentialsDelegate
      webauthn_credentials_delegate_;
  base::HistogramTester histogram_tester_;
  ukm::TestAutoSetUkmRecorder test_recorder_;
  std::unique_ptr<
      password_manager::MockKeyboardReplacingSurfaceVisibilityController>
      visibility_controller_;
  std::unique_ptr<TouchToFillPasswordManagerController>
      touch_to_fill_controller_;
  base::test::ScopedFeatureList scoped_feature_list_{
      password_manager::features::kBiometricTouchToFill};
  raw_ptr<MockPasswordCredentialFiller> weak_filler_;
  password_manager::PasswordForm form_to_fill_;
  std::optional<AcknowledgeGroupedCredentialSheetControllerTestHelper>
      grouped_credential_sheet_helper_;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting>
      window_android_ = ui::WindowAndroid::CreateForTesting();
};

TEST_F(TouchToFillControllerAutofillTest, Show_Fill_And_Submit) {
  auto filler_to_pass = CreateMockFiller();
  auto credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(true));

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kTriggerSubmission));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kTwoFields, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u"alice"),
                                      std::u16string(u"p4ssw0rd"), _))
      .WillOnce(RunOnceCallback<2>(/*trigger_submission=*/true));

  EXPECT_CALL(client(), StartSubmissionTrackingAfterTouchToFill(Eq(u"alice")));

  touch_to_fill_controller().OnCredentialSelected(credential);
}

TEST_F(TouchToFillControllerAutofillTest, Show_Fill_And_Dont_Submit) {
  auto filler_to_pass = CreateMockFiller();
  auto credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(false));

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u"alice"),
                                      std::u16string(u"p4ssw0rd"), _))
      .WillOnce(RunOnceCallback<2>(/*trigger_submission=*/false));

  EXPECT_CALL(client(), StartSubmissionTrackingAfterTouchToFill(_)).Times(0);

  touch_to_fill_controller().OnCredentialSelected(credential);
}

TEST_F(TouchToFillControllerAutofillTest, Dont_Submit_With_Empty_Username) {
  auto credential1 = MakeUiCredential({.username = "", .password = "p4ssw0rd"});
  Credential credentials[] = {
      credential1,
      MakeUiCredential({.username = "username", .password = "p4ssw0rd"})};
  auto filler_to_pass = CreateMockFiller();
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(true));

  // As we don't know which credential will be selected, don't disable
  // submission for now.
  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kTriggerSubmission));
  EXPECT_CALL(*last_mock_filler(), UpdateTriggerSubmission(true));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kTwoFields, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(false));
  // The user picks the credential with an empty username, submission should not
  // be triggered.
  EXPECT_CALL(*last_mock_filler(), UpdateTriggerSubmission(false));
  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u""),
                                      std::u16string(u"p4ssw0rd"), _))
      .WillOnce(RunOnceCallback<2>(/*trigger_submission=*/false));
  EXPECT_CALL(client(), StartSubmissionTrackingAfterTouchToFill(_)).Times(0);

  touch_to_fill_controller().OnCredentialSelected(credential1);
}

TEST_F(TouchToFillControllerAutofillTest,
       Single_Credential_With_Empty_Username) {
  auto filler_to_pass = CreateMockFiller();
  auto credential = MakeUiCredential({.username = "", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(false));

  // Only one credential with empty username - submission is impossible.
  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  EXPECT_CALL(*last_mock_filler(), UpdateTriggerSubmission(false));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kTwoFields, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u""),
                                      std::u16string(u"p4ssw0rd"), _))
      .WillOnce(RunOnceCallback<2>(/*trigger_submission=*/false));
  EXPECT_CALL(*last_mock_filler(), UpdateTriggerSubmission(false));
  EXPECT_CALL(client(), StartSubmissionTrackingAfterTouchToFill(_)).Times(0);

  touch_to_fill_controller().OnCredentialSelected(credential);
}

class TouchToFillControllerAutofillReauthTest
    : public base::test::WithFeatureOverride,
      public TouchToFillControllerAutofillTest {
 public:
  TouchToFillControllerAutofillReauthTest()
      : base::test::WithFeatureOverride(
            password_manager::features::kDeviceReauthRefactor) {}

  bool is_refactor_enabled() const { return IsParamFeatureEnabled(); }
};

TEST_P(TouchToFillControllerAutofillReauthTest,
       Show_And_Fill_No_Auth_Available) {
  auto credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  // Test that we correctly log the absence of an Android credential.
  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u"alice"),
                                      std::u16string(u"p4ssw0rd"), _));
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(false));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(false));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator(), AuthenticateWithMessage).Times(0);

  touch_to_fill_controller().OnCredentialSelected(credential);

  auto entries = test_recorder().GetEntriesByName(UkmBuilder::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_recorder().ExpectEntryMetric(
      entries[0], UkmBuilder::kUserActionName,
      static_cast<int64_t>(TouchToFillPasswordManagerCredentialDelegate::
                               UserAction::kSelectedCredential));
}

TEST_P(TouchToFillControllerAutofillReauthTest,
       Show_And_Fill_Auth_Available_Success) {
  auto filler_to_pass = CreateMockFiller();
  auto credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(true));

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kTriggerSubmission));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kTwoFields, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(true));
  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u"alice"),
                                      std::u16string(u"p4ssw0rd"), _))
      .WillOnce(RunOnceCallback<2>(/*trigger_submission=*/true));

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator(), AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(true));
  EXPECT_CALL(client(), StartSubmissionTrackingAfterTouchToFill(Eq(u"alice")));

  touch_to_fill_controller().OnCredentialSelected(credential);
}

TEST_P(TouchToFillControllerAutofillReauthTest,
       Show_And_Fill_Auth_Available_Failure) {
  auto credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword(_, _, _)).Times(0);

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(*authenticator(), AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(false));
  touch_to_fill_controller().OnCredentialSelected(credential);

  histogram_tester().ExpectUniqueSample(
      "PasswordManager.TouchToFill.Outcome",
      TouchToFillPasswordManagerCredentialDelegate::TouchToFillOutcome::
          kReauthenticationFailed,
      1);
}

// Verifies that destroying the controller while reauthentication is in progress
// cancels authentication and ignores the authentication callback when
// `Cancel()` invokes it synchronously.
TEST_P(TouchToFillControllerAutofillReauthTest, DestroyedWhileAuthRunning) {
  std::unique_ptr<MockPasswordCredentialFiller> filler = CreateMockFiller();
  EXPECT_CALL(*filler, FillUsernameAndPassword).Times(0);

  UiCredential credential =
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"});
  Credential credentials[] = {credential};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, std::move(filler),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));
  EXPECT_CALL(client(), IsReauthBeforeFillingRequired)
      .Times(is_refactor_enabled() ? 1 : 0);
  EXPECT_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .Times(is_refactor_enabled() ? 0 : 1);
  EXPECT_CALL(client(), MarkSharedCredentialsAsNotified).Times(0);

  device_reauth::DeviceAuthenticator::AuthenticateCallback auth_callback;
  EXPECT_CALL(*authenticator(), AuthenticateWithMessage)
      .WillOnce(MoveArg<1>(&auth_callback));

  touch_to_fill_controller().OnCredentialSelected(credential);
  ASSERT_TRUE(auth_callback);

  testing::Mock::VerifyAndClearExpectations(authenticator());
  EXPECT_CALL(*authenticator(), Cancel()).WillOnce([&auth_callback]() {
    EXPECT_TRUE(auth_callback.IsCancelled());
    std::move(auth_callback).Run(/*success=*/false);
  });

  ResetController();
  histogram_tester().ExpectTotalCount("PasswordManager.TouchToFill.Outcome", 0);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    TouchToFillControllerAutofillReauthTest);

TEST_F(TouchToFillControllerAutofillTest, Show_Empty) {
  EXPECT_CALL(view(), Show).Times(0);
  Show({},
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
}

TEST_F(TouchToFillControllerAutofillTest, Show_Insecure_Origin) {
  auto filler_to_pass = CreateMockFiller();
  EXPECT_CALL(*last_mock_filler(), GetFrameUrl())
      .WillOnce(Return(GURL("http://example.com")));
  EXPECT_CALL(*last_mock_filler(), GetFrameOrigin())
      .WillOnce(Return(url::Origin::Create(GURL("http://example.com"))));

  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show(Eq(GURL("http://example.com")), Eq(u"example.com"),
                           IsOriginSecure(false), ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
}

TEST_F(TouchToFillControllerAutofillTest, Show_Names_Origin_Of_About_Blank) {
  auto filler_to_pass = CreateMockFiller();
  // The URL stays about:blank when a document of example.com writes into the
  // frame.
  const GURL url("about:blank#<b>login.example.org</b>");
  EXPECT_CALL(*last_mock_filler(), GetFrameUrl()).WillOnce(Return(url));

  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show(Eq(url), Eq(u"example.com"), IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
}

TEST_F(TouchToFillControllerAutofillTest, Show_Nothing_For_Opaque_Origin) {
  auto filler_to_pass = CreateMockFiller();
  EXPECT_CALL(*last_mock_filler(), GetFrameOrigin())
      .WillRepeatedly(Return(url::Origin()));

  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show).Times(0);
  EXPECT_CALL(visibility_controller(), SetShown());
  EXPECT_FALSE(Show(
      credentials,
      MakeTouchToFillPasswordManagerDelegate(
          SubmissionReadinessState::kNoInformation, std::move(filler_to_pass),
          form_to_fill(), form_to_fill()->password_element_renderer_id,
          TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
              false)),
      /*cred_man_delegate=*/nullptr));
}

TEST_F(TouchToFillControllerAutofillTest, Show_And_Fill_Android_Credential) {
  // Test multiple credentials with one of them being an Android credential.
  auto credential2 = MakeUiCredential({
      .username = "bob",
      .password = "s3cr3t",
      .origin = "",
      .match_type = password_manager_util::GetLoginMatchType::kAffiliated,
      .time_since_last_use = base::Minutes(3),
  });
  Credential credentials[] = {
      MakeUiCredential({
          .username = "alice",
          .password = "p4ssw0rd",
          .time_since_last_use = base::Minutes(2),
      }),
      credential2,
  };

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  // Test that we correctly log the presence of an Android credential.
  EXPECT_CALL(*last_mock_filler(),
              FillUsernameAndPassword(std::u16string(u"bob"),
                                      std::u16string(u"s3cr3t"), _));
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(false));
  touch_to_fill_controller().OnCredentialSelected(credential2);

  auto entries = test_recorder().GetEntriesByName(UkmBuilder::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_recorder().ExpectEntryMetric(
      entries[0], UkmBuilder::kUserActionName,
      static_cast<int64_t>(TouchToFillPasswordManagerCredentialDelegate::
                               UserAction::kSelectedCredential));
}

// Verify that the credentials are ordered by their PSL match bit and last
// time used before being passed to the view.
TEST_F(TouchToFillControllerAutofillTest, Show_Orders_Credentials) {
  auto alice = MakeUiCredential({
      .username = "alice",
      .password = "p4ssw0rd",
      .time_since_last_use = base::Minutes(3),
  });
  auto charlie_backup =
      MakeUiCredential({.username = "charlie",
                        .password = "backup",
                        .time_since_last_use = base::Minutes(2),
                        .backup = IsBackupCredential(true)});
  auto bob = MakeUiCredential({
      .username = "bob",
      .password = "s3cr3t",
      .match_type = password_manager_util::GetLoginMatchType::kPSL,
      .time_since_last_use = base::Minutes(1),
  });
  auto charlie = MakeUiCredential({
      .username = "charlie",
      .password = "very_s3cr3t",
      .time_since_last_use = base::Minutes(2),
  });
  auto bob_backup = MakeUiCredential(
      {.username = "bob",
       .password = "recovery",
       .match_type = password_manager_util::GetLoginMatchType::kPSL,
       .time_since_last_use = base::Minutes(1),
       .backup = IsBackupCredential(true)});
  auto david = MakeUiCredential({
      .username = "david",
      .password = "even_more_s3cr3t",
      .match_type = password_manager_util::GetLoginMatchType::kPSL,
      .time_since_last_use = base::Minutes(4),
  });
  PasskeyCredential ernesto(PasskeyCredential::Source::kAndroidPhone,
                            PasskeyCredential::RpId("example.com"),
                            PasskeyCredential::CredentialId({1, 2, 3, 4}),
                            PasskeyCredential::UserId({5, 6, 7, 8}),
                            PasskeyCredential::Username("ernesto"));

  Credential credentials[] = {alice,      charlie_backup, bob,    charlie,
                              bob_backup, david,          ernesto};
  EXPECT_CALL(view(),
              Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                   testing::ElementsAre(ernesto, charlie, charlie_backup, alice,
                                        bob, bob_backup, david),
                   TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->username_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
}

TEST_F(TouchToFillControllerAutofillTest, Dismiss) {
  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(client(), MarkSharedCredentialsAsNotified(
                            url::Origin::Create(GURL(kExampleCom))));
  touch_to_fill_controller().OnDismiss();

  auto entries = test_recorder().GetEntriesByName(UkmBuilder::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_recorder().ExpectEntryMetric(
      entries[0], UkmBuilder::kUserActionName,
      static_cast<int64_t>(TouchToFillPasswordManagerCredentialDelegate::
                               UserAction::kDismissed));
  histogram_tester().ExpectUniqueSample(
      "PasswordManager.TouchToFill.Outcome",
      TouchToFillPasswordManagerCredentialDelegate::TouchToFillOutcome::
          kSheetDismissed,
      1);
}

TEST_F(TouchToFillControllerAutofillTest, ManagePasswordsSelected) {
  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(client(), MarkSharedCredentialsAsNotified(
                            url::Origin::Create(GURL(kExampleCom))));
  EXPECT_CALL(client(),
              NavigateToManagePasswordsPage(
                  password_manager::ManagePasswordsReferrer::kTouchToFill));

  touch_to_fill_controller().OnManagePasswordsSelected(
      /*passkeys_shown=*/false);

  histogram_tester().ExpectUniqueSample(
      "PasswordManager.TouchToFill.Outcome",
      TouchToFillPasswordManagerCredentialDelegate::TouchToFillOutcome::
          kManagePasswordsSelected,
      1);

  auto entries = test_recorder().GetEntriesByName(UkmBuilder::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_recorder().ExpectEntryMetric(
      entries[0], UkmBuilder::kUserActionName,
      static_cast<int64_t>(TouchToFillPasswordManagerCredentialDelegate::
                               UserAction::kSelectedManagePasswords));
}

TEST_F(TouchToFillControllerAutofillTest, ShowWebAuthnCredential) {
  PasskeyCredential credential(
      PasskeyCredential::Source::kAndroidPhone,
      PasskeyCredential::RpId("example.com"),
      PasskeyCredential::CredentialId({1, 2, 3, 4}),
      PasskeyCredential::UserId({5, 6, 7, 8}),
      PasskeyCredential::Username("alice@example.com"));
  std::vector<Credential> credentials({credential});

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           TouchToFillPasswordManagerView::kNone));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(webauthn_credentials_delegate(),
              SelectPasskey(base::Base64Encode(credential.credential_id()), _));
  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword(_, _, _)).Times(0);
  touch_to_fill_controller().OnPasskeyCredentialSelected(credential);
  histogram_tester().ExpectUniqueSample(
      "PasswordManager.TouchToFill.Outcome",
      TouchToFillPasswordManagerCredentialDelegate::TouchToFillOutcome::
          kPasskeyCredentialSelected,
      1);
}

TEST_F(TouchToFillControllerAutofillTest, ShowAndSelectHybrid) {
  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(),
              Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                   ElementsAreArray(credentials),
                   TouchToFillPasswordManagerView::kShouldShowHybridOption));
  Show(
      credentials,
      MakeTouchToFillPasswordManagerDelegate(
          SubmissionReadinessState::kNoInformation, CreateMockFiller(),
          form_to_fill(), form_to_fill()->password_element_renderer_id,
          TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(true)),
      /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(webauthn_credentials_delegate(), LaunchSecurityKeyOrHybridFlow());
  touch_to_fill_controller().OnHybridSignInSelected();
  histogram_tester().ExpectUniqueSample(
      "PasswordManager.TouchToFill.Outcome",
      TouchToFillPasswordManagerCredentialDelegate::TouchToFillOutcome::
          kHybridSignInSelected,
      1);
}

TEST_F(TouchToFillControllerAutofillTest, ShowCredManEntryIfThereArePasskeys) {
  const Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};
  MockWebAuthnCredManDelegate cred_man_delegate;
  EXPECT_CALL(cred_man_delegate, HasPasskeys())
      .Times(2)
      .WillRepeatedly(Return(WebAuthnCredManDelegate::State::kHasPasskeys));
  EXPECT_CALL(cred_man_delegate, SetRequestCompletionCallback(_));
  EXPECT_CALL(view(),
              Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                   ElementsAreArray(credentials),
                   TouchToFillPasswordManagerView::kShouldShowCredManEntry));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       &cred_man_delegate);
}

TEST_F(TouchToFillControllerAutofillTest,
       ShowCredManImmediatelyIfNoGpmPasskeys) {
  MockWebAuthnCredManDelegate cred_man_delegate;
  ON_CALL(cred_man_delegate, HasPasskeys())
      .WillByDefault(Return(WebAuthnCredManDelegate::State::kHasPasskeys));
  EXPECT_CALL(
      cred_man_delegate,
      TriggerCredManUi(WebAuthnCredManDelegate::RequestPasswords(false)));
  EXPECT_CALL(view(), Show(_, _, _, _, _)).Times(0);
  Show({},
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       &cred_man_delegate);
}

TEST_F(TouchToFillControllerAutofillTest, NoCredManEntryIfNoPasskeys) {
  const Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};
  MockWebAuthnCredManDelegate cred_man_delegate;
  EXPECT_CALL(cred_man_delegate, HasPasskeys()).Times(2);
  EXPECT_CALL(cred_man_delegate, SetRequestCompletionCallback(_)).Times(0);
  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials), 0));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       &cred_man_delegate);
}

TEST_F(TouchToFillControllerAutofillTest,
       ShouldNotShowTouchToFillForNewPasswordField) {
  const Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};
  MockWebAuthnCredManDelegate cred_man_delegate;
  password_manager::PasswordForm change_password_form(*form_to_fill());
  change_password_form.new_password_element_renderer_id =
      autofill::FieldRendererId(3);
  bool is_shown =
      Show(credentials,
           MakeTouchToFillPasswordManagerDelegate(
               SubmissionReadinessState::kNoInformation, CreateMockFiller(),
               &change_password_form,
               change_password_form.new_password_element_renderer_id,
               TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
                   false)),
           &cred_man_delegate);
  EXPECT_FALSE(is_shown);
}

TEST_F(TouchToFillControllerAutofillTest,
       TriggersAcknowledgeDialogBeforeFillingGroupedCredential) {
  base::HistogramTester uma_recorder;
  // Test multiple credentials with one of them being an Android credential.
  std::string display_name = "Example android app";
  auto credential = UiCredential(
      /*username=*/u"bob", password_manager::PasswordString(u"s3cr3t"),
      url::Origin::Create(GURL("")), display_name,
      password_manager_util::GetLoginMatchType::kGrouped,
      base::Time::Now() - base::Minutes(3), IsBackupCredential(false));
  Credential credentials[] = {credential};

  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));

  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword).Times(0);
  EXPECT_CALL(*(acknowledge_grouped_credential_sheet_helper().jni_bridge()),
              Show(_, display_name));
  touch_to_fill_controller().OnCredentialSelected(credential);

  // Authentication and then `FillUsernameAndPassword` should be called if
  // acknowledge grouped credential sheet is accepted.
  EXPECT_CALL(*authenticator(), AuthenticateWithMessage)
      .WillOnce(RunOnceCallback<1>(true));
  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword);
  acknowledge_grouped_credential_sheet_helper().DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kAccept);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.FillSuggestionsGroupedMatchAccepted", /*sample=*/true,
      /*expected_bucket_count=*/1);
}

TEST_F(TouchToFillControllerAutofillTest,
       TriggersShowIfUserGoesBackFromAcknowledgeGroupedCredentialSheet) {
  base::HistogramTester uma_recorder;
  auto credential = MakeUiCredential(
      {.username = "alice",
       .password = "p4ssw0rd",
       .origin = kExampleCom,
       .match_type = password_manager_util::GetLoginMatchType::kGrouped});
  Credential credentials[] = {credential};
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kNoInformation, CreateMockFiller(),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);
  ON_CALL(client(), IsReauthBeforeFillingRequired).WillByDefault(Return(true));
  ON_CALL(client(), IsReauthBeforeFillingRequiredLegacy)
      .WillByDefault(Return(true));

  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword).Times(0);
  EXPECT_CALL(*(acknowledge_grouped_credential_sheet_helper().jni_bridge()),
              Show);
  touch_to_fill_controller().OnCredentialSelected(credential);

  auto recreated_view = std::make_unique<MockTouchToFillView>();
  MockTouchToFillView* recreated_view_ptr = recreated_view.get();
  touch_to_fill_controller().set_view(std::move(recreated_view));
  // Should re-trigger TTF if `kBack`.
  EXPECT_CALL(*recreated_view_ptr, Show);
  acknowledge_grouped_credential_sheet_helper().DismissSheet(
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kBack);
  uma_recorder.ExpectUniqueSample(
      "PasswordManager.FillSuggestionsGroupedMatchAccepted", /*sample=*/false,
      /*expected_bucket_count=*/1);
}

TEST_F(TouchToFillControllerAutofillTest, LogBackupPasswordSelected) {
  auto filler_to_pass = CreateMockFiller();
  auto credential = MakeUiCredential({.username = "alice",
                                      .password = "p4ssw0rd",
                                      .backup = IsBackupCredential(true)});
  Credential credentials[] = {credential};
  ON_CALL(*last_mock_filler(), ShouldTriggerSubmission())
      .WillByDefault(Return(true));

  EXPECT_CALL(view(), Show);
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           SubmissionReadinessState::kTwoFields, std::move(filler_to_pass),
           form_to_fill(), form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  EXPECT_CALL(*last_mock_filler(), FillUsernameAndPassword);

  base::HistogramTester histogram_tester;
  touch_to_fill_controller().OnCredentialSelected(credential);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordDropdownItemSelected",
      password_manager::metrics_util::PasswordDropdownSelectedOption::
          kBackupPassword,
      1);
}

class TouchToFillControllerAutofillTestWithSubmissionReadinessVariationTest
    : public TouchToFillControllerAutofillTest,
      public testing::WithParamInterface<SubmissionReadinessState> {};

TEST_P(TouchToFillControllerAutofillTestWithSubmissionReadinessVariationTest,
       SubmissionReadinessMetrics) {
  SubmissionReadinessState submission_readiness = GetParam();
  base::HistogramTester uma_recorder;

  Credential credentials[] = {
      MakeUiCredential({.username = "alice", .password = "p4ssw0rd"})};

  EXPECT_CALL(view(), Show(Eq(GURL(kExampleCom)), _, IsOriginSecure(true),
                           ElementsAreArray(credentials),
                           /*flags=*/_));
  Show(credentials,
       MakeTouchToFillPasswordManagerDelegate(
           submission_readiness, CreateMockFiller(), form_to_fill(),
           form_to_fill()->password_element_renderer_id,
           TouchToFillPasswordManagerCredentialDelegate::ShowHybridOption(
               false)),
       /*cred_man_delegate=*/nullptr);

  touch_to_fill_controller().OnDismiss();

  uma_recorder.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SubmissionReadiness", submission_readiness,
      1);

  auto entries = test_recorder().GetEntriesByName(
      ukm::builders::TouchToFill_SubmissionReadiness::kEntryName);
  ASSERT_EQ(1u, entries.size());
  test_recorder().ExpectEntryMetric(
      entries[0],
      ukm::builders::TouchToFill_SubmissionReadiness::kSubmissionReadinessName,
      static_cast<int64_t>(submission_readiness));
}

INSTANTIATE_TEST_SUITE_P(
    SubmissionReadinessVariation,
    TouchToFillControllerAutofillTestWithSubmissionReadinessVariationTest,
    testing::Values(SubmissionReadinessState::kNoInformation,
                    SubmissionReadinessState::kError,
                    SubmissionReadinessState::kNoUsernameField,
                    SubmissionReadinessState::kFieldBetweenUsernameAndPassword,
                    SubmissionReadinessState::kFieldAfterPasswordField,
                    SubmissionReadinessState::kEmptyFields,
                    SubmissionReadinessState::kMoreThanTwoFields,
                    SubmissionReadinessState::kTwoFields,
                    SubmissionReadinessState::kNoPasswordField));
