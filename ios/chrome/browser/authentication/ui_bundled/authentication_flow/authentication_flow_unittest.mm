// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow.h"

#import <Foundation/Foundation.h>

#import <memory>

#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/policy/core/browser/signin/profile_separation_policies.h"
#import "components/policy/core/common/mock_configuration_policy_provider.h"
#import "components/policy/core/common/policy_map.h"
#import "components/policy/core/common/policy_types.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/signin/public/browser/account_switching_promo_prefs.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "components/test/ios/test_utils.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/change_profile_commands.h"
#import "ios/chrome/app/change_profile_continuation.h"
#import "ios/chrome/browser/authentication/enterprise/public/managed_profile_creation_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_in_profile.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_in_profile_performer.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_in_profile_performer_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_performer.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_performer_base.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_performer_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/test_authentication_flow_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_ui_util.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/policy/model/enterprise_policy_test_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

NSString* const kFakeDMToken = @"fake_dm_token";
NSString* const kFakeClientID = @"fake_client_id";
NSString* const kFakeUserAffiliationID = @"fake_user_affiliation_id";

class AuthenticationFlowTest : public PlatformTest {
 protected:
  AuthenticationFlowTest() = default;

  void SetUp() override {
    PlatformTest::SetUp();

    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(CreateProfileBuilder());
    personal_browser_ = std::make_unique<TestBrowser>(personal_profile_.get());

    identity1_ = [FakeSystemIdentity fakeIdentity1];
    fake_system_identity_manager()->AddIdentity(identity1_);
    identity2_ = [FakeSystemIdentity fakeIdentity2];
    fake_system_identity_manager()->AddIdentity(identity2_);

    // Force explicit instantiation of the AuthenticationService, to ensure
    // accounts get synced over to IdentityManager.
    std::ignore =
        AuthenticationServiceFactory::GetForProfile(personal_profile_.get());

    // Do not use `AddManagedProfileWithBuilder()` here: these tests exercise
    // the initial sign-in flow before the managed profiles are signed in and
    // marked fully initialized.
    managed_identity1_ = [FakeSystemIdentity fakeManagedIdentity];
    fake_system_identity_manager()->AddIdentity(managed_identity1_);
    managed_profile1_ = profile_manager_.AddManagedProfileForGaiaIDWithBuilder(
        managed_identity1_.gaiaId, CreateProfileBuilder());
    managed_browser1_ = std::make_unique<TestBrowser>(managed_profile1_.get());
    managed_identity2_ = [FakeSystemIdentity identityWithEmail:@"bar@foo.com"];
    fake_system_identity_manager()->AddIdentity(managed_identity2_);
    managed_profile2_ = profile_manager_.AddManagedProfileForGaiaIDWithBuilder(
        managed_identity2_.gaiaId, CreateProfileBuilder());
    managed_browser2_ = std::make_unique<TestBrowser>(managed_profile2_.get());

    run_loop_ = std::make_unique<base::RunLoop>();
  }

  void TearDown() override {
    PlatformTest::TearDown();
    EXPECT_OCMOCK_VERIFY((id)view_controller_mock_);
    EXPECT_OCMOCK_VERIFY((id)in_profile_performer_mock_);
    EXPECT_OCMOCK_VERIFY((id)performer_mock_);
  }

  TestProfileIOS::Builder CreateProfileBuilder() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    return builder;
  }

  // Switches the primary account of the personal profile from `identity1_` to
  // `identity2_` through the authentication flow, and checks that the switch
  // succeeded.
  void SwitchFromIdentity1ToIdentity2() {
    CreateAuthenticationFlow(PostSignInActionSet(), identity2_,
                             signin_metrics::AccessPoint::kStartPage,
                             /*shouldHandOverToFlowInProfile=*/YES);

    syncer::SyncService* sync_service =
        SyncServiceFactory::GetForProfile(personal_profile_.get());
    OCMExpect([performer_mock_ fetchUnsyncedDataWithSyncService:sync_service])
        .andDo(^(NSInvocation*) {
          [authentication_flow_
                            authenticationFlowPerformer:performer_mock_
              didFetchUnsyncedDataWithUnsyncedDataTypes:syncer::DataTypeSet()];
        });
    OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                      forIdentity:identity2_])
        .andDo(^(NSInvocation*) {
          [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                      didFetchManagedStatus:nil];
        });
    OCMExpect([in_profile_performer_mock_
                  signOutForAccountSwitchWithProfile:personal_profile_.get()])
        .andDo(^(NSInvocation*) {
          SignOutPersonalProfile();
        });
    OCMExpect([in_profile_performer_mock_
        signInIdentity:identity2_
         atAccessPoint:signin_metrics::AccessPoint::kStartPage
        currentProfile:personal_profile_.get()]);

    [authentication_flow_ startSignIn];
    CheckSignInCompletion(/*expected_signed_in=*/true);
  }

  // Creates a new AuthenticationFlow with default values for fields that are
  // not directly useful.
  void CreateAuthenticationFlow(PostSignInActionSet postSignInActions,
                                id<SystemIdentity> identity,
                                signin_metrics::AccessPoint accessPoint,
                                BOOL shouldHandOverToFlowInProfile) {
    view_controller_mock_ = OCMClassMock([UIViewController class]);
    CHECK(!authentication_flow_);
    authentication_flow_ =
        [[AuthenticationFlow alloc] initWithBrowser:personal_browser_.get()
                                           identity:identity
                                        accessPoint:accessPoint
                               precedingHistorySync:NO
                                  postSignInActions:postSignInActions
                           presentingViewController:view_controller_mock_
                                         anchorView:nil
                                         anchorRect:CGRectNull];
    in_profile_performer_mock_ =
        OCMStrictClassMock([AuthenticationFlowInProfilePerformer class]);
    if (performer_mock_) {
      EXPECT_OCMOCK_VERIFY((id)performer_mock_);
      [(id)performer_mock_ stopMocking];
    }
    performer_mock_ = OCMStrictClassMock([AuthenticationFlowPerformer class]);

    // Once AuthenticationFlow is started, it'll create its performer. Replace
    // it with a mock.
    OCMExpect([(id)performer_mock_ alloc]).andReturn(performer_mock_);
    OCMExpect([performer_mock_ initWithDelegate:[OCMArg any]
                           changeProfileHandler:[OCMArg any]])
        .andReturn(performer_mock_);
    AuthenticationFlow* authentication_flow = authentication_flow_;
    AuthenticationFlowPerformer* performer_mock = performer_mock_;
    signin::Tribool can_sign_in_to_chrome_capability =
        can_sign_in_to_chrome_capability_;
    OCMExpect(
        [performer_mock_
            fetchCanSignInToChromeCapability:[OCMArg any]
                                     profile:(ProfileIOS*)[OCMArg anyPointer]])
        .andDo(^(NSInvocation*) {
          [authentication_flow authenticationFlowPerformer:performer_mock
                       didFetchCanSignInToChromeCapability:
                           can_sign_in_to_chrome_capability];
        });
    if (shouldHandOverToFlowInProfile) {
      // Once the flow progresses into AuthenticationFlowInProfile, that class
      // creates its own performer. For simplicity, reuse the same mock object
      // here. Also capture a reference to the AuthenticationFlowInProfile, so
      // the mock can call back into it.
      OCMExpect([(id)in_profile_performer_mock_ alloc])
          .andReturn(in_profile_performer_mock_);
      OCMExpect(
          [in_profile_performer_mock_
              initWithInProfileDelegate:AssignValueToVariable(
                                            authentication_flow_in_profile_)
                   changeProfileHandler:[OCMArg any]])
          .andReturn(in_profile_performer_mock_);
    }

    signin_ui::SigninCompletionCallback sign_in_completion = ^(
        signin_ui::CancelationReason cancelationReason) {
      cancelation_reason_ = cancelationReason;
      run_loop_->Quit();
      switch (cancelationReason) {
        case signin_ui::CancelationReason::kNotCanceled:
          signin_result_ = signin::Tribool::kTrue;
          break;
        case signin_ui::CancelationReason::kUserCanceled:
        case signin_ui::CancelationReason::kAgeMismatchCanceled:
        case signin_ui::CancelationReason::kAgeMismatchCanceledStaySignedOut:
        case signin_ui::CancelationReason::kFailed:
        case signin_ui::CancelationReason::kSignInNotAllowed:
          signin_result_ = signin::Tribool::kFalse;
          break;
      }
      authentication_flow_ = nil;
    };
    // Runs the sign_in_completion with Success and the closure.
    ChangeProfileContinuationProvider continuation_provider =
        base::BindRepeating(
            [](signin_ui::SigninCompletionCallback sign_in_completion) {
              ChangeProfileContinuation continuation = base::BindOnce(
                  [](signin_ui::SigninCompletionCallback sign_in_completion,
                     SceneState* sceneState, base::OnceClosure closure) {
                    sign_in_completion(
                        signin_ui::CancelationReason::kNotCanceled);
                    std::move(closure).Run();
                  },
                  sign_in_completion);
              return continuation;
            },
            sign_in_completion);

    // Each mock expect its methods to be called at most once.
    test_authentication_flow_delegate_ = [[TestAuthenticationFlowDelegate alloc]
         initWithSigninCompletionCallback:sign_in_completion
        changeProfileContinuationProvider:continuation_provider];
    authentication_flow_.delegate = test_authentication_flow_delegate_;
  }

  // Checks if the AuthenticationFlow operation has completed, and whether it
  // was successful.
  void CheckSignInCompletion(bool expected_signed_in) {
    run_loop_->Run();

    const signin::Tribool expected_signin_result =
        expected_signed_in ? signin::Tribool::kTrue : signin::Tribool::kFalse;

    EXPECT_EQ(expected_signin_result, signin_result_);
  }

  // Returns the hosted domain from `email`, or nil if this email address
  // doesn't belong to a hosted domain.
  NSString* GetHostedDomainFromEmail(NSString* email) const {
    NSArray* matches =
        [[NSRegularExpression regularExpressionWithPattern:@"^\\w+@([a-z.]+)$"
                                                   options:0
                                                     error:nil]
            matchesInString:email
                    options:0
                      range:NSMakeRange(0, email.length)];
    CHECK_EQ(1u, matches.count);
    NSString* domain = [email substringWithRange:[matches[0] rangeAtIndex:1]];
    return [domain isEqualToString:@"gmail.com"] ? nil : domain;
  }

  // Signs in successfully as `identity`, and checks that all the intermediary
  // steps run. This always starts the signin flow in the personal profile, but
  // may involve a "switch" to a different profile (in these tests, no actual
  // "profile switch" happens, but the second part of the flow may happen in a
  // different profile).
  void SignIn(id<SystemIdentity> identity,
              signin_metrics::AccessPoint access_point,
              bool adds_history_screen_post_profile_switch = true) {
    signin_result_ = signin::Tribool::kUnknown;

    // Can't use a RunLoop multiple times, create a new one.
    run_loop_ = std::make_unique<base::RunLoop>();

    CreateAuthenticationFlow(PostSignInActionSet(), identity, access_point,
                             /*shouldHandOverToFlowInProfile=*/YES);

    NSString* hosted_domain = GetHostedDomainFromEmail(identity.userEmail);
    const bool should_switch_profile = hosted_domain.length;

    PostSignInActionSet postSignInActions;
    if (should_switch_profile && adds_history_screen_post_profile_switch) {
      postSignInActions.Put(
          PostSignInAction::kShowHistorySyncScreenAfterProfileSwitch);
    }
    auto fetchManagedStatusCallback = ^(NSInvocation*) {
      [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                  didFetchManagedStatus:hosted_domain];
    };
    OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                      forIdentity:identity])
        .andDo(fetchManagedStatusCallback);

    ProfileIOS* final_profile = personal_profile_;
    Browser* final_browser = personal_browser_.get();
    if (identity == managed_identity1_) {
      final_profile = managed_profile1_;
      final_browser = managed_browser1_.get();
    } else if (identity == managed_identity2_) {
      final_profile = managed_profile2_;
      final_browser = managed_browser2_.get();
    }

    if (hosted_domain.length) {
      OCMStub([performer_mock_
                  fetchProfileSeparationPolicies:personal_profile_.get()
                                     forIdentity:identity])
          .andDo(^(NSInvocation*) {
            [authentication_flow_
                      authenticationFlowPerformer:performer_mock_
                didFetchProfileSeparationPolicies:policy::ALWAYS_SEPARATE];
          });

      auto showManagedConfirmationForHostedDomainCallback = ^(NSInvocation*) {
        managed_confirmation_dialog_shown_count_++;
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
            didAcceptManagedConfirmationWithBrowsingDataSeparate:YES];
      };
      OCMStub([performer_mock_
                  showManagedConfirmationForHostedDomain:hosted_domain
                                                identity:identity
                                          viewController:view_controller_mock_
                                                 browser:personal_browser_.get()
                              managedProfileCreationMode:
                                  signin::ManagedAccountSigninMode::
                                      kForceSeparateProfileDataByPolicy])
          .andDo(showManagedConfirmationForHostedDomainCallback);

      OCMStub([performer_mock_ confirmChangeProfile:[OCMArg any]
                                        forIdentity:identity])
          .andDo(^(NSInvocation* invocation) {
            __unsafe_unretained void (^confirmChangeProfile)(void (^)(BOOL));
            [invocation getArgument:&confirmChangeProfile atIndex:2];
            if (confirmChangeProfile) {
              confirmChangeProfile(^(BOOL proceed) {
                [authentication_flow_
                          authenticationFlowPerformer:performer_mock_
                    didConfirmChangeProfileCanProceed:proceed];
              });
            } else {
              [authentication_flow_ authenticationFlowPerformer:performer_mock_
                              didConfirmChangeProfileCanProceed:YES];
            }
          });

      __block ChangeProfileContinuation continuation;
      auto switchToProfileWithIdentityCallback = ^(NSInvocation*) {
        base::OnceClosure completion = base::BindOnce(
            [](Browser* final_browser, ChangeProfileContinuation continuation) {
              CHECK(continuation);
              // TODO
              std::move(continuation)
                  .Run(final_browser->GetSceneState(), base::DoNothing());
            },
            final_browser, std::move(continuation));
        [authentication_flow_
                    authenticationFlowPerformerBase:performer_mock_
            didSwitchToProfileWithNewProfileBrowser:final_browser
                                         completion:std::move(completion)];
      };
      __block ReadyForProfileSwitchingCompletion switchingReadyCompletion =
          base::BindOnce(
              [](ChangeProfileContinuation* continuation,
                 ChangeProfileContinuation continuation_from_delegate) {
                *continuation = std::move(continuation_from_delegate);
              },
              &continuation);
      id delegateChecker = [OCMArg
          checkWithBlock:^(id<AuthenticationFlowDelegate> request_helper) {
            CHECK(request_helper);
            [request_helper
                authenticationFlowWillSwitchProfileWithReadyCompletion:
                    std::move(switchingReadyCompletion)];
            return true;
          }];
      OCMExpect(
          [performer_mock_
              switchToProfileWithIdentity:identity
                               sceneState:personal_browser_->GetSceneState()
                                   reason:ChangeProfileReason::
                                              kManagedAccountSignIn
                                 delegate:delegateChecker
                        postSignInActions:postSignInActions
                              accessPoint:access_point])
          .andDo(switchToProfileWithIdentityCallback);
      auto registerUserPolicyCallback = ^(NSInvocation*) {
        [authentication_flow_in_profile_
            didRegisterForUserPolicyWithDMToken:kFakeDMToken
                                       clientID:kFakeClientID
                             userAffiliationIDs:@[ kFakeUserAffiliationID ]];
      };
      OCMExpect([in_profile_performer_mock_ registerUserPolicy:final_profile
                                                   forIdentity:identity])
          .andDo(registerUserPolicyCallback);
      OCMExpect([in_profile_performer_mock_
             fetchUserPolicy:final_profile
                 withDmToken:kFakeDMToken
                    clientID:kFakeClientID
          userAffiliationIDs:@[ kFakeUserAffiliationID ]
                    identity:identity]);
    }

    // If switching (to a managed profile), there's no explicit call to sign in,
    // since AuthenticationService does it internally.
    if (!should_switch_profile) {
      OCMExpect([in_profile_performer_mock_
          signInIdentity:identity
           atAccessPoint:access_point
          currentProfile:personal_profile_.get()]);
    }

    [authentication_flow_ startSignIn];
    // The completion block should not be called synchronously.
    EXPECT_EQ(signin::Tribool::kUnknown, signin_result_);
    CheckSignInCompletion(/*expected_signed_in=*/true);
  }

  void SignOutPersonalProfile() {
    AuthenticationService* authentication_service =
        AuthenticationServiceFactory::GetForProfile(personal_profile_.get());
    authentication_service->SignOut(
        signin_metrics::ProfileSignout::kSignoutForAccountSwitching);
  }

  FakeSystemIdentityManager* fake_system_identity_manager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> personal_profile_;
  std::unique_ptr<Browser> personal_browser_;
  raw_ptr<TestProfileIOS> managed_profile1_;
  std::unique_ptr<Browser> managed_browser1_;
  raw_ptr<TestProfileIOS> managed_profile2_;
  std::unique_ptr<Browser> managed_browser2_;
  id<SystemIdentity> identity1_ = nil;
  id<SystemIdentity> identity2_ = nil;
  id<SystemIdentity> managed_identity1_ = nil;
  id<SystemIdentity> managed_identity2_ = nil;
  AuthenticationFlow* authentication_flow_ = nil;
  TestAuthenticationFlowDelegate* test_authentication_flow_delegate_ = nil;
  AuthenticationFlowInProfile<AuthenticationFlowInProfilePerformerDelegate>*
      authentication_flow_in_profile_ = nil;
  AuthenticationFlowInProfilePerformer* in_profile_performer_mock_ = nil;
  AuthenticationFlowPerformer* performer_mock_ = nil;
  UIViewController* view_controller_mock_;
  // Used to verify histogram logging.
  base::HistogramTester histogram_tester_;

  // Capability result returned by default during tests.
  signin::Tribool can_sign_in_to_chrome_capability_ = signin::Tribool::kTrue;

  // Number of times the management confirmation dialog has been displayed.
  int managed_confirmation_dialog_shown_count_ = 0;

  // Used to wait for sign-in workflow to complete.
  std::unique_ptr<base::RunLoop> run_loop_;
  signin::Tribool signin_result_ = signin::Tribool::kUnknown;
  signin_ui::CancelationReason cancelation_reason_ =
      signin_ui::CancelationReason::kNotCanceled;
};

// Tests a Sign In of a normal account on the same profile.
TEST_F(AuthenticationFlowTest, TestSignInSimple) {
  SignIn(identity1_, signin_metrics::AccessPoint::kStartPage);

  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountType.SigninConsent",
      signin_metrics::SigninAccountType::kRegular, 1);
}

// Tests the fetch managed status failure case.
TEST_F(AuthenticationFlowTest, TestFailFetchManagedStatus) {
  CreateAuthenticationFlow(PostSignInActionSet(), identity1_,
                           signin_metrics::AccessPoint::kStartPage,
                           /*shouldHandOverToFlowInProfile=*/NO);

  NSError* error = [NSError errorWithDomain:@"foo" code:0 userInfo:nil];
  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity1_])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                didFailFetchManagedStatus:error];
      });

  OCMExpect([performer_mock_ showAuthenticationError:[OCMArg any]
                                      withCompletion:[OCMArg any]
                                      viewController:view_controller_mock_
                                             browser:personal_browser_.get()])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained ProceduralBlock completionBlock;
        [invocation getArgument:&completionBlock atIndex:3];
        completionBlock();
      });
  [authentication_flow_ startSignIn];

  CheckSignInCompletion(/*expected_signed_in=*/false);
  histogram_tester_.ExpectTotalCount("Signin.AccountType.SigninConsent", 0);
}

// Tests that when signed in only with a managed account, the managed account
// confirmation dialog is shown.
TEST_F(AuthenticationFlowTest,
       TestShowManagedConfirmationForSigninConsentLevel) {
  SignIn(managed_identity1_, signin_metrics::AccessPoint::kSettings);
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountType.SigninConsent",
      signin_metrics::SigninAccountType::kManaged, 1);
  EXPECT_EQ(1, managed_confirmation_dialog_shown_count_);
}

// Tests that when the browser is already managed at the machine level, the
// management confirmation dialog is still shown and the user policies are
// fetched.
TEST_F(AuthenticationFlowTest,
       TestSkipManagedConfirmationWhenAlreadyManagedAtMachineLevel) {
  // Set a machine level policy.
  base::ScopedTempDir state_directory;
  ASSERT_TRUE(state_directory.CreateUniqueTempDir());
  EnterprisePolicyTestHelper enterprise_policy_helper(
      state_directory.GetPath());
  policy::PolicyMap map;
  map.Set("test-policy", policy::POLICY_LEVEL_MANDATORY,
          policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
          base::Value("hello"), nullptr);
  enterprise_policy_helper.GetPolicyProvider()->UpdateChromePolicy(map);

  SignIn(managed_identity1_, signin_metrics::AccessPoint::kSettings);
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccountType.SigninConsent",
      signin_metrics::SigninAccountType::kManaged, 1);
  // Since the signin involves a profile switch, the management confirmation
  // dialog should still be shown.
  EXPECT_EQ(1, managed_confirmation_dialog_shown_count_);
}

// Tests that the managed confirmation dialog is only show once per account,
// when signing in from the Account Menu.
TEST_F(AuthenticationFlowTest, TestShowManagedConfirmationOnlyOnce) {
  // First signin, show the dialog.
  SignIn(managed_identity1_,
         signin_metrics::AccessPoint::kAccountMenuSwitchAccount);
  EXPECT_EQ(1, managed_confirmation_dialog_shown_count_);

  // Second signin from the account menu, don't show the dialog.
  SignOutPersonalProfile();
  SignIn(managed_identity1_,
         signin_metrics::AccessPoint::kAccountMenuSwitchAccount,
         /*adds_history_screen_post_profile_switch=*/false);
  EXPECT_EQ(1, managed_confirmation_dialog_shown_count_);

  // Signin from a different UI surface, show the dialog again.
  SignOutPersonalProfile();
  SignIn(managed_identity1_, signin_metrics::AccessPoint::kSettings,
         /*adds_history_screen_post_profile_switch=*/false);
  EXPECT_EQ(1, managed_confirmation_dialog_shown_count_);

  // Signin with a different account, show the dialog again.
  SignOutPersonalProfile();
  SignIn(managed_identity2_,
         signin_metrics::AccessPoint::kAccountMenuSwitchAccount);
  EXPECT_EQ(2, managed_confirmation_dialog_shown_count_);
}

TEST_F(AuthenticationFlowTest, TestDontShowUnsyncedDataConfirmation) {
  // Another account is already signed in.
  AuthenticationServiceFactory::GetForProfile(personal_profile_.get())
      ->SignIn(identity1_, signin_metrics::AccessPoint::kStartPage);

  // Without signing out first, start signing in with a different identity. This
  // should trigger the check for unsynced data.
  CreateAuthenticationFlow(PostSignInActionSet(), identity2_,
                           signin_metrics::AccessPoint::kStartPage,
                           /*shouldHandOverToFlowInProfile=*/NO);

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(personal_profile_.get());
  OCMExpect([performer_mock_ fetchUnsyncedDataWithSyncService:sync_service])
      .andDo(^(NSInvocation*) {
        [authentication_flow_
                          authenticationFlowPerformer:performer_mock_
            didFetchUnsyncedDataWithUnsyncedDataTypes:syncer::DataTypeSet()];
      });
  // There is no unsynced data in this case, so no confirmation should be
  // shown - the next step is fetching the managed status.
  // Don't bother continuing the flow beyond that step for this test.
  OCMExpect([performer_mock_ interrupt]);
  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity2_])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ interrupt];
      });

  [authentication_flow_ startSignIn];
  run_loop_->Run();
}

TEST_F(AuthenticationFlowTest, TestShowUnsyncedDataConfirmation) {
  // Another account is already signed in.
  AuthenticationServiceFactory::GetForProfile(personal_profile_.get())
      ->SignIn(identity1_, signin_metrics::AccessPoint::kStartPage);

  // Without signing out first, start signing in with a different identity. This
  // should trigger the check for unsynced data.
  CreateAuthenticationFlow(PostSignInActionSet(), identity2_,
                           signin_metrics::AccessPoint::kStartPage,
                           /*shouldHandOverToFlowInProfile=*/NO);

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(personal_profile_.get());
  OCMExpect([performer_mock_ fetchUnsyncedDataWithSyncService:sync_service])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                didFetchUnsyncedDataWithUnsyncedDataTypes:
                    {syncer::DataType::BOOKMARKS}];
      });
  // There is unsynced data, so a confirmation should be shown.
  // Don't bother continuing the flow beyond that step for this test.
  OCMExpect([performer_mock_ interrupt]);
  OCMExpect(
      [performer_mock_
          showLeavingPrimaryAccountConfirmationWithBaseViewController:[OCMArg
                                                                          any]
                                                              browser:
                                                                  personal_browser_
                                                                      .get()
                                                    signedInUserState:
                                                        SignedInUserState::
                                                            kNotSyncingAndReplaceSyncWithSignin
                                                           anchorView:[OCMArg
                                                                          any]
                                                           anchorRect:CGRect()])
      .ignoringNonObjectArgs()  // Don't care about the CGRect values.
      .andDo(^(NSInvocation*) {
        [authentication_flow_ interrupt];
      });

  [authentication_flow_ startSignIn];
  run_loop_->Run();
}

// Tests that when sign-in is disabled, the flow is canceled with
// `kSignInNotAllowed`.
TEST_F(AuthenticationFlowTest, TestSignInNotAllowed) {
  // Disable sign-in on device.
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);

  CreateAuthenticationFlow(PostSignInActionSet(), identity1_,
                           signin_metrics::AccessPoint::kStartPage,
                           /*shouldHandOverToFlowInProfile=*/NO);

  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity1_])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                    didFetchManagedStatus:nil];
      });

  [authentication_flow_ startSignIn];

  CheckSignInCompletion(/*expected_signed_in=*/false);
  EXPECT_EQ(signin_ui::CancelationReason::kSignInNotAllowed,
            cancelation_reason_);
}

// Tests that `confirmChangeProfile` is called and that if `proceed` is YES
// then the flow does proceed.
TEST_F(AuthenticationFlowTest, TestConfirmChangeProfileProceed) {
  signin_result_ = signin::Tribool::kUnknown;
  run_loop_ = std::make_unique<base::RunLoop>();

  id<SystemIdentity> identity = managed_identity1_;
  CreateAuthenticationFlow(PostSignInActionSet(), identity,
                           signin_metrics::AccessPoint::kSettings,
                           /*shouldHandOverToFlowInProfile=*/NO);

  __block BOOL confirmChangeProfileCalled = NO;
  authentication_flow_.confirmChangeProfile = ^(void (^callback)(BOOL)) {
    confirmChangeProfileCalled = YES;
    callback(YES);
  };

  NSString* hosted_domain = GetHostedDomainFromEmail(identity.userEmail);

  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                    didFetchManagedStatus:hosted_domain];
      });

  OCMStub([performer_mock_
              fetchProfileSeparationPolicies:personal_profile_.get()
                                 forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_
                  authenticationFlowPerformer:performer_mock_
            didFetchProfileSeparationPolicies:policy::ALWAYS_SEPARATE];
      });

  OCMStub([performer_mock_
              showManagedConfirmationForHostedDomain:hosted_domain
                                            identity:identity
                                      viewController:view_controller_mock_
                                             browser:personal_browser_.get()
                          managedProfileCreationMode:
                              signin::ManagedAccountSigninMode::
                                  kForceSeparateProfileDataByPolicy])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
            didAcceptManagedConfirmationWithBrowsingDataSeparate:YES];
      });

  OCMExpect([performer_mock_ confirmChangeProfile:[OCMArg any]
                                      forIdentity:identity])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^confirmChangeProfile)(void (^)(BOOL));
        [invocation getArgument:&confirmChangeProfile atIndex:2];
        confirmChangeProfile(^(BOOL proceed) {
          [authentication_flow_ authenticationFlowPerformer:performer_mock_
                          didConfirmChangeProfileCanProceed:proceed];
        });
      });

  OCMExpect(
      [performer_mock_
          switchToProfileWithIdentity:identity
                           sceneState:personal_browser_->GetSceneState()
                               reason:ChangeProfileReason::kManagedAccountSignIn
                             delegate:[OCMArg any]
                    postSignInActions:PostSignInActionSet()
                          accessPoint:signin_metrics::AccessPoint::kSettings])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation*) {
        run_loop_->Quit();
      });

  [authentication_flow_ startSignIn];
  run_loop_->Run();

  EXPECT_TRUE(confirmChangeProfileCalled);
}

// Tests that `confirmChangeProfile` is called and that if `proceed` is NO
// then the flow is indeed cancelled.
TEST_F(AuthenticationFlowTest, TestConfirmChangeProfileCancel) {
  signin_result_ = signin::Tribool::kUnknown;
  run_loop_ = std::make_unique<base::RunLoop>();

  id<SystemIdentity> identity = managed_identity1_;
  CreateAuthenticationFlow(PostSignInActionSet(), identity,
                           signin_metrics::AccessPoint::kSettings,
                           /*shouldHandOverToFlowInProfile=*/NO);

  __block BOOL confirmChangeProfileCalled = NO;
  authentication_flow_.confirmChangeProfile = ^(void (^callback)(BOOL)) {
    confirmChangeProfileCalled = YES;
    callback(NO);
  };

  NSString* hosted_domain = GetHostedDomainFromEmail(identity.userEmail);

  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                    didFetchManagedStatus:hosted_domain];
      });

  OCMStub([performer_mock_
              fetchProfileSeparationPolicies:personal_profile_.get()
                                 forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_
                  authenticationFlowPerformer:performer_mock_
            didFetchProfileSeparationPolicies:policy::ALWAYS_SEPARATE];
      });

  OCMStub([performer_mock_
              showManagedConfirmationForHostedDomain:hosted_domain
                                            identity:identity
                                      viewController:view_controller_mock_
                                             browser:personal_browser_.get()
                          managedProfileCreationMode:
                              signin::ManagedAccountSigninMode::
                                  kForceSeparateProfileDataByPolicy])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
            didAcceptManagedConfirmationWithBrowsingDataSeparate:YES];
      });

  OCMExpect([performer_mock_ confirmChangeProfile:[OCMArg any]
                                      forIdentity:identity])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^confirmChangeProfile)(void (^)(BOOL));
        [invocation getArgument:&confirmChangeProfile atIndex:2];
        confirmChangeProfile(^(BOOL proceed) {
          [authentication_flow_ authenticationFlowPerformer:performer_mock_
                          didConfirmChangeProfileCanProceed:proceed];
        });
      });

  [authentication_flow_ startSignIn];
  CheckSignInCompletion(/*expected_signed_in=*/false);

  EXPECT_TRUE(confirmChangeProfileCalled);
}

// Tests that if the identity is removed before switching profile, an
// authentication error is shown on the current browser and the flow fails.
TEST_F(AuthenticationFlowTest, TestFailToSwitchToProfile) {
  id<SystemIdentity> identity = managed_identity1_;
  CreateAuthenticationFlow(PostSignInActionSet(), identity,
                           signin_metrics::AccessPoint::kSettings,
                           /*shouldHandOverToFlowInProfile=*/NO);

  NSString* hosted_domain = GetHostedDomainFromEmail(identity.userEmail);

  OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                    forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                    didFetchManagedStatus:hosted_domain];
      });

  OCMExpect([performer_mock_
                fetchProfileSeparationPolicies:personal_profile_.get()
                                   forIdentity:identity])
      .andDo(^(NSInvocation*) {
        [authentication_flow_
                  authenticationFlowPerformer:performer_mock_
            didFetchProfileSeparationPolicies:policy::ALWAYS_SEPARATE];
      });

  OCMExpect([performer_mock_
                showManagedConfirmationForHostedDomain:hosted_domain
                                              identity:identity
                                        viewController:view_controller_mock_
                                               browser:personal_browser_.get()
                            managedProfileCreationMode:
                                signin::ManagedAccountSigninMode::
                                    kForceSeparateProfileDataByPolicy])
      .andDo(^(NSInvocation*) {
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
            didAcceptManagedConfirmationWithBrowsingDataSeparate:YES];
      });

  OCMExpect([performer_mock_ confirmChangeProfile:[OCMArg any]
                                      forIdentity:identity])
      .andDo(^(NSInvocation*) {
        fake_system_identity_manager()->ForgetIdentityFromOtherApplication(
            identity);
        [authentication_flow_ authenticationFlowPerformer:performer_mock_
                        didConfirmChangeProfileCanProceed:YES];
      });

  OCMExpect([performer_mock_ showAuthenticationError:[OCMArg any]
                                      withCompletion:[OCMArg invokeBlock]
                                      viewController:view_controller_mock_
                                             browser:personal_browser_.get()]);

  [authentication_flow_ startSignIn];
  CheckSignInCompletion(/*expected_signed_in=*/false);
  EXPECT_EQ(signin_ui::CancelationReason::kFailed, cancelation_reason_);
}

// Tests age mismatch cancellation.
TEST_F(AuthenticationFlowTest, TestAgeMismatchCancel) {
  can_sign_in_to_chrome_capability_ = signin::Tribool::kFalse;
  CreateAuthenticationFlow(PostSignInActionSet(), identity1_,
                           signin_metrics::AccessPoint::kStartPage,
                           /*shouldHandOverToFlowInProfile=*/NO);

  AuthenticationFlow* authentication_flow = authentication_flow_;
  AuthenticationFlowPerformer* performer_mock = performer_mock_;
  OCMExpect([performer_mock_
                showAgeMismatchDialogForIdentity:identity1_
                                  viewController:view_controller_mock_
                                         browser:personal_browser_.get()])
      .andDo(^(NSInvocation*) {
        [authentication_flow authenticationFlowPerformer:performer_mock
            didDismissAgeMismatchDialogWithCancelationReason:
                signin_ui::CancelationReason::kAgeMismatchCanceled];
      });

  [authentication_flow_ startSignIn];

  CheckSignInCompletion(/*expected_signed_in=*/false);
  EXPECT_EQ(signin_ui::CancelationReason::kAgeMismatchCanceled,
            cancelation_reason_);
}

// Tests that switching from one account to another in the personal profile
// permanently suppresses the reverse pair in account switching promo prefs.
TEST_F(AuthenticationFlowTest, TestAccountSwitchRecordsReversePairSuppression) {
  base::test::ScopedFeatureList feature_list(
      switches::kEnableAccountPreviewSwitchingAccount);
  AuthenticationServiceFactory::GetForProfile(personal_profile_.get())
      ->SignIn(identity1_, signin_metrics::AccessPoint::kStartPage);
  PrefService* local_state = GetApplicationContext()->GetLocalState();
  const GaiaId identity1_gaia_id = identity1_.gaiaId;
  const GaiaId identity2_gaia_id = identity2_.gaiaId;
  ASSERT_TRUE(signin::CanShowAccountSwitchingPromo(
      *local_state, identity2_gaia_id, identity1_gaia_id));

  SwitchFromIdentity1ToIdentity2();

  EXPECT_FALSE(signin::CanShowAccountSwitchingPromo(
      *local_state, identity2_gaia_id, identity1_gaia_id));
}

// Tests that switching accounts does not write account switching promo prefs
// when the account switching feature is disabled.
TEST_F(AuthenticationFlowTest,
       TestAccountSwitchDoesNotRecordReversePairWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kEnableAccountPreviewSwitchingAccount);
  AuthenticationServiceFactory::GetForProfile(personal_profile_.get())
      ->SignIn(identity1_, signin_metrics::AccessPoint::kStartPage);

  SwitchFromIdentity1ToIdentity2();

  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetDict(signin::kAccountSwitchingPromoStatePref)
                  .empty());
}

// Tests that interrupting the flow while an authentication error alert is being
// displayed finishes the flow synchronously and releases the flow.
TEST_F(AuthenticationFlowTest, TestInterruptWhileHandlingError) {
  __weak AuthenticationFlow* weak_authentication_flow = nil;
  @autoreleasepool {
    CreateAuthenticationFlow(PostSignInActionSet(), identity1_,
                             signin_metrics::AccessPoint::kStartPage,
                             /*shouldHandOverToFlowInProfile=*/NO);
    weak_authentication_flow = authentication_flow_;

    NSError* error = [NSError errorWithDomain:@"foo" code:0 userInfo:nil];
    OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                      forIdentity:identity1_])
        .andDo(^(NSInvocation*) {
          [authentication_flow_ authenticationFlowPerformer:performer_mock_
                                  didFailFetchManagedStatus:error];
        });

    OCMExpect([performer_mock_ interrupt]);
    OCMExpect([performer_mock_ showAuthenticationError:[OCMArg any]
                                        withCompletion:[OCMArg any]
                                        viewController:view_controller_mock_
                                               browser:personal_browser_.get()])
        .andDo(^(NSInvocation*) {
          // Interrupt while the error alert is still displayed (without
          // invoking the error alert completion block).
          [authentication_flow_ interrupt];
        });

    [authentication_flow_ startSignIn];
    CheckSignInCompletion(/*expected_signed_in=*/false);
    EXPECT_EQ(signin_ui::CancelationReason::kFailed, cancelation_reason_);

    // Release the mock so its recorded invocations and stub blocks do not keep
    // `AuthenticationFlow` alive.
    EXPECT_OCMOCK_VERIFY((id)performer_mock_);
    [(id)performer_mock_ stopMocking];
    performer_mock_ = nil;
  }

  // Drain the main queue so the async cleanup block clears `_selfRetainer`.
  base::RunLoop cleanup_run_loop;
  dispatch_async(dispatch_get_main_queue(),
                 base::CallbackToBlock(cleanup_run_loop.QuitClosure()));
  cleanup_run_loop.Run();
  EXPECT_EQ(nil, weak_authentication_flow);
}

// Tests that interrupting an in-flight flow releases `_selfRetainer` and does
// not dereference a destroyed browser when queued tasks drain.
TEST_F(AuthenticationFlowTest, TestInterruptReleasesFlowAfterBrowserDestroyed) {
  __weak AuthenticationFlow* weak_authentication_flow = nil;
  @autoreleasepool {
    CreateAuthenticationFlow(PostSignInActionSet(), identity1_,
                             signin_metrics::AccessPoint::kStartPage,
                             /*shouldHandOverToFlowInProfile=*/NO);
    weak_authentication_flow = authentication_flow_;

    OCMExpect([performer_mock_ interrupt]);
    OCMExpect([performer_mock_ fetchManagedStatus:personal_profile_.get()
                                      forIdentity:identity1_])
        .andDo(^(NSInvocation*) {
          [authentication_flow_ interrupt];
          personal_browser_.reset();
        });

    [authentication_flow_ startSignIn];
    CheckSignInCompletion(/*expected_signed_in=*/false);
    EXPECT_EQ(signin_ui::CancelationReason::kFailed, cancelation_reason_);

    EXPECT_OCMOCK_VERIFY((id)performer_mock_);
    [(id)performer_mock_ stopMocking];
    performer_mock_ = nil;
  }

  // Drain the main queue so the async cleanup block clears `_selfRetainer`.
  base::RunLoop cleanup_run_loop;
  dispatch_async(dispatch_get_main_queue(),
                 base::CallbackToBlock(cleanup_run_loop.QuitClosure()));
  cleanup_run_loop.Run();
  EXPECT_EQ(nil, weak_authentication_flow);
}

}  // namespace
