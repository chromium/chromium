// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/consistency_promo_signin/coordinator/consistency_promo_signin_mediator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>

#import "base/functional/callback_helpers.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/browser/web_signin_tracker.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow.h"
#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/authentication_flow_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/not_reached_continuation.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/account_reconcilor_factory.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

const FakeSystemIdentity* kDefaultIdentity = [FakeSystemIdentity fakeIdentity1];
const FakeSystemIdentity* kNonDefaultIdentity =
    [FakeSystemIdentity fakeIdentity2];

class ConsistencyPromoSigninMediatorTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    GetSystemIdentityManager()->AddIdentity(kDefaultIdentity);
    GetSystemIdentityManager()->AddIdentity(kNonDefaultIdentity);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    ASSERT_EQ(ChromeAccountManagerServiceFactory::GetForProfile(profile_)
                  ->GetDefaultIdentity(),
              kDefaultIdentity);
  }

  void TearDown() override {
    mediator_ = nil;
    EXPECT_OCMOCK_VERIFY((id)mediator_delegate_mock_);
    EXPECT_OCMOCK_VERIFY((id)authentication_flow_mock_);
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  PrefService* GetPrefService() { return profile_->GetPrefs(); }

  FakeSystemIdentityManager* GetSystemIdentityManager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  ConsistencyPromoSigninMediator* BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint access_point,
      ProceduralBlock prepare_change_profile = nil,
      const ChangeProfileContinuationProvider& continuation_provider =
          NotReachedContinuationProvider()) {
    ChromeAccountManagerService* chrome_account_manager_service =
        ChromeAccountManagerServiceFactory::GetForProfile(profile_);
    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(profile_);
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_);
    AccountReconcilor* account_reconcilor =
        ios::AccountReconcilorFactory::GetForProfile(profile_);
    mediator_ = [[ConsistencyPromoSigninMediator alloc]
        initWithAccountManagerService:chrome_account_manager_service
                authenticationService:auth_service
                      identityManager:identity_manager
                    accountReconcilor:account_reconcilor
                      userPrefService:GetPrefService()
                          accessPoint:access_point
                 prepareChangeProfile:prepare_change_profile
                 continuationProvider:continuation_provider];
    mediator_.delegate = mediator_delegate_mock_;
    return mediator_;
  }

  void ExpectAuthFlowStartAndSetResult(
      id<SystemIdentity> identity,
      signin_metrics::AccessPoint access_point,
      signin_ui::CancelationReason cancelation_reason) {
    bool success =
        cancelation_reason == signin_ui::CancelationReason::kNotCanceled;
    OCMExpect([mediator_delegate_mock_
        consistencyPromoSigninMediatorSigninStarted:[OCMArg any]]);
    OCMExpect([authentication_flow_mock_ identity]).andReturn(identity);
    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(profile_);
    auto startSignInCallback = ^(NSInvocation* invocation) {
      if (success) {
        auth_service->SignIn(identity, access_point);
      }
      // The mediator_ is the AuthenticationFlow’s delegate.
      CHECK(authentication_flow_mock_delegate_);
      [authentication_flow_mock_delegate_
          authenticationFlowDidSignInInSameProfileWithIdentity:identity
                                             cancelationReason:
                                                 cancelation_reason
                                                    completion:^{
                                                    }];
    };
    OCMExpect([authentication_flow_mock_
        setDelegate:[OCMArg
                        checkWithBlock:^(id<AuthenticationFlowDelegate> value) {
                          authentication_flow_mock_delegate_ = value;
                          return value == mediator_;
                        }]]);
    OCMExpect([authentication_flow_mock_ startSignIn])
        .andDo(startSignInCallback);
  }

  void ExpectWebSigninTrackerCreationAndCaptureCallback() {
    OCMExpect(
        [mediator_delegate_mock_
            trackWebSigninWithIdentityManager:ios::OCM::AnyPointer<
                                                  signin::IdentityManager>()
                            accountReconcilor:ios::OCM::AnyPointer<
                                                  AccountReconcilor>()
                                signinAccount:CoreAccountId()
                                 withCallback:base::DoNothing()
                                  withTimeout:std::nullopt])
        .ignoringNonObjectArgs()
        .andAssignStructParameterAtAddressToVariable(captured_callback_, 3);
  }

 protected:
  AuthenticationFlow* authentication_flow_mock_ =
      OCMStrictClassMock([AuthenticationFlow class]);
  id<ConsistencyPromoSigninMediatorDelegate> mediator_delegate_mock_ =
      OCMStrictProtocolMock(@protocol(ConsistencyPromoSigninMediatorDelegate));
  base::RepeatingCallback<void(signin::WebSigninTracker::Result)>
      captured_callback_;
  ConsistencyPromoSigninMediator* mediator_;

 private:
  id<AuthenticationFlowDelegate> authentication_flow_mock_delegate_;
  // Needed for test profile.
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
};

// Tests start and cancel by user.
TEST_F(ConsistencyPromoSigninMediatorTest, StartAndStopForCancel) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);
  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests start and interrupt.
TEST_F(ConsistencyPromoSigninMediatorTest, StartAndStopForInterrupt) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);
  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultInterrupted)];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedOther", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedOther",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests start and sign-in with default identity.
TEST_F(ConsistencyPromoSigninMediatorTest, SigninWithDefaultIdentity) {
  base::HistogramTester histogram_tester;
  GetPrefService()->SetInteger(prefs::kSigninWebSignDismissalCount, 1);

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kNotCanceled);
  ExpectWebSigninTrackerCreationAndCaptureCallback();

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);
  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInDone:mediator_
                                  withIdentity:kDefaultIdentity
                                    completion:[OCMArg invokeBlock]]);

  CHECK(captured_callback_);
  captured_callback_.Run(signin::WebSigninTracker::Result::kSuccess);

  [mediator_ disconnectWithResult:kDefaultIdentity];

  EXPECT_EQ(0,
            GetPrefService()->GetInteger(prefs::kSigninWebSignDismissalCount));
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests start and sign-in with secondary identity.
TEST_F(ConsistencyPromoSigninMediatorTest, SigninWithSecondaryIdentity) {
  base::HistogramTester histogram_tester;
  GetPrefService()->SetInteger(prefs::kSigninWebSignDismissalCount, 1);

  ExpectAuthFlowStartAndSetResult(kNonDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kNotCanceled);
  ExpectWebSigninTrackerCreationAndCaptureCallback();

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInDone:mediator_
                                  withIdentity:kNonDefaultIdentity
                                    completion:[OCMArg invokeBlock]]);

  CHECK(captured_callback_);
  captured_callback_.Run(signin::WebSigninTracker::Result::kSuccess);

  [mediator_ disconnectWithResult:kNonDefaultIdentity];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithNonDefaultAccount", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithNonDefaultAccount",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests start and sign-in with an added identity.
TEST_F(ConsistencyPromoSigninMediatorTest, SigninWithAddedIdentity) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);
  [mediator_ systemIdentityAdded:kDefaultIdentity];

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kNotCanceled);
  ExpectWebSigninTrackerCreationAndCaptureCallback();

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInDone:mediator_
                                  withIdentity:kDefaultIdentity
                                    completion:[OCMArg invokeBlock]]);

  CHECK(captured_callback_);
  captured_callback_.Run(signin::WebSigninTracker::Result::kSuccess);

  [mediator_ disconnectWithResult:kDefaultIdentity];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithAddedAccount", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithAddedAccount",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests the case where browser sign-in succeeds but the request to fetch
// cookies comes back with an error, causing the user to be signed out from the
// browser too.
TEST_F(ConsistencyPromoSigninMediatorTest, CookiesError) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kNotCanceled);
  ExpectWebSigninTrackerCreationAndCaptureCallback();

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediator:mediator_
                      errorDidHappen:ConsistencyPromoSigninMediatorErrorGeneric
                        withIdentity:kDefaultIdentity]);

  CHECK(captured_callback_);
  captured_callback_.Run(signin::WebSigninTracker::Result::kOtherError);

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.GenericErrorShown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.GenericErrorShown",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests the case where browser sign-in succeeds but cookies never arrive on
// time, causing the user to be signed out from the browser too.
TEST_F(ConsistencyPromoSigninMediatorTest, CookiesTimeout) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kNotCanceled);
  ExpectWebSigninTrackerCreationAndCaptureCallback();

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediator:mediator_
                      errorDidHappen:ConsistencyPromoSigninMediatorErrorTimeout
                        withIdentity:kDefaultIdentity]);

  CHECK(captured_callback_);
  captured_callback_.Run(signin::WebSigninTracker::Result::kTimeout);

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.TimeoutErrorShown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.TimeoutErrorShown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests the case where browser sign-in fails.
TEST_F(ConsistencyPromoSigninMediatorTest, AuthFlowError) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kWebSignin,
                                  signin_ui::CancelationReason::kFailed);

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInCancelled:mediator_]);

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SignInFailed", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SignInFailed",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton",
      signin_metrics::AccessPoint::kWebSignin, 1);
}

// Tests start and sign-in with default identity from Settings access point, and
// then update the cookies. Related to crrev.com/1471140.
TEST_F(ConsistencyPromoSigninMediatorTest, SigninWithoutCookies) {
  base::HistogramTester histogram_tester;
  GetPrefService()->SetInteger(prefs::kSigninWebSignDismissalCount, 1);

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kSettings);

  ExpectAuthFlowStartAndSetResult(kDefaultIdentity,
                                  signin_metrics::AccessPoint::kSettings,
                                  signin_ui::CancelationReason::kNotCanceled);
  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInDone:mediator_
                                  withIdentity:kDefaultIdentity
                                    completion:[OCMArg invokeBlock]]);

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];
  [mediator_ disconnectWithResult:kDefaultIdentity];

  EXPECT_EQ(1,
            GetPrefService()->GetInteger(prefs::kSigninWebSignDismissalCount));
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.Shown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.Shown",
      signin_metrics::AccessPoint::kSettings, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SignedInWithDefaultAccount",
      signin_metrics::AccessPoint::kSettings, 1);
}

// Tests that the managed status metric is recorded when the hosted domain is
// fetched.
TEST_F(ConsistencyPromoSigninMediatorTest,
       AuthenticationFlowDidFetchHostedDomain_Managed) {
  base::HistogramTester histogram_tester;
  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  [(id<AuthenticationFlowDelegate>)mediator_
      authenticationFlowDidFetchHostedDomain:@"example.com"];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SigninStartedWithManagedAccount",
      1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SigninStartedWithManagedAccount",
      signin_metrics::AccessPoint::kWebSignin, 1);

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];
}

// Tests that the non-managed status metric is recorded when the hosted domain
// is fetched.
TEST_F(ConsistencyPromoSigninMediatorTest,
       AuthenticationFlowDidFetchHostedDomain_NonManaged) {
  base::HistogramTester histogram_tester;
  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  [(id<AuthenticationFlowDelegate>)mediator_
      authenticationFlowDidFetchHostedDomain:@""];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.SigninStartedWithNonManagedAccount",
      1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.SigninStartedWithNonManagedAccount",
      signin_metrics::AccessPoint::kWebSignin, 1);

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];
}

// Tests that `authenticationFlowWillSwitchProfileWithReadyCompletion:` invokes
// `prepareChangeProfile` and forwards the continuation from
// `continuationProvider`.
TEST_F(ConsistencyPromoSigninMediatorTest,
       AuthenticationFlowWillSwitchProfile) {
  __block bool prepare_change_profile_called = false;
  __block bool continuation_provider_called = false;
  __block bool continuation_called = false;
  __block bool ready_completion_called = false;

  ChangeProfileContinuationProvider continuation_provider =
      base::BindRepeating(^ChangeProfileContinuation() {
        EXPECT_TRUE(prepare_change_profile_called);
        continuation_provider_called = true;
        return base::BindOnce(
            ^(SceneState* scene_state, base::OnceClosure closure) {
              continuation_called = true;
              std::move(closure).Run();
            });
      });

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin,
      ^{
        prepare_change_profile_called = true;
      },
      continuation_provider);

  // Simulate the authentication flow requesting a profile switch.
  [(id<AuthenticationFlowDelegate>)mediator_
      authenticationFlowWillSwitchProfileWithReadyCompletion:
          base::BindOnce(^(ChangeProfileContinuation continuation) {
            ready_completion_called = true;
            EXPECT_TRUE(prepare_change_profile_called);
            EXPECT_TRUE(continuation_provider_called);
            // Simulate the profile switch running the continuation.
            std::move(continuation).Run(nil, base::DoNothing());
          })];

  EXPECT_TRUE(ready_completion_called);
  EXPECT_TRUE(continuation_called);

  // Simulate the coordinator stopping the mediator after the profile switch.
  [mediator_
      disconnectWithResult:base::unexpected(SigninCoordinatorProfileSwitch)];
}

// Tests that `disconnectWithSwipeDismissal` records `DISMISSED_SWIPE_DOWN`
// instead of `DISMISSED_BUTTON`.
TEST_F(ConsistencyPromoSigninMediatorTest, DisconnectWithSwipeDismissal) {
  base::HistogramTester histogram_tester;

  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);

  [mediator_ disconnectWithSwipeDismissal];

  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedSwipeDown", 1);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountConsistencyPromoAction.DismissedSwipeDown",
      signin_metrics::AccessPoint::kWebSignin, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountConsistencyPromoAction.DismissedButton", 0);
}

// Tests that `signinInProgress` reflects an active authentication flow.
TEST_F(ConsistencyPromoSigninMediatorTest, SigninInProgress) {
  mediator_ = BuildConsistencyPromoSigninMediator(
      signin_metrics::AccessPoint::kWebSignin);
  EXPECT_FALSE(mediator_.signinInProgress);

  OCMStub([authentication_flow_mock_ identity]).andReturn(kDefaultIdentity);
  OCMExpect([authentication_flow_mock_ setDelegate:(id)mediator_]);
  OCMExpect([authentication_flow_mock_ startSignIn]);
  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSigninStarted:mediator_]);

  [mediator_ signinWithAuthenticationFlow:authentication_flow_mock_];
  EXPECT_TRUE(mediator_.signinInProgress);

  OCMExpect([mediator_delegate_mock_
      consistencyPromoSigninMediatorSignInCancelled:mediator_]);
  [(id<AuthenticationFlowDelegate>)mediator_
      authenticationFlowDidSignInInSameProfileWithIdentity:kDefaultIdentity
                                         cancelationReason:
                                             signin_ui::CancelationReason::
                                                 kUserCanceled
                                                completion:^{
                                                }];
  EXPECT_FALSE(mediator_.signinInProgress);

  [mediator_ disconnectWithResult:base::unexpected(
                                      SigninCoordinatorResultCanceledByUser)];
}

}  // namespace
