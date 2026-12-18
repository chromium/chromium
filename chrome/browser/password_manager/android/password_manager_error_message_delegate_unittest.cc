// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_manager_error_message_delegate.h"

#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/android/android_theme_resources.h"
#include "chrome/browser/android/resource_mapper.h"
#include "chrome/browser/password_manager/android/mock_password_manager_error_message_helper_bridge.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/messages/android/mock_message_dispatcher_bridge.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync/base/features.h"
#include "components/sync/service/sync_service_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

using ::testing::Return;

constexpr char kErrorMessageDismissalReasonHistogramName[] =
    "PasswordManager.ErrorMessageDismissalReason.";
constexpr char kErrorMessageDisplayReasonHistogramName[] =
    "PasswordManager.ErrorMessageDisplayReason";

}  // namespace

class PasswordManagerErrorMessageDelegateTest
    : public ChromeRenderViewHostTestHarness {
 public:
  PasswordManagerErrorMessageDelegateTest();

 protected:
  void SetUp() override;
  void TearDown() override;

  void DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType flow_type,
      password_manager::PasswordStoreBackendErrorType error_type);

  void ExpectDismissed(messages::DismissReason dismiss_reason);

  void DismissMessageAndExpectDismissed(messages::DismissReason dismiss_reason);

  MockPasswordManagerErrorMessageHelperBridge* helper_bridge() {
    return helper_bridge_;
  }

  TestingPrefServiceSimple* pref_service() { return &test_pref_service_; }

  PasswordManagerErrorMessageDelegate* delegate() { return delegate_.get(); }

  messages::MockMessageDispatcherBridge* message_dispatcher_bridge() {
    return &message_dispatcher_bridge_;
  }

  base::MockOnceClosure* mock_dismissal_callback() {
    return &mock_dismissal_callback_;
  }

  messages::MessageWrapper* GetMessageWrapper();

  base::test::ScopedFeatureList scoped_feature_list_;

 private:
  TestingPrefServiceSimple test_pref_service_;
  std::unique_ptr<PasswordManagerErrorMessageDelegate> delegate_;
  base::MockOnceClosure mock_dismissal_callback_;
  // The `helper_bridge_` is owned by the `delegate_`.
  raw_ptr<MockPasswordManagerErrorMessageHelperBridge> helper_bridge_;
  messages::MockMessageDispatcherBridge message_dispatcher_bridge_;
};

PasswordManagerErrorMessageDelegateTest::
    PasswordManagerErrorMessageDelegateTest() {
  auto mock_helper_bridge =
      std::make_unique<MockPasswordManagerErrorMessageHelperBridge>();
  helper_bridge_ = mock_helper_bridge.get();
  delegate_ = std::make_unique<PasswordManagerErrorMessageDelegate>(
      std::move(mock_helper_bridge));
}

void PasswordManagerErrorMessageDelegateTest::SetUp() {
  ChromeRenderViewHostTestHarness::SetUp();
  messages::MessageDispatcherBridge::SetInstanceForTesting(
      &message_dispatcher_bridge_);
  test_pref_service_.registry()->RegisterTimePref(
      password_manager::prefs::kUPMErrorUIShownTimestamp, base::Time());
}

void PasswordManagerErrorMessageDelegateTest::TearDown() {
  messages::MessageDispatcherBridge::SetInstanceForTesting(nullptr);
  ChromeRenderViewHostTestHarness::TearDown();
}

void PasswordManagerErrorMessageDelegateTest::DisplayMessageAndExpectEnqueued(
    password_manager::ErrorMessageFlowType flow_type,
    password_manager::PasswordStoreBackendErrorType error_type) {
  EXPECT_CALL(*helper_bridge_, ShouldShowSignInErrorUI(web_contents()))
      .WillOnce(Return(true));
  EXPECT_CALL(message_dispatcher_bridge_, EnqueueMessage);
  delegate_->MaybeDisplayErrorMessage(web_contents(), pref_service(), flow_type,
                                      error_type,
                                      mock_dismissal_callback_.Get());
}

void PasswordManagerErrorMessageDelegateTest::DismissMessageAndExpectDismissed(
    messages::DismissReason dismiss_reason) {
  EXPECT_CALL(mock_dismissal_callback_, Run);
  // In production code this method is called as a result of a java action.
  // Since that is not possible in a unit test, the method is invoked directly.
  GetMessageWrapper()->HandleDismissCallback(jni_zero::AttachCurrentThread(),
                                             static_cast<int>(dismiss_reason));
  EXPECT_EQ(nullptr, GetMessageWrapper());
}

messages::MessageWrapper*
PasswordManagerErrorMessageDelegateTest::GetMessageWrapper() {
  return delegate_->message_.get();
}

// Tests that message properties (title, description, icon, button text) are
// set correctly for "sign in to save password" message.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       MessagePropertyValuesSignInToSavePassword) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable);

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_VERIFY_IT_IS_YOU),
            GetMessageWrapper()->GetTitle());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PASSWORD_ERROR_DESCRIPTION_SIGN_UP),
            GetMessageWrapper()->GetDescription());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PASSWORD_ERROR_VERIFY_BUTTON_TITLE),
            GetMessageWrapper()->GetPrimaryButtonText());

  DismissMessageAndExpectDismissed(messages::DismissReason::UNKNOWN);

  histogram_tester.ExpectUniqueSample(
      kErrorMessageDisplayReasonHistogramName,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable, 1);
}

// Tests that message properties (title, description, icon, button text) are
// set correctly for "sign in to use password" message.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       MessagePropertyValuesSignInToUsePassword) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kFillFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorUnresolvable);

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_VERIFY_IT_IS_YOU),
            GetMessageWrapper()->GetTitle());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PASSWORD_ERROR_DESCRIPTION_SIGN_IN),
            GetMessageWrapper()->GetDescription());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PASSWORD_ERROR_VERIFY_BUTTON_TITLE),
            GetMessageWrapper()->GetPrimaryButtonText());

  DismissMessageAndExpectDismissed(messages::DismissReason::UNKNOWN);

  histogram_tester.ExpectUniqueSample(
      kErrorMessageDisplayReasonHistogramName,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorUnresolvable,
      1);
}

// Tests that the sign in flow starts when the user clicks the "Sign in" button
// and that the metrics are recorded correctly.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       SignInOnActionClickToSavePasswords) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*helper_bridge(),
              StartUpdateAccountCredentialsFlow(web_contents()));
  // Trigger the click action on the "Sign in" button and dismiss the message.
  GetMessageWrapper()->HandleActionClick(jni_zero::AttachCurrentThread());
  // The message needs to be dismissed manually in tests. In production code
  // this happens automatically, but on the java side.
  DismissMessageAndExpectDismissed(messages::DismissReason::PRIMARY_ACTION);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kErrorMessageDismissalReasonHistogramName, "AuthErrorResolvable"}),
      messages::DismissReason::PRIMARY_ACTION, 1);
}

// Tests that the sign in flow starts when the user clicks the "Sign in" button
// and that the metrics are recorded correctly.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       SignInOnActionClickToUsePasswords) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorUnresolvable);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*helper_bridge(),
              StartUpdateAccountCredentialsFlow(web_contents()));
  // Trigger the click action on the "Sign in" button and dismiss the message.
  GetMessageWrapper()->HandleActionClick(jni_zero::AttachCurrentThread());
  // The message needs to be dismissed manually in tests. In production code
  // this happens automatically, but on the java side.
  DismissMessageAndExpectDismissed(messages::DismissReason::PRIMARY_ACTION);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kErrorMessageDismissalReasonHistogramName, "AuthErrorUnresolvable"}),
      messages::DismissReason::PRIMARY_ACTION, 1);
}

// Tests that the metrics are recorded correctly when the message is
// autodismissed.
TEST_F(PasswordManagerErrorMessageDelegateTest, MetricOnAutodismissTimer) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable);
  EXPECT_NE(nullptr, GetMessageWrapper());

  DismissMessageAndExpectDismissed(messages::DismissReason::TIMER);

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kErrorMessageDismissalReasonHistogramName, "AuthErrorResolvable"}),
      messages::DismissReason::TIMER, 1);
}

TEST_F(PasswordManagerErrorMessageDelegateTest,
       NotDisplayedWhenCondiditonNotMet) {
  EXPECT_CALL(*helper_bridge(), ShouldShowSignInErrorUI(web_contents()))
      .WillOnce(Return(false));
  EXPECT_CALL(*message_dispatcher_bridge(), EnqueueMessage).Times(0);
  EXPECT_CALL(*mock_dismissal_callback(), Run);
  delegate()->MaybeDisplayErrorMessage(
      web_contents(), pref_service(),
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable,
      mock_dismissal_callback()->Get());
}

TEST_F(PasswordManagerErrorMessageDelegateTest, DisplaySavesTimestamp) {
  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()));
  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable);
}

TEST_F(PasswordManagerErrorMessageDelegateTest,
       DismissErrorMessageDequeuesMessageIfItExists) {
  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kAuthErrorResolvable);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*message_dispatcher_bridge(),
              DismissMessage(testing::Eq(GetMessageWrapper()),
                             messages::DismissReason::UNKNOWN));
  delegate()->DismissPasswordManagerErrorMessage(
      messages::DismissReason::UNKNOWN);
}

// Tests that the key retrieval flow starts when the user clicks the action
// button and that the metrics are recorded correctly.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       StartTrustedVaultKeyRetrievalFlow) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kKeyRetrievalRequired);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*helper_bridge(),
              StartTrustedVaultKeyRetrievalFlow(
                  web_contents(),
                  trusted_vault::TrustedVaultUserActionTriggerForUMA::
                      kPasswordManagerErrorMessage,
                  testing::_));
  GetMessageWrapper()->HandleActionClick(jni_zero::AttachCurrentThread());

  // The message needs to be dismissed manually in tests. In production code
  // this happens automatically, but on the java side.
  DismissMessageAndExpectDismissed(messages::DismissReason::PRIMARY_ACTION);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kErrorMessageDismissalReasonHistogramName, "KeyRetrievalRequired"}),
      messages::DismissReason::PRIMARY_ACTION, 1);
}

// Tests that the key retrieval flow starts when the user clicks the action
// button and that the metrics are recorded correctly.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       StartTrustedVaultKeyRetrievalFlowForEmptySecurityDomain) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kEmptySecurityDomain);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*helper_bridge(),
              StartTrustedVaultKeyRetrievalFlow(
                  web_contents(),
                  trusted_vault::TrustedVaultUserActionTriggerForUMA::
                      kPasswordManagerErrorMessage,
                  testing::_));
  GetMessageWrapper()->HandleActionClick(jni_zero::AttachCurrentThread());

  // The message needs to be dismissed manually in tests. In production code
  // this happens automatically, but on the java side.
  DismissMessageAndExpectDismissed(messages::DismissReason::PRIMARY_ACTION);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kErrorMessageDismissalReasonHistogramName, "EmptySecurityDomain"}),
      messages::DismissReason::PRIMARY_ACTION, 1);
}

// Tests that the key retrieval flow starts when the user clicks the action
// button and that the metrics are recorded correctly.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       StartTrustedVaultKeyRetrievalFlowForIrretrievableSecurityDomain) {
  base::HistogramTester histogram_tester;

  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::
          kIrretrievableSecurityDomain);
  EXPECT_NE(nullptr, GetMessageWrapper());

  EXPECT_CALL(*helper_bridge(),
              StartTrustedVaultKeyRetrievalFlow(
                  web_contents(),
                  trusted_vault::TrustedVaultUserActionTriggerForUMA::
                      kPasswordManagerErrorMessage,
                  testing::_));
  GetMessageWrapper()->HandleActionClick(jni_zero::AttachCurrentThread());

  // The message needs to be dismissed manually in tests. In production code
  // this happens automatically, but on the java side.
  DismissMessageAndExpectDismissed(messages::DismissReason::PRIMARY_ACTION);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kErrorMessageDismissalReasonHistogramName,
                    "IrretrievableSecurityDomain"}),
      messages::DismissReason::PRIMARY_ACTION, 1);
}

// Test that SaveErrorUIShownTimestamp is NOT called on display for
// KeyRetrievalRequired when the feature is enabled. It IS called when the
// is dismissed by user gesture.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       TrustedVaultMessageSavesTimestampOnUserDismissal) {
  scoped_feature_list_.InitAndEnableFeature(
      syncer::kSyncTrustedVaultErrorMessageDuration);

  // Expect NO save on display.
  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()))
      .Times(0);
  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kKeyRetrievalRequired);

  // Expect SAVE on dismissal by user gesture.
  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()));
  DismissMessageAndExpectDismissed(messages::DismissReason::GESTURE);
}

// Test that SaveErrorUIShownTimestamp is NOT called on display for
// KeyRetrievalRequired when the feature is enabled. It ALSO not called when the
// is dismissed by timer of that message — another message may follow.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       TrustedVaultMessageDoesNotSaveTimestampOnTimerDismissal) {
  scoped_feature_list_.InitAndEnableFeature(
      syncer::kSyncTrustedVaultErrorMessageDuration);

  // Expect NO save on display.
  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()))
      .Times(0);
  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kKeyRetrievalRequired);

  // Expect NO save on dismissal by timer.
  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()))
      .Times(0);
  DismissMessageAndExpectDismissed(messages::DismissReason::TIMER);
}

// Test that SaveErrorUIShownTimestamp IS called on display if the feature is
// disabled.
TEST_F(PasswordManagerErrorMessageDelegateTest,
       DisplaySavesTimestampForAuthErrorWithFeatureDisabled) {
  scoped_feature_list_.InitAndDisableFeature(
      syncer::kSyncTrustedVaultErrorMessageDuration);

  EXPECT_CALL(*helper_bridge(), SaveErrorUIShownTimestamp(web_contents()));
  DisplayMessageAndExpectEnqueued(
      password_manager::ErrorMessageFlowType::kSaveFlow,
      password_manager::PasswordStoreBackendErrorType::kKeyRetrievalRequired);
}
