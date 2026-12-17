// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_suggestion_handler.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search/ntp_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

constexpr char kDriveV3FilesUrlPrefix[] =
    "https://www.googleapis.com/drive/v3/files";
constexpr char kItemSuggestUrl[] =
    "https://appsitemsuggest-pa.googleapis.com/v1/items";

}  // namespace

class DriveSuggestionHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    testing::Test::SetUp();
    TestingProfile::Builder builder;
    builder.AddTestingFactories(
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
                {TestingProfile::TestingFactory{
                    DriveServiceFactory::GetInstance(),
                    base::BindRepeating(
                        &DriveSuggestionHandlerTest::BuildDriveService,
                        base::Unretained(this))}}));
    profile_ = builder.Build();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    handler_ = std::make_unique<DriveSuggestionHandler>(
        remote_.BindNewPipeAndPassReceiver(), profile_.get());
  }

  void TearDown() override {
    handler_.reset();
    remote_.reset();
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

 protected:
  std::unique_ptr<KeyedService> BuildDriveService(
      content::BrowserContext* context) {
    return std::make_unique<DriveService>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        IdentityManagerFactory::GetForProfile(
            Profile::FromBrowserContext(context)),
        /*segmentation_platform_service=*/nullptr,
        base::i18n::GetKnownLanguageTag("en-US"));
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  mojo::Remote<file_suggestion::mojom::DriveSuggestionHandler> remote_;
  std::unique_ptr<DriveSuggestionHandler> handler_;
};

TEST_F(DriveSuggestionHandlerTest, RoutesUnmanagedProfileToConsumerDriveApi) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetHostedDomain(signin::constants::kNoHostedDomainFound)
          .Build());

  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveSuggestionHandler::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_)).WillOnce([&](auto) {
    quit_closure.Run();
  });

  handler_->GetFiles(callback.Get());
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.GetPendingRequest(0)
                  ->request.url.spec()
                  .starts_with(kDriveV3FilesUrlPrefix));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kDriveV3FilesUrlPrefix, R"({"files": []})", net::HTTP_OK,
      network::TestURLLoaderFactory::ResponseMatchFlags::kUrlMatchPrefix);
  task_environment_.RunUntilQuit();
}

TEST_F(DriveSuggestionHandlerTest, RoutesManagedProfileToItemSuggest) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);

  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@managed.com", signin::ConsentLevel::kSignin);
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetHostedDomain("managed.com")
          .Build());

  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveSuggestionHandler::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_)).WillOnce([&](auto) {
    quit_closure.Run();
  });

  handler_->GetFiles(callback.Get());
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_EQ(kItemSuggestUrl,
            test_url_loader_factory_.GetPendingRequest(0)->request.url.spec());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kItemSuggestUrl, R"({"item": []})", net::HTTP_OK);
  task_environment_.RunUntilQuit();
}

TEST_F(DriveSuggestionHandlerTest,
       RoutesUnmanagedProfileToItemSuggestWhenWidgetPlatformDisabled) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(ntp_features::kNtpWidgetPlatform);

  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetHostedDomain(signin::constants::kNoHostedDomainFound)
          .Build());

  auto quit_closure = task_environment_.QuitClosure();
  base::MockCallback<DriveSuggestionHandler::GetFilesCallback> callback;
  EXPECT_CALL(callback, Run(testing::_)).WillOnce([&](auto) {
    quit_closure.Run();
  });

  handler_->GetFiles(callback.Get());
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_EQ(kItemSuggestUrl,
            test_url_loader_factory_.GetPendingRequest(0)->request.url.spec());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kItemSuggestUrl, R"({"item": []})", net::HTTP_OK);
  task_environment_.RunUntilQuit();
}
