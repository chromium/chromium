// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_store_android_account_backend.h"

#include <memory>
#include <vector>

#include "base/android/device_info.h"
#include "base/containers/fixed_flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/clock.h"
#include "base/time/time.h"
#include "chrome/browser/password_manager/android/fake_password_manager_lifecycle_helper.h"
#include "chrome/browser/password_manager/android/mock_password_store_android_backend_bridge_helper.h"
#include "chrome/browser/password_manager/android/mock_password_sync_controller_delegate_bridge.h"
#include "chrome/browser/password_manager/android/password_manager_lifecycle_helper.h"
#include "chrome/browser/password_manager/android/password_store_android_backend_api_error_codes.h"
#include "chrome/browser/password_manager/android/password_store_android_backend_dispatcher_bridge.h"
#include "chrome/browser/password_manager/android/password_store_android_backend_receiver_bridge.h"
#include "chrome/browser/password_manager/android/password_sync_controller_delegate_android.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/password_manager/core/browser/affiliation/password_affiliation_source_adapter.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/android_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/deletion_origin.h"
#include "components/sync/protocol/deletion_origin.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "components/version_info/version_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {
namespace {

using affiliations::FakeAffiliationService;
using affiliations::MockAffiliationService;
using base::test::ErrorIs;
using base::test::ValueIs;
using testing::_;
using testing::ElementsAre;
using testing::ElementsAreArray;
using testing::Eq;
using testing::IsEmpty;
using testing::NiceMock;
using testing::Optional;
using testing::Return;
using testing::StrictMock;
using testing::UnorderedElementsAre;
using testing::WithArg;
using JobId = PasswordStoreAndroidBackendDispatcherBridge::JobId;

MATCHER_P(EqualsStoredCredential, expected_form, "") {
  return arg == FromPasswordForm(expected_form);
}

constexpr char kTestAccount[] = "test@gmail.com";
constexpr char kTestGaiaId[] = "test_gaia_id";
const std::u16string kTestUsername(u"Todd Tester");
const std::u16string kTestPassword(u"S3cr3t");
constexpr char kTestUrl[] = "https://example.com";
constexpr const char kTestAndroidName[] = "Example Android App 1";
constexpr const char kTestAndroidIconURL[] = "https://example.com/icon_1.png";
constexpr base::Time kTestDateCreated = base::Time::FromTimeT(1500);
constexpr base::TimeDelta kTestLatencyDelta = base::Milliseconds(123u);
constexpr const char kTestAndroidRealm[] =
    "android://hash@com.example.android/";
constexpr char kBackendErrorCodeMetric[] =
    "PasswordManager.PasswordStoreAndroidBackend.ErrorCode";
constexpr char kBackendApiErrorMetric[] =
    "PasswordManager.PasswordStoreAndroidBackend.APIError";
constexpr char kRetryHistogramBase[] =
    "PasswordManager.PasswordStoreAndroidBackend.Retry";
constexpr AndroidBackendErrorType kExternalErrorType =
    AndroidBackendErrorType::kExternalError;
constexpr int kInternalApiErrorCode =
    static_cast<int>(AndroidBackendAPIErrorCode::kInternalError);
constexpr AndroidBackendErrorType kCleanedUpWithoutResponseErrorType =
    AndroidBackendErrorType::kCleanedUpWithoutResponse;
constexpr JobId kJobId{1337};
const int kNetworkErrorCode =
    static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError);
constexpr char kGmsVersionSupportingDeletionOrigin[] = "261730000";
constexpr char kGmsVersionWithoutDeletionOriginSupport[] = "261530000";

PasswordForm CreateEntry(const std::string& username,
                         const std::string& password,
                         const GURL& origin_url,
                         affiliations::MatchType match_type) {
  PasswordForm form;
  form.username_value = base::ASCIIToUTF16(username);
  form.password_value = PasswordString(base::ASCIIToUTF16(password));
  form.url = origin_url;
  form.signon_realm = origin_url.GetWithEmptyPath().spec();
  form.match_type = match_type;
  return form;
}

std::vector<PasswordForm> CreateTestLogins() {
  std::vector<PasswordForm> forms;
  forms.push_back(CreateEntry("Todd Tester", "S3cr3t",
                              GURL(u"https://example.com"),
                              affiliations::MatchType::kExact));
  forms.push_back(CreateEntry("Marcus McSpartanGregor", "S0m3th1ngCr34t1v3",
                              GURL(u"https://m.example.com"),
                              affiliations::MatchType::kPSL));
  return forms;
}

PasswordForm CreateTestLogin(const std::u16string& username_value,
                             std::u16string password_value,
                             const std::string& url,
                             base::Time date_created) {
  PasswordForm form;
  form.username_value = username_value;
  form.password_value = PasswordString(std::move(password_value));
  form.url = GURL(url);
  form.signon_realm = url;
  form.date_created = date_created;
  return form;
}

AndroidBackendError CreateNetworkError() {
  AndroidBackendError error{AndroidBackendErrorType::kExternalError};
  error.api_error_code = kNetworkErrorCode;
  return error;
}

PasswordForm FormWithDisabledAutoSignIn(const PasswordForm& form_to_update) {
  PasswordForm result = form_to_update;
  result.skip_zero_click = 1;
  return result;
}

std::string DurationMetricName(const std::string& method_name) {
  return "PasswordManager.PasswordStoreAndroidBackend." + method_name +
         ".Latency";
}

std::string SuccessMetricName(const std::string& method_name) {
  return "PasswordManager.PasswordStoreAndroidBackend." + method_name +
         ".Success";
}

std::string PerMethodErrorCodeMetricName(const std::string& method_name) {
  return "PasswordManager.PasswordStoreAndroidBackend." + method_name +
         ".ErrorCode";
}

std::string ApiErrorMetricName(const std::string& method_name) {
  return "PasswordManager.PasswordStoreAndroidBackend." + method_name +
         ".APIError";
}

}  // namespace

class PasswordStoreAndroidAccountBackendTest : public testing::Test {
 protected:
  PasswordStoreAndroidAccountBackendTest() {
    mock_affiliation_service_ =
        std::make_unique<testing::NiceMock<MockAffiliationService>>();

    backend_ = std::make_unique<PasswordStoreAndroidAccountBackend>(
        base::PassKey<class PasswordStoreAndroidAccountBackendTest>(),
        CreateMockBridgeHelper(), CreateFakeLifecycleHelper(),
        CreatePasswordSyncControllerDelegate());
  }

  ~PasswordStoreAndroidAccountBackendTest() override {
    lifecycle_helper_->UnregisterObserver();
    lifecycle_helper_ = nullptr;
    testing::Mock::VerifyAndClearExpectations(bridge_helper_);
    base::android::device_info::set_gms_version_code_for_test("");
  }

  PasswordStoreBackend& backend() { return *backend_; }
  PasswordStoreAndroidBackendReceiverBridge::Consumer& consumer() {
    return *backend_;
  }
  MockPasswordStoreAndroidBackendBridgeHelper* bridge_helper() {
    return bridge_helper_;
  }
  FakePasswordManagerLifecycleHelper* lifecycle_helper() {
    return lifecycle_helper_;
  }
  syncer::TestSyncService* sync_service() { return &sync_service_; }
  PasswordSyncControllerDelegateAndroid* sync_controller_delegate() {
    return sync_controller_delegate_;
  }
  MockAffiliationService* mock_affiliation_service() {
    return mock_affiliation_service_.get();
  }
  PasswordAffiliationSourceAdapter* affiliation_source_adapter() {
    return &password_affiliation_adapter_;
  }
  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  void EnablePassDeletionOriginToAndroidBackend() {
    feature_list_.InitAndEnableFeature(
        features::kPassDeletionOriginToAndroidBackend);
    base::android::device_info::set_gms_version_code_for_test(
        kGmsVersionSupportingDeletionOrigin);
  }

  void EnableSyncForTestAccount() {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, {syncer::UserSelectableType::kPasswords});
    AccountInfo account_info =
        AccountInfo::Builder(GaiaId(kTestGaiaId), kTestAccount).Build();
    sync_service_.SetSignedIn(signin::ConsentLevel::kSignin,
                              account_info.GetCoreAccountInfo());
  }

  void DisableSyncFeature() {
    sync_service_.GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, /*types=*/{});
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

 private:
  std::unique_ptr<PasswordStoreAndroidBackendBridgeHelper>
  CreateMockBridgeHelper() {
    auto unique_bridge_helper = std::make_unique<
        NiceMock<MockPasswordStoreAndroidBackendBridgeHelper>>();
    bridge_helper_ = unique_bridge_helper.get();
    EXPECT_CALL(*bridge_helper_, SetConsumer);
    return unique_bridge_helper;
  }

  std::unique_ptr<PasswordManagerLifecycleHelper> CreateFakeLifecycleHelper() {
    auto new_helper = std::make_unique<FakePasswordManagerLifecycleHelper>();
    lifecycle_helper_ = new_helper.get();
    return new_helper;
  }

  std::unique_ptr<PasswordSyncControllerDelegateAndroid>
  CreatePasswordSyncControllerDelegate() {
    auto unique_delegate = std::make_unique<
        PasswordSyncControllerDelegateAndroid>(
        std::make_unique<NiceMock<MockPasswordSyncControllerDelegateBridge>>());
    sync_controller_delegate_ = unique_delegate.get();
    return unique_delegate;
  }

  std::unique_ptr<MockAffiliationService> mock_affiliation_service_;
  PasswordAffiliationSourceAdapter password_affiliation_adapter_;
  std::unique_ptr<PasswordStoreAndroidAccountBackend> backend_;
  raw_ptr<NiceMock<MockPasswordStoreAndroidBackendBridgeHelper>> bridge_helper_;
  raw_ptr<FakePasswordManagerLifecycleHelper> lifecycle_helper_;
  raw_ptr<PasswordSyncControllerDelegateAndroid> sync_controller_delegate_;
  syncer::TestSyncService sync_service_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PasswordStoreAndroidAccountBackendTest, GetErrorDependsOnSyncInit) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EXPECT_EQ(backend().GetError(), ActionableError::kInactionable);
  backend().OnSyncServiceInitialized(sync_service());
  EXPECT_EQ(backend().GetError(), ActionableError::kNoError);
}

TEST_F(PasswordStoreAndroidAccountBackendTest, CallsBridgeForLogins) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins(kTestAccount))
      .WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAreArray(CreateTestLogins())))));
  consumer().OnCompleteWithLogins(kJobId,
                                  FromPasswordForms(CreateTestLogins()));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest, FillMatchingLoginsNoPSL) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  const JobId kFirstJobId{1337};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kFirstJobId));

  std::string TestURL1("https://firstexample.com");
  std::string TestURL2("https://secondexample.com");

  std::vector<PasswordFormDigest> forms;
  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL1,
                                     GURL(TestURL1)));
  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL2,
                                     GURL(TestURL2)));
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/false,
                                    forms);

  // Imitate login retrieval.
  PasswordForm matching_signon_realm =
      CreateTestLogin(kTestUsername, kTestPassword, TestURL1, kTestDateCreated);
  PasswordForm matching_federated = CreateTestLogin(
      kTestUsername, kTestPassword,
      "federation://secondexample.com/google.com/", kTestDateCreated);
  PasswordForm not_matching =
      CreateTestLogin(kTestUsername, kTestPassword,
                      "https://mobile.secondexample.com/", kTestDateCreated);

  const JobId kSecondJobId{1338};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kSecondJobId));
  // Logins will be retrieved for forms from |forms| in a backwards order.
  consumer().OnCompleteWithLogins(
      kFirstJobId, FromPasswordForms({matching_federated, not_matching}));
  RunUntilIdle();

  // Retrieving logins for the last form should trigger the final callback.
  EXPECT_CALL(mock_reply,
              Run(ValueIs(testing::ResultOf(
                  [](const std::vector<StoredCredential>& creds) {
                    return ToPasswordForms(creds);
                  },
                  ElementsAre(matching_federated, matching_signon_realm)))));

  task_environment_.FastForwardBy(kTestLatencyDelta);
  consumer().OnCompleteWithLogins(kSecondJobId,
                                  FromPasswordForms({matching_signon_realm}));
  RunUntilIdle();

  histogram_tester.ExpectTimeBucketCount(
      DurationMetricName("FillMatchingLoginsAsync"), kTestLatencyDelta, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest, FillMatchingLoginsPSL) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  const JobId kFirstJobId{1337};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kFirstJobId));

  std::string TestURL1("https://firstexample.com");
  std::string TestURL2("https://secondexample.com");

  std::vector<PasswordFormDigest> forms;
  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL1,
                                     GURL(TestURL1)));
  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL2,
                                     GURL(TestURL2)));
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/true,
                                    forms);

  // Imitate login retrieval.
  PasswordForm psl_matching =
      CreateTestLogin(kTestUsername, kTestPassword,
                      "https://mobile.firstexample.com/", kTestDateCreated);
  PasswordForm not_matching =
      CreateTestLogin(kTestUsername, kTestPassword,
                      "https://nomatchfirstexample.com/", kTestDateCreated);
  PasswordForm psl_matching_federated = CreateTestLogin(
      kTestUsername, kTestPassword,
      "federation://mobile.secondexample.com/google.com/", kTestDateCreated);

  const JobId kSecondJobId{1338};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kSecondJobId));
  // Logins will be retrieved for forms from |forms| in a backwards order.
  consumer().OnCompleteWithLogins(kFirstJobId,
                                  FromPasswordForms({psl_matching_federated}));
  RunUntilIdle();

  // Retrieving logins for the last form should trigger the final callback.
  EXPECT_CALL(
      mock_reply,
      Run(ValueIs(testing::ResultOf(
          [](const std::vector<StoredCredential>& creds) {
            return ToPasswordForms(creds);
          },
          UnorderedElementsAre(psl_matching, psl_matching_federated)))));

  task_environment_.FastForwardBy(kTestLatencyDelta);
  consumer().OnCompleteWithLogins(
      kSecondJobId, FromPasswordForms({psl_matching, not_matching}));
  RunUntilIdle();
  histogram_tester.ExpectTimeBucketCount(
      DurationMetricName("FillMatchingLoginsAsync"), kTestLatencyDelta, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       FillMatchingLoginsGooglePSLMatch) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  const JobId kFirstJobId{1337};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kFirstJobId));

  std::string TestURL1("https://google.com");

  std::vector<PasswordFormDigest> forms;
  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL1,
                                     GURL(TestURL1)));
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/true,
                                    forms);

  // Imitate login retrieval.
  PasswordForm exact_match = CreateTestLogin(
      kTestUsername, kTestPassword, "https://google.com/", kTestDateCreated);
  PasswordForm psl_match =
      CreateTestLogin(kTestUsername, kTestPassword,
                      "https://accounts.google.com/", kTestDateCreated);

  // Retrieving logins for the last form should trigger the final callback.
  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAre(exact_match)))));

  consumer().OnCompleteWithLogins(kFirstJobId,
                                  FromPasswordForms({exact_match, psl_match}));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CallsBridgeForAutofillableLogins) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).WillOnce(Return(kJobId));
  backend().GetAutofillableLoginsAsync(mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAreArray(CreateTestLogins())))));
  consumer().OnCompleteWithLogins(kJobId,
                                  FromPasswordForms(CreateTestLogins()));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RemoveLoginWithoutDeletionOriginIfFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPassDeletionOriginToAndroidBackend);
  base::android::device_info::set_gms_version_code_for_test(
      kGmsVersionSupportingDeletionOrigin);

  EnableSyncForTestAccount();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(),
              RemoveLogin(EqualsStoredCredential(form), kTestAccount));
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             base::DoNothing());
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RemoveLoginWithoutDeletionOriginIfGmsCoreOld) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPassDeletionOriginToAndroidBackend);
  base::android::device_info::set_gms_version_code_for_test(
      kGmsVersionWithoutDeletionOriginSupport);

  EnableSyncForTestAccount();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(),
              RemoveLogin(EqualsStoredCredential(form), kTestAccount));
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             base::DoNothing());
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RemoveLoginWithDeletionOriginIfFlagEnabledAndGmsCoreNew) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPassDeletionOriginToAndroidBackend);
  base::android::device_info::set_gms_version_code_for_test(
      kGmsVersionSupportingDeletionOrigin);

  EnableSyncForTestAccount();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  base::Location location = FROM_HERE;
  sync_pb::DeletionOrigin expected_origin =
      syncer::DeletionOrigin::FromLocation(location).ToProto(
          version_info::GetVersionNumber());
  EXPECT_CALL(*bridge_helper(),
              RemoveLogin(EqualsStoredCredential(form), kTestAccount,
                          base::test::EqualsProto(expected_origin)));
  backend().RemoveLoginAsync(location, FromPasswordForm(form),
                             base::DoNothing());
}

TEST_F(PasswordStoreAndroidAccountBackendTest, CallsBridgeForRemoveLogin) {
  EnablePassDeletionOriginToAndroidBackend();
  EnableSyncForTestAccount();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  const JobId kRemoveLoginJobId{13388};
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;

  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(),
              RemoveLogin(EqualsStoredCredential(form), kTestAccount, _))
      .WillOnce(Return(kRemoveLoginJobId));
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             mock_reply.Get());

  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::REMOVE,
                                FromPasswordForm(std::move(form)));
  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kRemoveLoginJobId, expected_changes);
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CallsBridgeForRemoveLoginsCreatedBetween) {
  EnablePassDeletionOriginToAndroidBackend();
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<PasswordChangesOrErrorReply> mock_deletion_reply;
  base::Time delete_begin = base::Time::FromTimeT(1000);
  base::Time delete_end = base::Time::FromTimeT(2000);
  const std::string kDurationMetric =
      DurationMetricName("RemoveLoginsCreatedBetweenAsync");
  const std::string kSuccessMetric =
      SuccessMetricName("RemoveLoginsCreatedBetweenAsync");

  // Check that calling RemoveLoginsCreatedBetween triggers logins retrieval
  // first.
  const JobId kGetLoginsJobId{13387};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kGetLoginsJobId));
  backend().RemoveLoginsCreatedBetweenAsync(FROM_HERE, delete_begin, delete_end,
                                            mock_deletion_reply.Get());

  // Imitate login retrieval and check that it triggers the removal of matching
  // forms.
  const JobId kRemoveLoginJobId{13388};
  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _, _))
      .WillOnce(Return(kRemoveLoginJobId));
  PasswordForm form_to_delete = CreateTestLogin(
      kTestUsername, kTestPassword, kTestUrl, base::Time::FromTimeT(1500));
  PasswordForm form_to_keep = CreateTestLogin(
      kTestUsername, kTestPassword, kTestUrl, base::Time::FromTimeT(2500));
  consumer().OnCompleteWithLogins(
      kGetLoginsJobId, FromPasswordForms({form_to_delete, form_to_keep}));
  RunUntilIdle();
  task_environment_.FastForwardBy(kTestLatencyDelta);

  // Verify that the callback is called.
  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::REMOVE,
                                FromPasswordForm(std::move(form_to_delete)));
  EXPECT_CALL(mock_deletion_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kRemoveLoginJobId, expected_changes);
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, 1, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest, CallsBridgeForAddLogin) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  const JobId kAddLoginJobId{13388};
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(),
              AddLogin(EqualsStoredCredential(form), kTestAccount))
      .WillOnce(Return(kAddLoginJobId));
  backend().AddLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::ADD,
                                FromPasswordForm(std::move(form)));
  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kAddLoginJobId, expected_changes);
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       SanitizedFormBeforeCallingBridgeAddLogin) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  const JobId kAddLoginJobId{13388};
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  form.blocked_by_user = true;

  PasswordForm expected_form = form;
  expected_form.username_value.clear();
  expected_form.password_value.clear();

  EXPECT_CALL(*bridge_helper(),
              AddLogin(EqualsStoredCredential(expected_form), kTestAccount))
      .WillOnce(Return(kAddLoginJobId));
  backend().AddLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::ADD,
                                FromPasswordForm(std::move(form)));
  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kAddLoginJobId, expected_changes);
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest, CallsBridgeForUpdateLogin) {
  EnableSyncForTestAccount();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  const JobId kUpdateLoginJobId{13388};
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(),
              UpdateLogin(EqualsStoredCredential(form), kTestAccount))
      .WillOnce(Return(kUpdateLoginJobId));
  backend().UpdateLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::UPDATE,
                                FromPasswordForm(std::move(form)));
  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kUpdateLoginJobId, expected_changes);
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       SanitizedFormBeforeCallingBridgeUpdateLogin) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  const JobId kUpdateLoginJobId{13388};
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  form.blocked_by_user = true;

  PasswordForm expected_form = form;
  expected_form.username_value.clear();
  expected_form.password_value.clear();

  EXPECT_CALL(*bridge_helper(),
              UpdateLogin(EqualsStoredCredential(expected_form), kTestAccount))
      .WillOnce(Return(kUpdateLoginJobId));
  backend().UpdateLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreChangeList expected_changes;
  expected_changes.emplace_back(PasswordStoreChange::ADD,
                                FromPasswordForm(std::move(form)));
  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(expected_changes))));
  consumer().OnLoginsChanged(kUpdateLoginJobId, expected_changes);
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       OnNetworkErrorRetriableStopsRetryingAfterTimeout) {
  base::HistogramTester histogram_tester;

  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins)
      .Times(6)
      .WillRepeatedly(Return(kJobId));

  // Initiating the first call.
  backend().GetAllLoginsAsync(mock_reply.Get());

  for (int i = 0; i < 5; i++) {
    // Answering the previous call with an error.
    // Simulate receiving NETWORK_ERROR code.
    consumer().OnError(kJobId, CreateNetworkError());
    // Runs the delayed tasks which results in GetAllLogins being called on
    // the bridge.
    task_environment_.FastForwardUntilNoTasksRemain();
  }
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kUncategorized};
  expected_error.android_backend_api_error = kNetworkErrorCode;
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  consumer().OnError(kJobId, CreateNetworkError());

  RunUntilIdle();

  histogram_tester.ExpectBucketCount(kBackendErrorCodeMetric, 7, 1);
  histogram_tester.ExpectBucketCount(
      kBackendApiErrorMetric,
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  // Per-operation retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 5);

  for (int attempt = 1; attempt < 6; attempt++) {
    histogram_tester.ExpectBucketCount(
        base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}),
        attempt, 1);
  }
  histogram_tester.ExpectTotalCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 5);

  // Aggregated retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 5);

  for (int attempt = 1; attempt < 6; attempt++) {
    histogram_tester.ExpectBucketCount(
        base::StrCat({kRetryHistogramBase, ".Attempt"}), attempt, 1);
  }
  histogram_tester.ExpectTotalCount(
      base::StrCat({kRetryHistogramBase, ".Attempt"}), 5);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       OnNetworkErrorRetriableStopsRetryingAfterSuccess) {
  base::HistogramTester histogram_tester;

  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  // GetAllLogins will be called once with an error and it will succeed after
  // repeating.
  const JobId kFailedJobId{1};
  const JobId kSucceedJobId{2};
  EXPECT_CALL(*bridge_helper(), GetAllLogins)
      .WillOnce(Return(kFailedJobId))
      .WillOnce(Return(kSucceedJobId));

  base::Time before_call_time = task_environment_.GetMockClock()->Now();

  // Initiating the first call.
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Answering the call with an error.
  consumer().OnError(kFailedJobId, CreateNetworkError());
  task_environment_.FastForwardUntilNoTasksRemain();

  // Retry should be performed after timeout.
  base::Time after_retry_time = task_environment_.GetMockClock()->Now();
  EXPECT_GE(after_retry_time - before_call_time, base::Seconds(1));

  // Answering the call with logins.
  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAreArray(CreateTestLogins())))));
  consumer().OnCompleteWithLogins(kSucceedJobId,
                                  FromPasswordForms(CreateTestLogins()));
  task_environment_.FastForwardUntilNoTasksRemain();

  // Per-operation retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 1, 1);
  histogram_tester.ExpectTotalCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 1);

  // Aggregated retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".Attempt"}), 1, 1);
  histogram_tester.ExpectTotalCount(
      base::StrCat({kRetryHistogramBase, ".Attempt"}), 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       PostedDelayedRetryCancelledOnSyncStateChange) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EnableSyncForTestAccount();

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  // GetAllLogins will be called once with a retriable error.
  const JobId kFailedJobId{1};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kFailedJobId));

  base::Time before_call_time = task_environment_.GetMockClock()->Now();

  // Initiating the first call.
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Answering the call with an error.
  consumer().OnError(kFailedJobId, CreateNetworkError());
  RunUntilIdle();

  DisableSyncFeature();
  sync_service()->FireStateChanged();
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  RunUntilIdle();

  // Since the retry was cancelled, nothing should happen after the retry
  // timeout
  EXPECT_CALL(*bridge_helper(), GetAllLogins).Times(0);
  task_environment_.FastForwardUntilNoTasksRemain();
  base::Time after_retry_time = task_environment_.GetMockClock()->Now();
  EXPECT_GE(after_retry_time - before_call_time, base::Seconds(1));

  // Per-operation retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  // "Attempt" is recorder when the method call attempt ends.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 1, 1);
  // "CancelledAtAttempt", records the attempt that was ongoing when the
  // sync status changes.
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kRetryHistogramBase, ".GetAllLoginsAsync.CancelledAtAttempt"}),
      2, 1);

  // Aggregated retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".Attempt"}), 1, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".CancelledAtAttempt"}), 2, 1);
}

// Tests that switching sync state has no impact on retry tasks that have
// already been executed.
TEST_F(PasswordStoreAndroidAccountBackendTest,
       OnSyncStateChangeHasNoEffectOnFinishedRetries) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EnableSyncForTestAccount();

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  // GetAllLogins will be called once with a retriable error.
  const JobId kFailedJobId{1};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kFailedJobId));

  base::Time before_call_time = task_environment_.GetMockClock()->Now();

  // Initiating the first call.
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Answering the call with an error.
  consumer().OnError(kFailedJobId, CreateNetworkError());
  RunUntilIdle();

  // Since the retry was cancelled, nothing should happen after the retry
  // timeout
  EXPECT_CALL(*bridge_helper(), GetAllLogins);
  // Execute the posted delayed retry.
  task_environment_.FastForwardUntilNoTasksRemain();

  base::Time after_retry_time = task_environment_.GetMockClock()->Now();

  EXPECT_GE(after_retry_time - before_call_time, base::Seconds(1));

  // Change the sync state. Since the retry was already executed, the
  // state change shouldn't invoke the reply callback.
  EXPECT_CALL(mock_reply, Run).Times(0);
  DisableSyncFeature();
  sync_service()->FireStateChanged();

  // "Attempt" is recorded when the method call attempt ends.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 1, 1);
  // Expect that no attempts were cancelled.
  histogram_tester.ExpectTotalCount(
      base::StrCat(
          {kRetryHistogramBase, ".GetAllLoginsAsync.CancelledAtAttempt"}),
      0);

  histogram_tester.ExpectTotalCount(
      base::StrCat({kRetryHistogramBase, ".CancelledAtAttempt"}), 0);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       PostedDelayedRetryCancelledOnSyncShutdown) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EnableSyncForTestAccount();

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  // GetAllLogins will be called once with a retriable error.
  const JobId kFailedJobId{1};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kFailedJobId));

  base::Time before_call_time = task_environment_.GetMockClock()->Now();

  // Initiating the first call.
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Answering the call with an error.
  consumer().OnError(kFailedJobId, CreateNetworkError());
  RunUntilIdle();

  sync_service()->Shutdown();
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  RunUntilIdle();

  // Since the retry was cancelled, nothing should happen after the retry
  // timeout
  EXPECT_CALL(*bridge_helper(), GetAllLogins).Times(0);
  task_environment_.FastForwardUntilNoTasksRemain();
  base::Time after_retry_time = task_environment_.GetMockClock()->Now();
  EXPECT_GE(after_retry_time - before_call_time, base::Seconds(1));

  // Per-operation retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  // "Attempt" is recorder when the method call attempt ends.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".GetAllLoginsAsync.Attempt"}), 1, 1);
  // "CancelledAtAttempt", records the attempt that was ongoing when the
  // sync status changes.
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {kRetryHistogramBase, ".GetAllLoginsAsync.CancelledAtAttempt"}),
      2, 1);

  // Aggregated retry histograms
  histogram_tester.ExpectBucketCount(
      base::StrCat({kRetryHistogramBase, ".APIError"}),
      static_cast<int>(AndroidBackendAPIErrorCode::kNetworkError), 1);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".Attempt"}), 1, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kRetryHistogramBase, ".CancelledAtAttempt"}), 2, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       OnExternalAuthErrorNotCausingExperimentUnenrollmentButSuspendsSaving) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EXPECT_EQ(backend().GetError(), ActionableError::kNoError);

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());
  int kUnresolvableAuthErrorCode =
      static_cast<int>(AndroidBackendAPIErrorCode::kAuthErrorUnresolvable);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kAuthErrorUnresolvable};
  expected_error.android_backend_api_error = kUnresolvableAuthErrorCode;
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  AndroidBackendError error{AndroidBackendErrorType::kExternalError};
  // Simulate receiving AUTH_ERROR_UNRESOLVABLE code.
  error.api_error_code = std::optional<int>(kUnresolvableAuthErrorCode);
  consumer().OnError(kJobId, std::move(error));
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), ActionableError::kSignInNeeded);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.PasswordSavingDisabledDueToGMSCoreError", 0, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       ResetTemporarySavingSuspensionAfterSuccessfulLogin) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  EXPECT_EQ(backend().GetError(), ActionableError::kNoError);

  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(base::DoNothing());
  AndroidBackendError error{AndroidBackendErrorType::kExternalError};
  error.api_error_code =
      static_cast<int>(AndroidBackendAPIErrorCode::kAuthErrorUnresolvable);
  consumer().OnError(kJobId, std::move(error));

  EXPECT_EQ(backend().GetError(), ActionableError::kSignInNeeded);

  // Simulate a successful logins call.
  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());
  EXPECT_CALL(mock_reply, Run);
  task_environment_.FastForwardBy(kTestLatencyDelta);
  consumer().OnCompleteWithLogins(kJobId, {});
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), ActionableError::kNoError);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       PassphraseRequiredErrorCausesNoUnenrollmentIfFixSupported) {
  base::HistogramTester histogram_tester;

  base::MockCallback<base::RepeatingClosure> send_passphrase_cb;
  EXPECT_CALL(send_passphrase_cb, Run());
  sync_service()->SetPassphrasePlatformClientCallback(send_passphrase_cb.Get());
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());
  int kPassphraseRequiredErrorCode =
      static_cast<int>(AndroidBackendAPIErrorCode::kPassphraseRequired);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kUncategorized};
  expected_error.android_backend_api_error = kPassphraseRequiredErrorCode;
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  // Simulate receiving PASSPHRASE_REQUIRED code.
  consumer().OnError(kJobId, {.type = AndroidBackendErrorType::kExternalError,
                              .api_error_code = kPassphraseRequiredErrorCode});
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), ActionableError::kInactionable);
  histogram_tester.ExpectBucketCount(kBackendErrorCodeMetric, 7, 1);
  histogram_tester.ExpectBucketCount(kBackendApiErrorMetric,
                                     kPassphraseRequiredErrorCode, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest, DisableAutoSignInForOrigins) {
  base::HistogramTester histogram_tester;

  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  // Check that calling DisableAutoSignInForOrigins triggers logins retrieval
  // first.
  const JobId kGetLoginsJobId{13387};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kGetLoginsJobId));

  base::RepeatingCallback<bool(const GURL&)> origin_filter =
      base::BindRepeating(
          [](const GURL& url) { return url == GURL(kTestUrl); });
  base::MockCallback<base::OnceClosure> mock_reply;
  backend().DisableAutoSignInForOriginsAsync(origin_filter, mock_reply.Get());

  // Imitate login retrieval and check that it triggers updating of matching
  // forms.
  PasswordForm form_to_update1 =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  PasswordForm form_to_update2 = CreateTestLogin(
      u"OtherUsername", u"OtherPassword", kTestUrl, kTestDateCreated);
  PasswordForm form_with_autosignin_disabled =
      FormWithDisabledAutoSignIn(form_to_update1);
  PasswordForm form_with_different_origin =
      CreateTestLogin(kTestUsername, kTestPassword,
                      "https://differentorigin.com", kTestDateCreated);

  const JobId kUpdateJobId1{13388};
  // Forms are updated in reverse order.
  EXPECT_CALL(*bridge_helper(),
              UpdateLogin(EqualsStoredCredential(
                              FormWithDisabledAutoSignIn(form_to_update2)),
                          kTestAccount))
      .WillOnce(Return(kUpdateJobId1));

  consumer().OnCompleteWithLogins(
      kGetLoginsJobId, FromPasswordForms({form_to_update1, form_to_update2,
                                          form_with_autosignin_disabled,
                                          form_with_different_origin}));
  RunUntilIdle();

  // Fast forward to check latency metric recording.
  task_environment_.FastForwardBy(kTestLatencyDelta);

  // Receiving callback after updating the first login should trigger
  // updating of the second login.
  PasswordStoreChangeList change1;
  change1.emplace_back(
      PasswordStoreChange::UPDATE,
      FromPasswordForm(FormWithDisabledAutoSignIn(form_to_update2)));
  const JobId kUpdateJobId2{13389};
  EXPECT_CALL(*bridge_helper(),
              UpdateLogin(EqualsStoredCredential(
                              FormWithDisabledAutoSignIn(form_to_update1)),
                          kTestAccount))
      .WillOnce(Return(kUpdateJobId2));
  consumer().OnLoginsChanged(kUpdateJobId1, change1);
  RunUntilIdle();

  // Verify that the callback is called.
  EXPECT_CALL(mock_reply, Run());
  PasswordStoreChangeList change2;
  change2.emplace_back(
      PasswordStoreChange::UPDATE,
      FromPasswordForm(FormWithDisabledAutoSignIn(form_to_update1)));
  consumer().OnLoginsChanged(kUpdateJobId2, change2);
  RunUntilIdle();

  histogram_tester.ExpectTimeBucketCount(
      DurationMetricName("DisableAutoSignInForOriginsAsync"), kTestLatencyDelta,
      1);

  histogram_tester.ExpectUniqueSample(
      SuccessMetricName("DisableAutoSignInForOriginsAsync"), 1, 1);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       NotifyStoreOnForegroundSessionStart) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      store_notification_trigger;
  backend().InitBackend(
      /*remote_form_changes_received=*/store_notification_trigger.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());

  // The initial foregrounding should issue a delayed notification so it
  // doesn't overlap with other startup tasks.
  EXPECT_CALL(store_notification_trigger, Run(_)).Times(0);
  lifecycle_helper()->OnForegroundSessionStart();

  EXPECT_CALL(store_notification_trigger, Run(ValueIs(Eq(std::nullopt))));
  task_environment_.FastForwardBy(base::Seconds(5));

  // Subsequent foregroundings should issue immediate notifications.
  EXPECT_CALL(store_notification_trigger, Run(ValueIs(Eq(std::nullopt))));
  lifecycle_helper()->OnForegroundSessionStart();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       AttachesObserverOnSyncServiceInitialized) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  EXPECT_TRUE(sync_service()->HasObserver(sync_controller_delegate()));
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CancelPendingJobsOnSyncStateChange) {
  const std::string kSuccessMetric = SuccessMetricName("GetAllLoginsAsync");
  const std::string kDurationMetric = DurationMetricName("GetAllLoginsAsync");
  base::HistogramTester histogram_tester;
  backend().InitBackend(/*remote_form_changes_received=*/base::DoNothing(),
                        /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
                        /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EnableSyncForTestAccount();

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));

  // This call will queue the job.
  backend().GetAllLoginsAsync(mock_reply.Get());

  DisableSyncFeature();
  sync_service()->FireStateChanged();
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  RunUntilIdle();
  histogram_tester.ExpectUniqueSample(kSuccessMetric, false, 1);
  histogram_tester.ExpectUniqueSample(
      kBackendErrorCodeMetric,
      AndroidBackendErrorType::kCancelledPwdSyncStateChanged, 1);
  histogram_tester.ExpectTotalCount(kDurationMetric, 0);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CancelPendingJobsOnSyncShutdown) {
  const std::string kSuccessMetric = SuccessMetricName("GetAllLoginsAsync");
  const std::string kDurationMetric = DurationMetricName("GetAllLoginsAsync");
  base::HistogramTester histogram_tester;
  backend().InitBackend(/*remote_form_changes_received=*/base::DoNothing(),
                        /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
                        /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  EnableSyncForTestAccount();

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));

  // This call will queue the job.
  backend().GetAllLoginsAsync(mock_reply.Get());

  sync_service()->Shutdown();
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  RunUntilIdle();
  histogram_tester.ExpectUniqueSample(kSuccessMetric, false, 1);
  histogram_tester.ExpectUniqueSample(
      kBackendErrorCodeMetric,
      AndroidBackendErrorType::kCancelledPwdSyncStateChanged, 1);
  histogram_tester.ExpectTotalCount(kDurationMetric, 0);
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RecordClearedZombieTaskWithoutLatency) {
  const char kStartedMetric[] =
      "PasswordManager.PasswordStoreAndroidBackend.AddLoginAsync";
  const std::string kDurationMetric = DurationMetricName("AddLoginAsync");
  const std::string kSuccessMetric = SuccessMetricName("AddLoginAsync");
  base::HistogramTester histogram_tester;
  backend().InitBackend(/*remote_form_changes_received=*/base::DoNothing(),
                        /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
                        /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), AddLogin).WillOnce(Return(kJobId));
  // Since tasks are cleaned up too early, the reply should never be called.
  EXPECT_CALL(mock_reply, Run).Times(0);

  backend().AddLoginAsync(
      FromPasswordForm(CreateTestLogin(kTestUsername, kTestPassword, kTestUrl,
                                       kTestDateCreated)),
      mock_reply.Get());

  // If Chrome was only very briefly backgrounded, the task might still respond.
  lifecycle_helper()->OnForegroundSessionStart();
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_THAT(histogram_tester.GetAllSamples(kBackendErrorCodeMetric),
              testing::IsEmpty());  // No timeout yet.

  // If Chrome did not receive a response after 30s, the task times out.
  task_environment_.AdvanceClock(base::Seconds(29));
  lifecycle_helper()->OnForegroundSessionStart();
  task_environment_.FastForwardBy(base::Seconds(1));  // Timeout now!.
  histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                      kCleanedUpWithoutResponseErrorType, 1);

  // Clear the task queue to verify that a late answer doesn't record again.
  // Can be delayed or never happen.
  consumer().OnLoginsChanged(kJobId, std::nullopt);
  task_environment_.FastForwardUntilNoTasksRemain();  // For would-be response.

  histogram_tester.ExpectTotalCount(kDurationMetric, 0);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, false, 1);
  histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                      kCleanedUpWithoutResponseErrorType,
                                      1);  // Was recorded only once.
  EXPECT_THAT(histogram_tester.GetAllSamples(kStartedMetric),
              ElementsAre(base::Bucket(/* Requested */ 0, 1),
                          base::Bucket(/* Timeout */ 1, 1)));
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RecordsRequestStartAndEndMetric) {
  const char kStartedMetric[] =
      "PasswordManager.PasswordStoreAndroidBackend.AddLoginAsync";
  base::HistogramTester histogram_tester;
  backend().InitBackend(/*remote_form_changes_received=*/base::DoNothing(),
                        /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
                        /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), AddLogin).WillOnce(Return(kJobId));
  // Since tasks are never run, the reply should never be called.
  EXPECT_CALL(mock_reply, Run).Times(0);

  backend().AddLoginAsync(
      FromPasswordForm(CreateTestLogin(kTestUsername, kTestPassword, kTestUrl,
                                       kTestDateCreated)),
      mock_reply.Get());

  // Don't wait for execution, check that request start is already logged.
  EXPECT_THAT(histogram_tester.GetAllSamples(kStartedMetric),
              ElementsAre(base::Bucket(/* Requested */ 0, 1)));

  task_environment_.FastForwardUntilNoTasksRemain();
  consumer().OnLoginsChanged(kJobId, std::nullopt);

  // After execution, check that request is logged again.
  EXPECT_THAT(histogram_tester.GetAllSamples(kStartedMetric),
              ElementsAre(base::Bucket(/* Requested */ 0, 1),
                          base::Bucket(/* Completed */ 2, 1)));
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       FillMatchingLoginsWithSchemeMismatch) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  const JobId kFirstJobId{1337};
  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillOnce(Return(kFirstJobId));

  std::string TestURL1("https://a.test.com");

  std::vector<PasswordFormDigest> forms;
  forms.emplace_back(PasswordForm::Scheme::kHtml, TestURL1, GURL(TestURL1));
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/true,
                                    forms);

  // Imitate login retrieval.
  PasswordForm exact_match = CreateTestLogin(
      kTestUsername, kTestPassword, "https://a.test.com/", kTestDateCreated);
  PasswordForm psl_match = CreateTestLogin(
      kTestUsername, kTestPassword, "https://b.test.com/", kTestDateCreated);
  psl_match.scheme = PasswordForm::Scheme::kDigest;

  // Retrieving logins for the last form should trigger the final callback.
  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAre(exact_match)))));

  consumer().OnCompleteWithLogins(kFirstJobId,
                                  FromPasswordForms({exact_match, psl_match}));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CallsBridgeForGroupedMatchingLogins) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;
  std::string TestURL1("https://example.com/");
  PasswordFormDigest form_digest(PasswordForm::Scheme::kHtml, TestURL1,
                                 GURL(TestURL1));

  EXPECT_CALL(*bridge_helper(), GetAffiliatedLoginsForSignonRealm(TestURL1, _))
      .WillOnce(Return(kJobId));
  backend().GetGroupedMatchingLoginsAsync(form_digest, mock_reply.Get());

  std::vector<StoredCredential> returned_logins;
  returned_logins.push_back(FromPasswordForm(
      CreateEntry("Todd Tester", "S3cr3t", GURL(u"https://example.com/"),
                  affiliations::MatchType::kAffiliated)));
  returned_logins.push_back(FromPasswordForm(CreateEntry(
      "Marcus McSpartanGregor", "S0m3th1ngCr34t1v3",
      GURL(u"https://m.example.com/"), affiliations::MatchType::kGrouped)));
  returned_logins.push_back(FromPasswordForm(CreateEntry(
      "Marcus McSpartanGregor", "S0m3th1ngCr34t1v3",
      GURL(u"https://example.org/"), affiliations::MatchType::kGrouped)));

  std::vector<PasswordForm> expected_logins;
  // Exact match is defined as such even if it was marked as affiliated match
  // before.
  expected_logins.push_back(CreateEntry("Todd Tester", "S3cr3t",
                                        GURL(u"https://example.com/"),
                                        affiliations::MatchType::kExact));
  // Grouped match is also a PSL match.
  expected_logins.push_back(CreateEntry(
      "Marcus McSpartanGregor", "S0m3th1ngCr34t1v3",
      GURL(u"https://m.example.com/"),
      affiliations::MatchType::kGrouped | affiliations::MatchType::kPSL));
  // Grouped only match.
  expected_logins.push_back(CreateEntry(
      "Marcus McSpartanGregor", "S0m3th1ngCr34t1v3",
      GURL(u"https://example.org/"), affiliations::MatchType::kGrouped));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAreArray(expected_logins)))));
  consumer().OnCompleteWithLogins(kJobId, std::move(returned_logins));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CallsBridgeForGetAllLoginsWithAffiliationAndBrandingInformation) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::NullCallback(), base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());
  base::MockCallback<LoginsOrErrorReply> mock_reply;
  std::string TestURL1("https://example.com/");
  PasswordFormDigest form_digest(PasswordForm::Scheme::kHtml, TestURL1,
                                 GURL(TestURL1));

  EXPECT_CALL(*bridge_helper(), GetAllLoginsWithBrandingInfo(_))
      .WillOnce(Return(kJobId));
  backend().GetAllLoginsWithAffiliationAndBrandingAsync(mock_reply.Get());

  PasswordForm android_form = CreateTestLogin(
      kTestUsername, kTestPassword, kTestAndroidRealm, kTestDateCreated);
  android_form.app_display_name = kTestAndroidName;
  android_form.app_icon_url = GURL(kTestAndroidIconURL);
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);

  consumer().OnCompleteWithLogins(kJobId,
                                  FromPasswordForms({android_form, form}));
  EXPECT_CALL(mock_reply, Run(ValueIs(testing::ResultOf(
                              [](const std::vector<StoredCredential>& creds) {
                                return ToPasswordForms(creds);
                              },
                              ElementsAre(android_form, form)))));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       GetAllLoginsReturnsEmptyResultWhenSyncOff) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAllLogins).Times(0);
  backend().GetAllLoginsAsync(mock_reply.Get());
  EXPECT_CALL(mock_reply, Run(ValueIs(IsEmpty())));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       GetAllLoginsWithBrandingReturnsEmptyResultWhenSyncOff) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAllLoginsWithBrandingInfo).Times(0);
  backend().GetAllLoginsWithAffiliationAndBrandingAsync(mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(IsEmpty())));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       GetAutofillableLoginsReturnsEmptyResultWhenSyncOff) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).Times(0);
  backend().GetAutofillableLoginsAsync(mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(IsEmpty())));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       FillMatchingReturnsEmptyResultWhenSyncOff) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm).Times(0);
  std::vector<PasswordFormDigest> forms = {PasswordFormDigest(
      PasswordForm::Scheme::kHtml, kTestUrl, GURL(kTestUrl))};
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/false,
                                    forms);

  EXPECT_CALL(mock_reply, Run(ValueIs(IsEmpty())));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       GetGroupedLoginsReturnsEmptyResultWhenSyncOff) {
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAffiliatedLoginsForSignonRealm).Times(0);
  backend().GetGroupedMatchingLoginsAsync(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, kTestUrl, GURL(kTestUrl)),
      mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(IsEmpty())));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RemoveLoginReturnsEmptyResultWhenSyncOff) {
  EnablePassDeletionOriginToAndroidBackend();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _)).Times(0);
  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _, _)).Times(0);
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(IsEmpty()))));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RemoveLoginsCreatedBetweenReturnsEmptyResultWhenSyncOff) {
  EnablePassDeletionOriginToAndroidBackend();
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      base::RepeatingClosure(), base::DoNothing());
  DisableSyncFeature();
  backend().OnSyncServiceInitialized(sync_service());

  base::Time delete_begin = base::Time::FromTimeT(1000);
  base::Time delete_end = base::Time::FromTimeT(2000);

  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _)).Times(0);
  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _, _)).Times(0);
  EXPECT_CALL(*bridge_helper(), GetAllLogins).Times(0);

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  backend().RemoveLoginsCreatedBetweenAsync(FROM_HERE, delete_begin, delete_end,
                                            mock_reply.Get());

  EXPECT_CALL(mock_reply, Run(ValueIs(Optional(IsEmpty()))));
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       CallOnSyncEnabledDisabledCallbackOnSyncChanges) {
  EnableSyncForTestAccount();

  base::MockRepeatingClosure mock_callback;
  backend().InitBackend(/*remote_form_changes_received=*/base::DoNothing(),
                        /*sync_enabled_or_disabled_cb=*/mock_callback.Get(),
                        /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  EXPECT_CALL(mock_callback, Run);

  DisableSyncFeature();
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RefreshTriggeredWhenGetAllLoginsCancelledByTrustedVaultErrorResolution) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Resolving the trusted vault key requirement while password sync is enabled
  // cancels the in-flight `GetAllLoginsAsync()` job and triggers a store
  // refresh via `remote_form_changes_received`.
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(remote_changes_callback, Run(ValueIs(Eq(std::nullopt))));
  sync_service()->FireStateChanged();
  RunUntilIdle();
}

TEST_F(
    PasswordStoreAndroidAccountBackendTest,
    RefreshTriggeredWhenScheduledGetAllLoginsRetryCancelledBySyncStateChange) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Fail with a retriable error so a delayed retry is scheduled.
  consumer().OnError(kJobId, CreateNetworkError());
  RunUntilIdle();

  // Resolving the trusted vault key requirement cancels the scheduled
  // `GetAllLoginsAsync()` retry and triggers a store refresh.
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(remote_changes_callback, Run(ValueIs(Eq(std::nullopt))));
  sync_service()->FireStateChanged();
  RunUntilIdle();

  // The cancelled delayed retry must not run.
  EXPECT_CALL(*bridge_helper(), GetAllLogins).Times(0);
  task_environment_.FastForwardUntilNoTasksRemain();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       RefreshTriggeredWhenTrustedVaultErrorResolvedWithoutPendingJob) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  AndroidBackendError key_retrieval_error{
      AndroidBackendErrorType::kExternalError};
  key_retrieval_error.api_error_code =
      static_cast<int>(AndroidBackendAPIErrorCode::kKeyRetrievalRequired);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kKeyRetrievalRequired};
  expected_error.android_backend_api_error = key_retrieval_error.api_error_code;
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  consumer().OnError(kJobId, std::move(key_retrieval_error));
  RunUntilIdle();
  EXPECT_EQ(backend().GetError(), ActionableError::kTrustedVaultKeyNeeded);

  // Resolving the trusted vault key requirement when the backend is in
  // `kTrustedVaultKeyNeeded` error state (even with no in-flight job) triggers
  // a store refresh via `remote_form_changes_received`.
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  EXPECT_CALL(remote_changes_callback, Run(ValueIs(Eq(std::nullopt))));
  sync_service()->FireStateChanged();
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       NoRefreshTriggeredWhenTrustedVaultKeyRemainsRequired) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  AndroidBackendError key_retrieval_error{
      AndroidBackendErrorType::kExternalError};
  key_retrieval_error.api_error_code =
      static_cast<int>(AndroidBackendAPIErrorCode::kKeyRetrievalRequired);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kKeyRetrievalRequired};
  expected_error.android_backend_api_error = key_retrieval_error.api_error_code;
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  consumer().OnError(kJobId, std::move(key_retrieval_error));
  RunUntilIdle();
  EXPECT_EQ(backend().GetError(), ActionableError::kTrustedVaultKeyNeeded);

  // Queue an in-flight `GetAllLoginsAsync()` job while `last_error()` is also
  // `kTrustedVaultKeyNeeded`. Transitioning `IsTrustedVaultKeyRequired()` to
  // true cancels the pending job with `kCancelled` and must not trigger a store
  // refresh while a trusted vault key remains required.
  base::MockCallback<LoginsOrErrorReply> pending_reply;
  constexpr JobId kPendingJobId{1338};
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kPendingJobId));
  backend().GetAllLoginsAsync(pending_reply.Get());

  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EXPECT_CALL(pending_reply, Run(ErrorIs(PasswordStoreBackendError(
                                 PasswordStoreBackendErrorType::kCancelled))));
  EXPECT_CALL(remote_changes_callback, Run).Times(0);
  sync_service()->FireStateChanged();
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       NoRefreshTriggeredWhenSyncDisabledCancelsGetAllLogins) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());

  // Disabling password sync cancels the in-flight `GetAllLoginsAsync()` job
  // but must not trigger a store refresh.
  DisableSyncFeature();
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(remote_changes_callback, Run).Times(0);
  sync_service()->FireStateChanged();
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       NoRefreshTriggeredWhenNonGetAllLoginsJobCancelled) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_autofillable_reply;
  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).WillOnce(Return(kJobId));
  backend().GetAutofillableLoginsAsync(mock_autofillable_reply.Get());

  // `RemoveLoginsCreatedBetweenAsync()` internally invokes `GetAllLogins()`
  // with `kRemoveLoginsCreatedBetweenAsync`, which must not trigger a refresh.
  constexpr JobId kRemoveJobId{1338};
  base::MockCallback<PasswordChangesOrErrorReply> mock_remove_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kRemoveJobId));
  backend().RemoveLoginsCreatedBetweenAsync(
      FROM_HERE, base::Time::FromTimeT(1000), base::Time::FromTimeT(2000),
      mock_remove_reply.Get());

  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_autofillable_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(mock_remove_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(remote_changes_callback, Run).Times(0);
  sync_service()->FireStateChanged();
  RunUntilIdle();
}

TEST_F(PasswordStoreAndroidAccountBackendTest,
       NoRefreshTriggeredWhenScheduledNonGetAllLoginsRetryCancelled) {
  base::MockCallback<PasswordStoreBackend::RemoteChangesReceived>
      remote_changes_callback;
  backend().InitBackend(
      /*remote_form_changes_received=*/remote_changes_callback.Get(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(true);
  EnableSyncForTestAccount();
  backend().OnSyncServiceInitialized(sync_service());

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).WillOnce(Return(kJobId));
  backend().GetAutofillableLoginsAsync(mock_reply.Get());

  consumer().OnError(kJobId, CreateNetworkError());
  RunUntilIdle();

  sync_service()->GetUserSettings()->SetTrustedVaultKeyRequired(false);
  PasswordStoreBackendError expected_error{
      PasswordStoreBackendErrorType::kCancelled};
  EXPECT_CALL(mock_reply, Run(ErrorIs(expected_error)));
  EXPECT_CALL(remote_changes_callback, Run).Times(0);
  sync_service()->FireStateChanged();
  RunUntilIdle();

  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).Times(0);
  task_environment_.FastForwardUntilNoTasksRemain();
}

// Test suite to verify what pairs of (error, operation) cause saving to be
// disabled.
class PasswordStoreAndroidAccountBackendAbleToSaveTest
    : public PasswordStoreAndroidAccountBackendTest,
      public testing::WithParamInterface<
          std::tuple<AndroidBackendAPIErrorCode,
                     PasswordStoreBackendErrorType,
                     ActionableError>> {
 protected:
  PasswordStoreAndroidAccountBackendAbleToSaveTest() {
    backend().InitBackend(
        PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
        base::NullCallback(), base::DoNothing());
    backend().OnSyncServiceInitialized(sync_service());
  }

  AndroidBackendAPIErrorCode GetAPIErrorCode() {
    return std::get<0>(GetParam());
  }

  PasswordStoreBackendErrorType GetBackendErrorType() {
    return std::get<1>(GetParam());
  }

  ActionableError GetActionableError() { return std::get<2>(GetParam()); }

  AndroidBackendError GetError() {
    AndroidBackendError error(AndroidBackendErrorType::kExternalError);
    error.api_error_code = static_cast<int>(GetAPIErrorCode());
    return error;
  }

  bool IsRetriableError() {
    static constexpr auto kRetriableErrors =
        base::MakeFixedFlatSet<AndroidBackendAPIErrorCode>({
            AndroidBackendAPIErrorCode::kNetworkError,
            AndroidBackendAPIErrorCode::kApiNotConnected,
            AndroidBackendAPIErrorCode::kConnectionSuspendedDuringCall,
            AndroidBackendAPIErrorCode::kReconnectionTimedOut,
            AndroidBackendAPIErrorCode::kBackendGeneric,
        });
    return kRetriableErrors.contains(GetAPIErrorCode());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest, GetAllLogins) {
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillRepeatedly(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());
  RunUntilIdle();

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  if (IsRetriableError()) {
    // Simulate failure on all replies.
    for (int i = 0; i < 6; i++) {
      // Answering the previous call with an error.
      // Simulate receiving NETWORK_ERROR code.
      consumer().OnError(kJobId, GetError());
      // Runs the delayed tasks which results in GetAllLogins being called on
      // the bridge.
      task_environment_.FastForwardUntilNoTasksRemain();
    }
  } else {
    consumer().OnError(kJobId, GetError());
    RunUntilIdle();
  }

  if (IsRetriableError()) {
    EXPECT_EQ(backend().GetError(),
              ActionableError::kInactionableTemporaryError);
  } else {
    EXPECT_EQ(backend().GetError(), GetActionableError());
  }
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest,
       GetAutofillableLogins) {
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins)
      .WillRepeatedly(Return(kJobId));
  backend().GetAutofillableLoginsAsync(mock_reply.Get());
  RunUntilIdle();

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  if (IsRetriableError()) {
    // Simulate failure on all replies.
    for (int i = 0; i < 6; i++) {
      // Answering the previous call with an error.
      // Simulate receiving NETWORK_ERROR code.
      consumer().OnError(kJobId, GetError());
      // Runs the delayed tasks which results in GetAllLogins being called on
      // the bridge.
      task_environment_.FastForwardUntilNoTasksRemain();
    }
  } else {
    consumer().OnError(kJobId, GetError());
    RunUntilIdle();
  }

  if (IsRetriableError()) {
    EXPECT_EQ(backend().GetError(),
              ActionableError::kInactionableTemporaryError);
  } else {
    EXPECT_EQ(backend().GetError(), GetActionableError());
  }
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest,
       GetAllLoginsWithAffiliationAndBrandingAsync) {
  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLoginsWithBrandingInfo)
      .WillRepeatedly(Return(kJobId));
  backend().GetAllLoginsWithAffiliationAndBrandingAsync(mock_reply.Get());
  RunUntilIdle();

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest,
       FillMatchingLoginsAsync) {
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetLoginsForSignonRealm)
      .WillRepeatedly(Return(kJobId));
  std::string TestURL1("https://example.com/");
  std::vector<PasswordFormDigest> forms;

  forms.push_back(PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL1,
                                     GURL(TestURL1)));
  backend().FillMatchingLoginsAsync(mock_reply.Get(), /*include_psl=*/false,
                                    forms);
  RunUntilIdle();

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest,
       GetGroupedMatchingLoginsAsync) {
  base::MockCallback<LoginsOrErrorReply> mock_reply;

  EXPECT_CALL(*bridge_helper(), GetAffiliatedLoginsForSignonRealm)
      .WillRepeatedly(Return(kJobId));
  std::string TestURL1("https://example.com/");

  backend().GetGroupedMatchingLoginsAsync(
      PasswordFormDigest(PasswordForm::Scheme::kHtml, TestURL1, GURL(TestURL1)),
      mock_reply.Get());
  RunUntilIdle();

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest, AddLogin) {
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(), AddLogin(EqualsStoredCredential(form), _))
      .WillOnce(Return(kJobId));
  backend().AddLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest, UpdateLogin) {
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(), UpdateLogin(EqualsStoredCredential(form), _))
      .WillOnce(Return(kJobId));
  backend().UpdateLoginAsync(FromPasswordForm(form), mock_reply.Get());

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;

  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

TEST_P(PasswordStoreAndroidAccountBackendAbleToSaveTest, RemoveLogin) {
  EnablePassDeletionOriginToAndroidBackend();
  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  EXPECT_CALL(*bridge_helper(), RemoveLogin(EqualsStoredCredential(form), _, _))
      .WillOnce(Return(kJobId));
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             mock_reply.Get());

  PasswordStoreBackendError error(GetBackendErrorType());
  error.android_backend_api_error = GetError().api_error_code;
  EXPECT_CALL(mock_reply, Run(ErrorIs(error)));
  consumer().OnError(kJobId, GetError());
  RunUntilIdle();

  EXPECT_EQ(backend().GetError(), GetActionableError());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PasswordStoreAndroidAccountBackendAbleToSaveTest,
    testing::ValuesIn(
        {std::make_tuple(AndroidBackendAPIErrorCode::kBackendGeneric,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kNetworkError,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kInternalError,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kDeveloperError,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(
             AndroidBackendAPIErrorCode::kConnectionSuspendedDuringCall,
             PasswordStoreBackendErrorType::kUncategorized,
             ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kReconnectionTimedOut,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kAccessDenied,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kBadRequest,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kBackendResourceExhausted,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kInvalidData,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kUnmappedErrorCode,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kUnexpectedError,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kApiNotConnected,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kPassphraseRequired,
                         PasswordStoreBackendErrorType::kUncategorized,
                         ActionableError::kInactionable),
         std::make_tuple(AndroidBackendAPIErrorCode::kAuthErrorResolvable,
                         PasswordStoreBackendErrorType::kAuthErrorResolvable,
                         ActionableError::kSignInNeeded),
         std::make_tuple(AndroidBackendAPIErrorCode::kAuthErrorUnresolvable,
                         PasswordStoreBackendErrorType::kAuthErrorUnresolvable,
                         ActionableError::kSignInNeeded),
         std::make_tuple(AndroidBackendAPIErrorCode::kKeyRetrievalRequired,
                         PasswordStoreBackendErrorType::kKeyRetrievalRequired,
                         ActionableError::kTrustedVaultKeyNeeded),
         std::make_tuple(AndroidBackendAPIErrorCode::kEmptySecurityDomain,
                         PasswordStoreBackendErrorType::kEmptySecurityDomain,
                         ActionableError::kTrustedVaultKeyNeeded),
         std::make_tuple(
             AndroidBackendAPIErrorCode::kIrretrievableSecurityDomain,
             PasswordStoreBackendErrorType::kIrretrievableSecurityDomain,
             ActionableError::kTrustedVaultKeyNeeded)}),

    [](const ::testing::TestParamInfo<std::tuple<AndroidBackendAPIErrorCode,
                                                 PasswordStoreBackendErrorType,
                                                 ActionableError>>& info) {
      return "APIErrorCode_" +
             base::ToString(static_cast<int>(std::get<0>(info.param)));
    });

class PasswordStoreAndroidAccountBackendTestForMetrics
    : public PasswordStoreAndroidAccountBackendTest,
      public testing::WithParamInterface<bool> {
 public:
  bool ShouldSucceed() const { return GetParam(); }
};

// Tests the PasswordManager.PasswordStore.GetAllLoginsAsync metric.
TEST_P(PasswordStoreAndroidAccountBackendTestForMetrics,
       GetAllLoginsAsyncMetrics) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  const char kGetAllLoginsMethodName[] = "GetAllLoginsAsync";
  const std::string kDurationMetric =
      DurationMetricName(kGetAllLoginsMethodName);
  const std::string kSuccessMetric = SuccessMetricName(kGetAllLoginsMethodName);
  const std::string kPerMethodErrorCodeMetric =
      PerMethodErrorCodeMetricName(kGetAllLoginsMethodName);
  const std::string kApiErrorMetric =
      ApiErrorMetricName(kGetAllLoginsMethodName);

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAllLogins).WillOnce(Return(kJobId));
  backend().GetAllLoginsAsync(mock_reply.Get());
  EXPECT_CALL(mock_reply, Run(_)).Times(1);
  task_environment_.FastForwardBy(kTestLatencyDelta);

  if (ShouldSucceed()) {
    consumer().OnCompleteWithLogins(kJobId, {});
  } else {
    AndroidBackendError error{kExternalErrorType};
    // Simulate receiving INTERNAL_ERROR code.
    error.api_error_code = std::optional<int>(kInternalApiErrorCode);
    consumer().OnError(kJobId, std::move(error));
  }
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, ShouldSucceed(), 1);
  if (!ShouldSucceed()) {
    histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kPerMethodErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kApiErrorMetric, kInternalApiErrorCode,
                                        1);
  }
}

// Tests the PasswordManager.PasswordStore.AddLoginAsync.* metric.
TEST_P(PasswordStoreAndroidAccountBackendTestForMetrics, AddLoginAsyncMetrics) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  const char kAddLoginMethodName[] = "AddLoginAsync";
  const std::string kDurationMetric = DurationMetricName(kAddLoginMethodName);
  const std::string kSuccessMetric = SuccessMetricName(kAddLoginMethodName);
  const std::string kPerMethodErrorCodeMetric =
      PerMethodErrorCodeMetricName(kAddLoginMethodName);
  const std::string kApiErrorMetric = ApiErrorMetricName(kAddLoginMethodName);

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), AddLogin).WillOnce(Return(kJobId));
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  backend().AddLoginAsync(FromPasswordForm(form), mock_reply.Get());
  EXPECT_CALL(mock_reply, Run);
  task_environment_.FastForwardBy(kTestLatencyDelta);

  if (ShouldSucceed()) {
    consumer().OnLoginsChanged(kJobId, std::nullopt);
  } else {
    AndroidBackendError error{kExternalErrorType};
    // Simulate receiving INTERNAL_ERROR code.
    error.api_error_code = std::optional<int>(kInternalApiErrorCode);
    consumer().OnError(kJobId, std::move(error));
  }
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, ShouldSucceed(), 1);
  if (!ShouldSucceed()) {
    histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kPerMethodErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kApiErrorMetric, kInternalApiErrorCode,
                                        1);
  }
}

// Tests the PasswordManager.PasswordStore.UpdateLoginAsync metric.
TEST_P(PasswordStoreAndroidAccountBackendTestForMetrics,
       UpdateLoginAsyncMetrics) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  const char kUpdateLoginMethodName[] = "UpdateLoginAsync";
  const std::string kDurationMetric =
      DurationMetricName(kUpdateLoginMethodName);
  const std::string kSuccessMetric = SuccessMetricName(kUpdateLoginMethodName);
  const std::string kPerMethodErrorCodeMetric =
      PerMethodErrorCodeMetricName(kUpdateLoginMethodName);
  const std::string kApiErrorMetric =
      ApiErrorMetricName(kUpdateLoginMethodName);

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), UpdateLogin).WillOnce(Return(kJobId));
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  backend().UpdateLoginAsync(FromPasswordForm(form), mock_reply.Get());
  EXPECT_CALL(mock_reply, Run);
  task_environment_.FastForwardBy(kTestLatencyDelta);

  if (ShouldSucceed()) {
    consumer().OnLoginsChanged(kJobId, std::nullopt);
  } else {
    AndroidBackendError error{kExternalErrorType};
    // Simulate receiving INTERNAL_ERROR code.
    error.api_error_code = std::optional<int>(kInternalApiErrorCode);
    consumer().OnError(kJobId, std::move(error));
  }
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, ShouldSucceed(), 1);
  if (!ShouldSucceed()) {
    histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kPerMethodErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kApiErrorMetric, kInternalApiErrorCode,
                                        1);
  }
}

// Tests the PasswordManager.PasswordStore.RemoveLoginAsync metric.
TEST_P(PasswordStoreAndroidAccountBackendTestForMetrics,
       RemoveLoginAsyncMetrics) {
  EnablePassDeletionOriginToAndroidBackend();
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  const char kRemoveLoginMethodName[] = "RemoveLoginAsync";
  const std::string kDurationMetric =
      DurationMetricName(kRemoveLoginMethodName);
  const std::string kSuccessMetric = SuccessMetricName(kRemoveLoginMethodName);
  const std::string kPerMethodErrorCodeMetric =
      PerMethodErrorCodeMetricName(kRemoveLoginMethodName);
  const std::string kApiErrorMetric =
      ApiErrorMetricName(kRemoveLoginMethodName);

  base::MockCallback<PasswordChangesOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), RemoveLogin(_, _, _)).WillOnce(Return(kJobId));
  PasswordForm form =
      CreateTestLogin(kTestUsername, kTestPassword, kTestUrl, kTestDateCreated);
  backend().RemoveLoginAsync(FROM_HERE, FromPasswordForm(form),
                             mock_reply.Get());
  EXPECT_CALL(mock_reply, Run);
  task_environment_.FastForwardBy(kTestLatencyDelta);

  if (ShouldSucceed()) {
    consumer().OnLoginsChanged(kJobId, std::nullopt);
  } else {
    AndroidBackendError error{kExternalErrorType};
    // Simulate receiving INTERNAL_ERROR code.
    error.api_error_code = std::optional<int>(kInternalApiErrorCode);
    consumer().OnError(kJobId, std::move(error));
  }
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, ShouldSucceed(), 1);
  if (!ShouldSucceed()) {
    histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kPerMethodErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kApiErrorMetric, kInternalApiErrorCode,
                                        1);
  }
}

TEST_P(PasswordStoreAndroidAccountBackendTestForMetrics,
       GetAutofillableLoginsAsyncMetrics) {
  base::HistogramTester histogram_tester;
  backend().InitBackend(
      PasswordStoreAndroidAccountBackend::RemoteChangesReceived(),
      /*sync_enabled_or_disabled_cb=*/base::NullCallback(),
      /*completion=*/base::DoNothing());
  backend().OnSyncServiceInitialized(sync_service());

  const char kGetAutofillableLoginsMethodName[] = "GetAutofillableLoginsAsync";
  const std::string kDurationMetric =
      DurationMetricName(kGetAutofillableLoginsMethodName);
  const std::string kSuccessMetric =
      SuccessMetricName(kGetAutofillableLoginsMethodName);
  const std::string kPerMethodErrorCodeMetric =
      PerMethodErrorCodeMetricName(kGetAutofillableLoginsMethodName);
  const std::string kApiErrorMetric =
      ApiErrorMetricName(kGetAutofillableLoginsMethodName);

  base::MockCallback<LoginsOrErrorReply> mock_reply;
  EXPECT_CALL(*bridge_helper(), GetAutofillableLogins).WillOnce(Return(kJobId));
  backend().GetAutofillableLoginsAsync(mock_reply.Get());
  EXPECT_CALL(mock_reply, Run(_)).Times(1);
  task_environment_.FastForwardBy(kTestLatencyDelta);

  if (ShouldSucceed()) {
    consumer().OnCompleteWithLogins(kJobId, {});
  } else {
    AndroidBackendError error{kExternalErrorType};
    // Simulate receiving INTERNAL_ERROR code.
    error.api_error_code = std::optional<int>(kInternalApiErrorCode);
    consumer().OnError(kJobId, std::move(error));
  }
  RunUntilIdle();

  histogram_tester.ExpectTotalCount(kDurationMetric, 1);
  histogram_tester.ExpectTimeBucketCount(kDurationMetric, kTestLatencyDelta, 1);
  histogram_tester.ExpectUniqueSample(kSuccessMetric, ShouldSucceed(), 1);
  if (!ShouldSucceed()) {
    histogram_tester.ExpectUniqueSample(kBackendErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kPerMethodErrorCodeMetric,
                                        kExternalErrorType, 1);
    histogram_tester.ExpectUniqueSample(kApiErrorMetric, kInternalApiErrorCode,
                                        1);
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         PasswordStoreAndroidAccountBackendTestForMetrics,
                         testing::Bool());

}  // namespace password_manager
