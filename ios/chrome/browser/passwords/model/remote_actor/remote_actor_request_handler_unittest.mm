// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_request_handler.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string>
#import <utility>

#import "base/files/file.h"
#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "components/signin/public/base/signin_metrics.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/actor_request.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class RemoteActorRequestHandlerTest : public PlatformTest {
 protected:
  RemoteActorRequestHandlerTest() {
    base::File::Error file_error;
    FirstRun::RemoveSentinel();
    FirstRun::CreateSentinel(&file_error);
    FirstRun::LoadSentinelInfo();
    FirstRun::ClearStateForTesting();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              SyncServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
    gaia_id_ = identity.gaiaId.ToString();

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    mock_scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    mock_application_ = OCMClassMock([UIApplication class]);
    OCMStub([mock_application_ sharedApplication]).andReturn(mock_application_);
    OCMReject([mock_application_ openURL:[OCMArg any]
                                 options:[OCMArg any]
                       completionHandler:[OCMArg any]]);
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
    EXPECT_OCMOCK_VERIFY(mock_application_);
    [mock_application_ stopMocking];
    [browser_->GetCommandDispatcher()
        stopDispatchingToTarget:mock_scene_handler_];
    browser_.reset();
    profile_ = nullptr;
    FirstRun::RemoveSentinel();
    FirstRun::ClearStateForTesting();
    PlatformTest::TearDown();
  }

  RemoteActorRequest MakeRequest(bool with_new_credential) const {
    RemoteActorRequest actor_request;
    actor_request.request.emplace();
    actor_request.request->set_gaia_id(gaia_id_);
    actor_request.request->set_domain("https://example.com");
    actor_request.request->set_task_id("task-123");
    if (with_new_credential) {
      actor_request.request->mutable_new_credential_options()->set_username(
          "new_user@example.com");
      actor_request.request->mutable_new_credential_options()->set_password(
          "new_secret");
    }
    return actor_request;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  std::string gaia_id_;
  id mock_scene_handler_;
  id mock_application_;
};

// Tests that when `kRemoteActorCredentialSharingSaveNewCredential` is disabled,
// incoming requests with `new_credential_options` are ignored without calling
// `SceneCommands` or opening a Gemini callback URL.
TEST_F(RemoteActorRequestHandlerTest,
       IgnoresNewCredentialRequestWhenSaveFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);

  HandleRemoteActorCredentialSharingRequest(
      browser_.get(), MakeRequest(/*with_new_credential=*/true));
}

// Tests that when `kRemoteActorCredentialSharingSaveNewCredential` is enabled,
// requests with `new_credential_options` dispatch `SceneCommands`.
TEST_F(RemoteActorRequestHandlerTest,
       DispatchesNewCredentialRequestWhenSaveFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);
  RemoteActorRequest actor_request = MakeRequest(/*with_new_credential=*/true);
  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  HandleRemoteActorCredentialSharingRequest(browser_.get(),
                                            std::move(actor_request));
}

// Tests that disabling `kRemoteActorCredentialSharingSaveNewCredential` does
// not block existing-credential requests without `new_credential_options`.
TEST_F(RemoteActorRequestHandlerTest,
       DispatchesExistingCredentialRequestWhenSaveFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::
          kRemoteActorCredentialSharingSaveNewCredential);
  RemoteActorRequest actor_request = MakeRequest(/*with_new_credential=*/false);
  [[[mock_scene_handler_ expect] ignoringNonObjectArgs]
      showRemoteActorCredentialBottomSheetWithRequest:*actor_request.request];

  HandleRemoteActorCredentialSharingRequest(browser_.get(),
                                            std::move(actor_request));
}
