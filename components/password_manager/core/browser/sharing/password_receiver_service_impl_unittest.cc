// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/sharing/password_receiver_service_impl.h"

#include <memory>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/statistics_recorder.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/password_manager/core/browser/affiliation/mock_affiliated_match_helper.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/sharing/incoming_password_sharing_invitation_sync_bridge.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

namespace {

using testing::AllOf;
using testing::Bool;
using testing::Combine;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::IsEmpty;
using testing::Property;
using testing::ValuesIn;

constexpr std::string_view kUrl = "https://www.test.com/";
constexpr std::string_view kPslMatchUrl = "https://m.test.com/";
constexpr std::string_view kGroupedMatchUrl = "https://grouped.match.com/";
constexpr std::u16string_view kUsername = u"username";
constexpr std::u16string_view kPassword = u"password";
constexpr std::u16string_view kSenderEmail = u"sender@example.com";
constexpr std::u16string_view kSenderName = u"Sender Name";
constexpr std::string_view kSenderProfileImagerUrl =
    "https://sender.com/avatar";

// Creates an invitation that represents a group of passwords.
sync_pb::IncomingPasswordSharingInvitationSpecifics
CreateIncomingSharingInvitation() {
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation;
  sync_pb::PasswordSharingInvitationData::PasswordGroupData*
      password_group_data = invitation.mutable_client_only_unencrypted_data()
                                ->mutable_password_group_data();
  password_group_data->set_username_value(base::UTF16ToUTF8(kUsername));
  password_group_data->set_password_value(base::UTF16ToUTF8(kPassword));

  sync_pb::PasswordSharingInvitationData::PasswordGroupElementData*
      element_data = password_group_data->add_element_data();
  element_data->set_origin(std::string(kUrl));
  element_data->set_signon_realm(std::string(kUrl));

  sync_pb::UserDisplayInfo* sender_info =
      invitation.mutable_sender_info()->mutable_user_display_info();
  sender_info->set_email(base::UTF16ToUTF8(kSenderEmail));
  sender_info->set_display_name(base::UTF16ToUTF8(kSenderName));
  sender_info->set_profile_image_url(std::string(kSenderProfileImagerUrl));
  return invitation;
}

PasswordForm CreatePasswordForm() {
  PasswordForm form;
  form.url = GURL(kUrl);
  form.signon_realm = form.url.spec();
  form.username_value = kUsername;
  form.password_value = PasswordString(std::u16string(kPassword));
  return form;
}

sync_pb::IncomingPasswordSharingInvitationSpecifics
PasswordFormToIncomingSharingInvitation(const PasswordForm& form) {
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation;
  sync_pb::PasswordSharingInvitationData::PasswordGroupData*
      password_group_data = invitation.mutable_client_only_unencrypted_data()
                                ->mutable_password_group_data();
  password_group_data->set_username_value(
      base::UTF16ToUTF8(form.username_value));
  password_group_data->set_password_value(
      base::UTF16ToUTF8(form.password_value.value()));

  sync_pb::PasswordSharingInvitationData::PasswordGroupElementData*
      element_data = password_group_data->add_element_data();
  element_data->set_origin(form.url.spec());
  element_data->set_signon_realm(form.signon_realm);
  element_data->set_username_element(base::UTF16ToUTF8(form.username_element));
  element_data->set_password_element(base::UTF16ToUTF8(form.password_element));
  return invitation;
}

scoped_refptr<TestPasswordStore> CreateStoreAndInit(
    AffiliatedMatchHelper* affiliated_match_helper) {
  scoped_refptr<TestPasswordStore> store =
      base::MakeRefCounted<TestPasswordStore>();
  store->SetAffiliatedMatchHelper(affiliated_match_helper);
  store->Init();
  return store;
}

}  // namespace

class PasswordReceiverServiceImplTest : public testing::Test {
 public:
  PasswordReceiverServiceImplTest() {
    sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
    password_receiver_service_->OnSyncServiceInitialized(&sync_service_);
  }

  ~PasswordReceiverServiceImplTest() override {
    if (account_password_store_) {
      account_password_store_->ShutdownOnUIThread();
    }
    if (profile_password_store_) {
      profile_password_store_->ShutdownOnUIThread();
    }
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  void AddLoginAndWait(const PasswordForm& form,
                       TestPasswordStore& password_store) {
    password_store.AddLogin(password_manager::FromPasswordForm(form));
    RunUntilIdle();
  }

  // Returns the origin of the first element in the credential group shared in
  // the invitation.
  std::string GetInvitationOrigin(
      const sync_pb::IncomingPasswordSharingInvitationSpecifics& invitation) {
    return invitation.client_only_unencrypted_data()
        .password_group_data()
        .element_data(0)
        .origin();
  }

  // Sets ths `password_value` in the `invitation`.
  void SetPasswordValueInInvitation(
      const std::u16string& password_value,
      sync_pb::IncomingPasswordSharingInvitationSpecifics& invitation) {
    invitation.mutable_client_only_unencrypted_data()
        ->mutable_password_group_data()
        ->set_password_value(base::UTF16ToUTF8(password_value));
  }

  PasswordReceiverService* password_receiver_service() {
    return password_receiver_service_.get();
  }

  // The PasswordStore where sync-the-feature users should store shared
  // passwords. This depends only on the platform. It isn't affected by whether
  // the user under test is currently syncing or not.
  TestPasswordStore& expected_password_store_for_syncing() {
#if BUILDFLAG(IS_ANDROID)
    // Android differs from the rest, syncing users use the account store.
    return account_password_store();
#else
    return profile_password_store();
#endif  // BUILDFLAG(IS_ANDROID)
  }

  // The PasswordStore where syncing users should NOT store shared passwords.
  TestPasswordStore& unexpected_password_store_for_syncing() {
#if BUILDFLAG(IS_ANDROID)
    return profile_password_store();
#else
    return account_password_store();
#endif  // BUILDFLAG(IS_ANDROID)
  }

  TestPasswordStore& profile_password_store() {
    return *profile_password_store_;
  }

  TestPasswordStore& account_password_store() {
    return *account_password_store_;
  }

  // The AffiliatedMatchHelper corresponding to
  // `expected_password_store_for_syncing`, see that method's doc.
  MockAffiliatedMatchHelper& expected_affiliated_match_helper_for_syncing() {
    return &expected_password_store_for_syncing() ==
                   account_password_store_.get()
               ? *affiliated_match_helper_account_store_
               : *affiliated_match_helper_profile_store_;
  }

  syncer::TestSyncService& sync_service() { return sync_service_; }

  void SetupAffiliatedAndGroupedRealms(
      const PasswordFormDigest& form,
      const std::vector<std::string>& affiliated_realms,
      const std::vector<std::string>& grouped_realms = {}) {
#if BUILDFLAG(IS_ANDROID)
    expected_password_store_for_syncing().SetAffiliatedAndGroupedRealms(
        form.signon_realm, affiliated_realms, grouped_realms);
#else
    expected_affiliated_match_helper_for_syncing()
        .ExpectCallToGetAffiliatedAndGrouped(
            form, affiliated_realms, grouped_realms, /*repeatedly=*/true);
#endif
  }

  void DestroyServicesLikeProfileShutdown() {
    // Mirrors `DependencyManager::DestroyContextServices(profile)`:
    // 1. `SyncService::Shutdown()` notifies `PasswordReceiverServiceImpl`.
    password_receiver_service_->OnSyncShutdown(&sync_service_);
    // 2. Store factories shut down `PasswordStore` on the UI thread (sets
    //    `backend_` to `nullptr` and queues `shutdown_completed` behind any
    //    in-flight backend tasks on its task runner).
    account_password_store_->ShutdownOnUIThread();
    profile_password_store_->ShutdownOnUIThread();
    // 3. `KeyedService` destructors free `PasswordReceiverServiceImpl` (and its
    //    `process_invitations_tasks_`) and drop the factories' refs to
    //    `PasswordStore` (which stays alive via `scoped_refptr` in the reply).
    password_receiver_service_.reset();
    account_password_store_.reset();
    profile_password_store_.reset();
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  affiliations::FakeAffiliationService affiliation_service_;
  std::unique_ptr<MockAffiliatedMatchHelper>
      affiliated_match_helper_profile_store_ =
          std::make_unique<MockAffiliatedMatchHelper>(&affiliation_service_);
  scoped_refptr<TestPasswordStore> profile_password_store_ =
      CreateStoreAndInit(affiliated_match_helper_profile_store_.get());
  std::unique_ptr<MockAffiliatedMatchHelper>
      affiliated_match_helper_account_store_ =
          std::make_unique<MockAffiliatedMatchHelper>(&affiliation_service_);
  scoped_refptr<TestPasswordStore> account_password_store_ =
      CreateStoreAndInit(affiliated_match_helper_account_store_.get());
  std::unique_ptr<PasswordReceiverServiceImpl> password_receiver_service_ =
      std::make_unique<PasswordReceiverServiceImpl>(
          /*sync_bridge=*/nullptr,
          profile_password_store_.get(),
          account_password_store_.get());
  syncer::TestSyncService sync_service_;
};

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptIncomingInvitationWhenStoreIsEmpty) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(
      GetAllLoginsSync(&expected_password_store_for_syncing())
          .at(GetInvitationOrigin(invitation)),
      ElementsAre(AllOf(
          Field(&PasswordForm::signon_realm, kUrl),
          Field(&PasswordForm::username_value, kUsername),
          Field(&PasswordForm::password_value,
                Property(&PasswordString::value, Eq(kPassword))),
          Field(&PasswordForm::type, PasswordForm::Type::kReceivedViaSharing),
          Field(&PasswordForm::sender_email, kSenderEmail),
          Field(&PasswordForm::sender_name, kSenderName),
          Field(&PasswordForm::sender_profile_image_url,
                GURL(kSenderProfileImagerUrl)),
          Field(&PasswordForm::skip_zero_click, true),
          Field(&PasswordForm::sharing_notification_displayed, false))));

  EXPECT_TRUE(
      GetAllLoginsSync(&unexpected_password_store_for_syncing()).empty());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreIncomingInvitationWhenPasswordAlreadyExists) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  // Mark the password as generated to guarantee that this remains as is and
  // isn't overwritten by a password of type ReceivedViaSharing.
  existing_password.type = PasswordForm::Type::kGenerated;
  existing_password.in_store = PasswordForm::Store::kProfileStore;
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored passwords.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  // The store should contain the `existing_password` and the
  // incoming invitation is ignored.
  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(GetInvitationOrigin(invitation)),
              ElementsAre(existing_password));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kCredentialsExistWithSamePassword,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreIncomingInvitationWhenConflictingPasswordExists) {
  base::HistogramTester histogram_tester;
  PasswordForm password = CreatePasswordForm();
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(password);

  PasswordForm conflicting_password = password;
  conflicting_password.type = PasswordForm::Type::kReceivedViaSharing;
  conflicting_password.password_value = PasswordString(u"AnotherPassword");
  conflicting_password.in_store = PasswordForm::Store::kProfileStore;

  AddLoginAndWait(conflicting_password, expected_password_store_for_syncing());

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(GetInvitationOrigin(invitation)),
              ElementsAre(conflicting_password));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithSameSenderAndDifferentPassword,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptInvitationForNonSyncingUserWithAccountStorageEnabled) {
  ASSERT_TRUE(GetAllLoginsSync(&profile_password_store()).empty());
  ASSERT_TRUE(GetAllLoginsSync(&account_password_store()).empty());

  // Set up an account store user (a non-syncing one, but that doesn't really
  // matter).
  sync_service().SetSignedIn(signin::ConsentLevel::kSignin);
  ASSERT_TRUE(features_util::IsAccountStorageActive(&sync_service()));

  password_receiver_service()->ProcessIncomingSharingInvitation(
      CreateIncomingSharingInvitation());

  RunUntilIdle();

  EXPECT_TRUE(GetAllLoginsSync(&profile_password_store()).empty());
  EXPECT_EQ(1U, GetAllLoginsSync(&account_password_store()).size());
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldNotAcceptInvitationForNonSyncingUserWithAccountStorageDisabled) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(GetAllLoginsSync(&profile_password_store()).empty());
  ASSERT_TRUE(GetAllLoginsSync(&account_password_store()).empty());

  // Setup a signed-in user that disabled account storage:
  sync_service().SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service().GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPasswords, false);
  ASSERT_FALSE(features_util::IsAccountStorageActive(&sync_service()));

  password_receiver_service()->ProcessIncomingSharingInvitation(
      CreateIncomingSharingInvitation());

  RunUntilIdle();

  EXPECT_TRUE(GetAllLoginsSync(&profile_password_store()).empty());
  EXPECT_TRUE(GetAllLoginsSync(&account_password_store()).empty());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kNoPasswordStore,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldRecordWhenSharedPasswordAlreadyExistsWithDifferentPassword) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);

  SetPasswordValueInInvitation(u"another_password", invitation);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kCredentialsExistWithDifferentPassword,
      1);
}

TEST_F(
    PasswordReceiverServiceImplTest,
    ShouldRecordWhenSharedPasswordAlreadyExistsAsSharedFromSameSenderWithSamePassword) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      base::UTF16ToUTF8(existing_password.sender_email));

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithSameSenderAndSamePassword,
      1);
}

TEST_F(
    PasswordReceiverServiceImplTest,
    ShouldRecordWhenSharedPasswordAlreadyExistsAsSharedFromDifferentSenderWithSamePassword) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      "another_user@example.com");

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithDifferentSenderAndSamePassword,
      1);
}

TEST_F(
    PasswordReceiverServiceImplTest,
    ShouldRecordWhenSharedPasswordAlreadyExistsAsSharedFromSameSenderWithDifferentPassword) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      base::UTF16ToUTF8(existing_password.sender_email));
  SetPasswordValueInInvitation(u"another_password", invitation);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithSameSenderAndDifferentPassword,
      1);
}

TEST_F(
    PasswordReceiverServiceImplTest,
    ShouldRecordWhenSharedPasswordAlreadyExistsAsSharedFromDifferentSenderWithDifferentPassword) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      "another_user@example.com");
  SetPasswordValueInInvitation(u"another_password", invitation);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithDifferentSenderAndDifferentPassword,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnorePasswordUpdatesFromSameSenderWhenAutoApproveDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutoApproveSharedPasswordUpdatesFromSameSender);

  base::HistogramTester histogram_tester;
  const std::u16string kNewPassword = u"new_password";
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password from the same sender.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      base::UTF16ToUTF8(existing_password.sender_email));
  SetPasswordValueInInvitation(kNewPassword, invitation);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  // The password value should remain kPassword.
  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(
      GetAllLoginsSync(&expected_password_store_for_syncing())
          .at(GetInvitationOrigin(invitation)),
      ElementsAre(AllOf(Field(&PasswordForm::username_value, kUsername),
                        Field(&PasswordForm::password_value,
                              Property(&PasswordString::value, Eq(kPassword))),
                        Field(&PasswordForm::type,
                              PasswordForm::Type::kReceivedViaSharing))));
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptPasswordUpdatesFromSameSenderWhenAutoApproveEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kAutoApproveSharedPasswordUpdatesFromSameSender);

  base::HistogramTester histogram_tester;
  const std::u16string kNewPassword = u"new_password";
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = u"user@example.com";
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  // Simulate an incoming invitation for the same stored credentials with a
  // different password from the same sender.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(existing_password);
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      base::UTF16ToUTF8(existing_password.sender_email));
  SetPasswordValueInInvitation(kNewPassword, invitation);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  // The password value should have been updated to kNewPassword.
  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(GetInvitationOrigin(invitation)),
              ElementsAre(AllOf(
                  Field(&PasswordForm::username_value, kUsername),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, Eq(kNewPassword))),
                  Field(&PasswordForm::type,
                        PasswordForm::Type::kReceivedViaSharing))));
}

TEST_F(PasswordReceiverServiceImplTest, ShouldAddAllCredentialsInInvitation) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  // Add another origin to the same invitation.
  sync_pb::PasswordSharingInvitationData::PasswordGroupElementData*
      element_data = invitation.mutable_client_only_unencrypted_data()
                         ->mutable_password_group_data()
                         ->add_element_data();
  element_data->set_origin(std::string(kPslMatchUrl));
  element_data->set_signon_realm(std::string(kPslMatchUrl));

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  // Both origins in the invitation using the modern format should have been
  // added to the store. The one in the legacy format should be ignored.
  EXPECT_EQ(GetAllLoginsSync(&expected_password_store_for_syncing()).size(),
            2U);

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(std::string(kUrl)));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(std::string(kUrl)),
              ElementsAre(AllOf(
                  Field(&PasswordForm::signon_realm, std::string(kUrl)),
                  Field(&PasswordForm::username_value, kUsername),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, Eq(kPassword))))));

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(kPslMatchUrl));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(std::string(kPslMatchUrl)),
              ElementsAre(AllOf(
                  Field(&PasswordForm::signon_realm, std::string(kPslMatchUrl)),
                  Field(&PasswordForm::username_value, kUsername),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, Eq(kPassword))))));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      2);
}

TEST_F(PasswordReceiverServiceImplTest, ShouldIgnoreInvalidPasswordForm) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.password_value.clear();

  password_receiver_service()->ProcessIncomingSharingInvitation(
      PasswordFormToIncomingSharingInvitation(existing_password));
  RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
              IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvalidInvitation,
      1);
}

TEST_F(PasswordReceiverServiceImplTest, ShouldIgnoreGroupedCredentials) {
  base::HistogramTester histogram_tester;
  PasswordForm existing_password = CreatePasswordForm();
  existing_password.scheme = PasswordForm::Scheme::kHtml;
  existing_password.url = GURL(kGroupedMatchUrl);
  existing_password.signon_realm = existing_password.url.spec();
  existing_password.in_store = PasswordForm::Store::kProfileStore;
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  PasswordForm shared_form = CreatePasswordForm();
  PasswordFormDigest digest = PasswordFormDigest(shared_form);
  SetupAffiliatedAndGroupedRealms(digest, {std::string(kUrl)},
                                  {std::string(kGroupedMatchUrl)});
  // Simulate an incoming invitation for the same stored passwords.
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      PasswordFormToIncomingSharingInvitation(shared_form);
  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  RunUntilIdle();

  // The store should contain the `existing_password` and the
  // incoming invitation is ignored.
  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreInvitationWithMismatchedOriginAndSignonRealm) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();

  invitation.mutable_client_only_unencrypted_data()
      ->mutable_password_group_data()
      ->mutable_element_data(0)
      ->set_signon_realm("https://malicious.com/");

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);

  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
              IsEmpty());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvalidInvitation,
      1);
}

struct IconUrlTestCase {
  std::string test_name;
  std::string input_url;
  std::string expected_url;
};

class PasswordReceiverServiceImplIconUrlTest
    : public PasswordReceiverServiceImplTest,
      public testing::WithParamInterface<IconUrlTestCase> {};

TEST_P(PasswordReceiverServiceImplIconUrlTest, ProcessInvitation) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();

  invitation.mutable_client_only_unencrypted_data()
      ->mutable_password_group_data()
      ->mutable_element_data(0)
      ->set_avatar_url(GetParam().input_url);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(GetInvitationOrigin(invitation)));
  EXPECT_THAT(
      GetAllLoginsSync(&expected_password_store_for_syncing())
          .at(GetInvitationOrigin(invitation)),
      ElementsAre(AllOf(
          Field(&PasswordForm::signon_realm, kUrl),
          Field(&PasswordForm::username_value, kUsername),
          Field(&PasswordForm::password_value,
                Property(&PasswordString::value, Eq(kPassword))),
          Field(&PasswordForm::icon_url, GURL(GetParam().expected_url)))));

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordReceiverServiceImplIconUrlTest,
    testing::Values(
        IconUrlTestCase{.test_name = "AcceptSameOrigin",
                        .input_url = "https://www.test.com/favicon.ico",
                        .expected_url = "https://www.test.com/favicon.ico"},
        IconUrlTestCase{.test_name = "ClearCrossOrigin",
                        .input_url = "https://attacker-beacon.test/track.png",
                        .expected_url = ""},
        IconUrlTestCase{.test_name = "ClearInvalid",
                        .input_url = "javascript:alert(1)",
                        .expected_url = ""},
        IconUrlTestCase{
            .test_name = "ClearOversized",
            .input_url = "https://www.test.com/" + std::string(2048, 'a'),
            .expected_url = ""}),
    [](const testing::TestParamInfo<IconUrlTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(PasswordReceiverServiceImplTest, ShouldAcceptValidAndroidCredential) {
  constexpr char kAndroidOrigin[] =
      "android://hash_value@com.example.android.app";
  constexpr char kAndroidSignonRealm[] =
      "android://hash_value@com.example.android.app/";
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  auto* element = invitation.mutable_client_only_unencrypted_data()
                      ->mutable_password_group_data()
                      ->mutable_element_data(0);
  element->set_origin(kAndroidOrigin);
  element->set_signon_realm(kAndroidSignonRealm);
  element->set_scheme(static_cast<int>(PasswordForm::Scheme::kHtml));

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(kAndroidSignonRealm));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(kAndroidSignonRealm),
              ElementsAre(AllOf(
                  Field(&PasswordForm::signon_realm, kAndroidSignonRealm),
                  Field(&PasswordForm::url, GURL(kAndroidOrigin)),
                  Field(&PasswordForm::scheme, PasswordForm::Scheme::kHtml))));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptHttpBasicCredentialWithMatchingOrigin) {
  constexpr char kBasicSignonRealm[] = "https://www.test.com/ProtectedRealm";
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  auto* element = invitation.mutable_client_only_unencrypted_data()
                      ->mutable_password_group_data()
                      ->mutable_element_data(0);
  element->set_scheme(static_cast<int>(PasswordForm::Scheme::kBasic));
  element->set_origin("https://www.test.com/login");
  element->set_signon_realm(kBasicSignonRealm);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  ASSERT_TRUE(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .contains(kBasicSignonRealm));
  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing())
                  .at(kBasicSignonRealm),
              ElementsAre(AllOf(
                  Field(&PasswordForm::signon_realm, kBasicSignonRealm),
                  Field(&PasswordForm::scheme, PasswordForm::Scheme::kBasic))));
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptEmptySenderProfileImageUrl) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  invitation.mutable_sender_info()
      ->mutable_user_display_info()
      ->clear_profile_image_url();

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  EXPECT_EQ(GetAllLoginsSync(&expected_password_store_for_syncing()).size(),
            1U);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);
}

struct InvalidOriginRealmTestCase {
  std::string test_name;
  int scheme;
  std::string origin;
  std::string signon_realm;
};

class PasswordReceiverServiceImplInvalidOriginRealmTest
    : public PasswordReceiverServiceImplTest,
      public testing::WithParamInterface<InvalidOriginRealmTestCase> {};

TEST_P(PasswordReceiverServiceImplInvalidOriginRealmTest, RejectsInvitation) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  auto* element = invitation.mutable_client_only_unencrypted_data()
                      ->mutable_password_group_data()
                      ->mutable_element_data(0);
  element->set_scheme(GetParam().scheme);
  element->set_origin(GetParam().origin);
  element->set_signon_realm(GetParam().signon_realm);

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
              IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvalidInvitation,
      1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordReceiverServiceImplInvalidOriginRealmTest,
    testing::Values(
        InvalidOriginRealmTestCase{
            .test_name = "JavascriptScheme",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "javascript:void(0)",
            .signon_realm = "https://www.test.com/"},
        InvalidOriginRealmTestCase{
            .test_name = "DataScheme",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "data:text/html,test",
            .signon_realm = "data:text/html,test"},
        InvalidOriginRealmTestCase{
            .test_name = "FileScheme",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "file:///etc/hosts",
            .signon_realm = "file:///etc/hosts"},
        InvalidOriginRealmTestCase{
            .test_name = "ChromeScheme",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "chrome://settings/",
            .signon_realm = "chrome://settings/"},
        InvalidOriginRealmTestCase{
            .test_name = "BasicSchemeMismatchedSignonRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kBasic),
            .origin = "https://www.test.com/login",
            .signon_realm = "https://other.test/realm"},
        InvalidOriginRealmTestCase{
            .test_name = "DigestSchemeMismatchedSignonRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kDigest),
            .origin = "https://www.test.com/login",
            .signon_realm = "https://other.test/realm"},
        InvalidOriginRealmTestCase{
            .test_name = "HttpOriginWithInvalidSignonRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kBasic),
            .origin = "https://www.test.com/",
            .signon_realm = "not-a-valid-url"},
        InvalidOriginRealmTestCase{
            .test_name = "AndroidOriginMismatchedAndroidRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "android://hash_one@com.example.one/",
            .signon_realm = "android://hash_two@com.example.two/"},
        InvalidOriginRealmTestCase{
            .test_name = "AndroidOriginWithHttpsRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "android://hash_one@com.example.one/",
            .signon_realm = "https://www.test.com/"},
        InvalidOriginRealmTestCase{
            .test_name = "HttpsOriginWithAndroidRealm",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "https://www.test.com/",
            .signon_realm = "android://hash_one@com.example.one/"},
        InvalidOriginRealmTestCase{
            .test_name = "AndroidOriginWithNonHtmlScheme",
            .scheme = static_cast<int>(PasswordForm::Scheme::kBasic),
            .origin = "android://hash_one@com.example.one/",
            .signon_realm = "android://hash_one@com.example.one/"},
        InvalidOriginRealmTestCase{
            .test_name = "MalformedAndroidOrigin",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "android://missing_package",
            .signon_realm = "android://missing_package"},
        InvalidOriginRealmTestCase{
            .test_name = "OversizedOrigin",
            .scheme = static_cast<int>(PasswordForm::Scheme::kHtml),
            .origin = "https://www.test.com/" + std::string(2048, 'a'),
            .signon_realm = "https://www.test.com/"}),
    [](const testing::TestParamInfo<InvalidOriginRealmTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreInvitationWithInvalidSenderProfileImageUrl) {
  for (const std::string& invalid_url : std::vector<std::string>{
           "javascript:void(0)", "data:image/png;base64,AAAA",
           "file:///tmp/avatar.png", "chrome://settings/", "not-a-url",
           "https://sender.com/" + std::string(2048, 'a')}) {
    SCOPED_TRACE(invalid_url);
    base::HistogramTester histogram_tester;
    sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
        CreateIncomingSharingInvitation();
    invitation.mutable_sender_info()
        ->mutable_user_display_info()
        ->set_profile_image_url(invalid_url);

    password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
    RunUntilIdle();

    EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
                IsEmpty());
    histogram_tester.ExpectUniqueSample(
        "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
        metrics_util::ProcessIncomingPasswordSharingInvitationResult::
            kInvalidInvitation,
        1);
  }
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreInvitationWithInvalidSchemeValue) {
  for (int invalid_scheme : {-1, 5, 999}) {
    SCOPED_TRACE(invalid_scheme);
    base::HistogramTester histogram_tester;
    sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
        CreateIncomingSharingInvitation();
    invitation.mutable_client_only_unencrypted_data()
        ->mutable_password_group_data()
        ->mutable_element_data(0)
        ->set_scheme(invalid_scheme);

    password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
    RunUntilIdle();

    EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
                IsEmpty());
    histogram_tester.ExpectUniqueSample(
        "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
        metrics_util::ProcessIncomingPasswordSharingInvitationResult::
            kInvalidInvitation,
        1);
  }
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreInvitationWithOversizedSenderEmail) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  invitation.mutable_sender_info()->mutable_user_display_info()->set_email(
      std::string(1025, 'a') + "@example.com");

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
              IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvalidInvitation,
      1);
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldAcceptInvitationAtMaxElementCount) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  auto* group_data = invitation.mutable_client_only_unencrypted_data()
                         ->mutable_password_group_data();
  group_data->clear_element_data();
  for (size_t i = 0; i < kMaxSharedCredentialsPerInvitation; ++i) {
    auto* element = group_data->add_element_data();
    std::string url = "https://site" + base::NumberToString(i) + ".test/";
    element->set_origin(url);
    element->set_signon_realm(url);
  }

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  EXPECT_EQ(GetAllLoginsSync(&expected_password_store_for_syncing()).size(),
            kMaxSharedCredentialsPerInvitation);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      static_cast<int>(kMaxSharedCredentialsPerInvitation));
}

TEST_F(PasswordReceiverServiceImplTest,
       ShouldIgnoreInvitationExceedingMaxElementCount) {
  base::HistogramTester histogram_tester;
  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  auto* group_data = invitation.mutable_client_only_unencrypted_data()
                         ->mutable_password_group_data();
  group_data->clear_element_data();
  for (size_t i = 0; i <= kMaxSharedCredentialsPerInvitation; ++i) {
    auto* element = group_data->add_element_data();
    std::string url = "https://site" + base::NumberToString(i) + ".test/";
    element->set_origin(url);
    element->set_signon_realm(url);
  }

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  RunUntilIdle();

  EXPECT_THAT(GetAllLoginsSync(&expected_password_store_for_syncing()),
              IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvalidInvitation,
      1);
}

// Regression test for crbug.com/593455483: destroying
// `PasswordReceiverServiceImpl` during profile shutdown while an incoming
// sharing invitation's `PasswordStore::AddLogin()` is in flight must not crash.
TEST_F(PasswordReceiverServiceImplTest, DestroyedWhileAddLoginInFlight) {
  // Let `PasswordStore::Init()` settle so `AddLogin()` posts directly to the
  // backend instead of queuing in `post_init_callback_`.
  RunUntilIdle();

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter write_queued_waiter(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult");

  password_receiver_service()->ProcessIncomingSharingInvitation(
      CreateIncomingSharingInvitation());
  // `OnGetPasswordStoreResultsOrErrorFrom()` records the histogram right before
  // calling `AddLogin()`, so waiting for that sample stops after `AddLogin()`
  // is queued and before its reply executes.
  write_queued_waiter.Wait();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kInvitationAutoApproved,
      1);

  DestroyServicesLikeProfileShutdown();

  // Pump remaining tasks. The pending `AddLogin()` reply must safely cancel
  // instead of unwrapping a dangling task pointer or invoking a callback on
  // the destroyed service.
  RunUntilIdle();
}

// Regression test for crbug.com/593455483 via the `UpdateLogin()` path when
// auto-approving shared password updates from the same sender.
TEST_F(PasswordReceiverServiceImplTest, DestroyedWhileUpdateLoginInFlight) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kAutoApproveSharedPasswordUpdatesFromSameSender);

  PasswordForm existing_password = CreatePasswordForm();
  existing_password.type = PasswordForm::Type::kReceivedViaSharing;
  existing_password.sender_email = kSenderEmail;
  AddLoginAndWait(existing_password, expected_password_store_for_syncing());

  sync_pb::IncomingPasswordSharingInvitationSpecifics invitation =
      CreateIncomingSharingInvitation();
  SetPasswordValueInInvitation(u"updated_password", invitation);

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter write_queued_waiter(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult");

  password_receiver_service()->ProcessIncomingSharingInvitation(invitation);
  write_queued_waiter.Wait();

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ProcessIncomingPasswordSharingInvitationResult",
      metrics_util::ProcessIncomingPasswordSharingInvitationResult::
          kSharedCredentialsExistWithSameSenderAndDifferentPassword,
      1);

  DestroyServicesLikeProfileShutdown();

  RunUntilIdle();
}

}  // namespace password_manager
