// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/deferred_client_wrapper.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/background_service/test/mock_client.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/transition_manager/full_browser_transition_manager.h"
#include "components/keyed_service/core/simple_factory_key.h"
#endif

namespace download {
namespace {

class CustomParamsClient : public test::MockClient {
 public:
  explicit CustomParamsClient(bool requires_custom_params)
      : requires_custom_params_(requires_custom_params) {}
  bool RequiresCustomRequestParameters() const override {
    return requires_custom_params_;
  }

 private:
  const bool requires_custom_params_;
};

}  // namespace

class DeferredClientWrapperTest : public testing::Test {
 public:
  void SetUp() override {
    testing::Test::SetUp();

    deferred_wrapper_ = std::make_unique<DeferredClientWrapper>(
        base::BindOnce(&DeferredClientWrapperTest::CreateClient,
                       base::Unretained(this)),
        testing_profile_.GetProfileKey());
  }

  std::unique_ptr<Client> CreateClient(Profile* profile) {
    auto mock_client = std::make_unique<test::MockClient>();
    mock_client_ = mock_client.get();
    return std::move(mock_client);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile testing_profile_;
  std::unique_ptr<DeferredClientWrapper> deferred_wrapper_;
  raw_ptr<test::MockClient> mock_client_;
};

// Tests that DeferredClientWrapper is reentrant (doesn't crash if called into
// while handling another download::Client interface call).
TEST_F(DeferredClientWrapperTest, Reentrancy) {
  DeferredClientWrapper* deferred_wrapper = deferred_wrapper_.get();
  EXPECT_CALL(*mock_client_,
              OnDownloadUpdated(testing::_, testing::_, testing::_))
      .WillOnce([&](const std::string& guid, uint64_t bytes_uploaded,
                    uint64_t bytes_downloaded) {
        deferred_wrapper->GetUploadData(
            guid,
            base::BindOnce([](download::DownloadRequestParameters) {}));
      });

  deferred_wrapper_->OnDownloadUpdated("guid", 0, 0);
}

TEST_F(DeferredClientWrapperTest, ForwardsRequiresCustomRequestParameters) {
  DeferredClientWrapper true_wrapper(
      base::BindOnce([](Profile*) -> std::unique_ptr<Client> {
        return std::make_unique<CustomParamsClient>(true);
      }),
      testing_profile_.GetProfileKey(),
      /*requires_custom_request_parameters=*/false);
  EXPECT_TRUE(true_wrapper.RequiresCustomRequestParameters());

  DeferredClientWrapper false_wrapper(
      base::BindOnce([](Profile*) -> std::unique_ptr<Client> {
        return std::make_unique<CustomParamsClient>(false);
      }),
      testing_profile_.GetProfileKey(),
      /*requires_custom_request_parameters=*/true);
  EXPECT_FALSE(false_wrapper.RequiresCustomRequestParameters());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DeferredClientWrapperTest,
       RequiresCustomRequestParametersBeforeAndAfterInflation) {
  // Unregister `testing_profile_`'s key to simulate reduced mode before full
  // browser startup (`OnProfileCreated()`).
  FullBrowserTransitionManager::Get()->OnProfileDestroyed(&testing_profile_);
  SimpleFactoryKey* unregistered_key = testing_profile_.GetProfileKey();

  bool true_factory_called = false;
  DeferredClientWrapper true_wrapper(
      base::BindOnce(
          [](bool* factory_called, Profile*) -> std::unique_ptr<Client> {
            *factory_called = true;
            return std::make_unique<CustomParamsClient>(false);
          },
          base::Unretained(&true_factory_called)),
      unregistered_key, /*requires_custom_request_parameters=*/true);

  bool false_factory_called = false;
  DeferredClientWrapper false_wrapper(
      base::BindOnce(
          [](bool* factory_called, Profile*) -> std::unique_ptr<Client> {
            *factory_called = true;
            return std::make_unique<CustomParamsClient>(true);
          },
          base::Unretained(&false_factory_called)),
      unregistered_key, /*requires_custom_request_parameters=*/false);

  EXPECT_FALSE(true_factory_called);
  EXPECT_FALSE(false_factory_called);
  EXPECT_TRUE(true_wrapper.RequiresCustomRequestParameters());
  EXPECT_FALSE(false_wrapper.RequiresCustomRequestParameters());
  EXPECT_FALSE(true_factory_called);
  EXPECT_FALSE(false_factory_called);

  FullBrowserTransitionManager::Get()->OnProfileCreated(&testing_profile_);
  EXPECT_TRUE(true_factory_called);
  EXPECT_TRUE(false_factory_called);
  EXPECT_FALSE(true_wrapper.RequiresCustomRequestParameters());
  EXPECT_TRUE(false_wrapper.RequiresCustomRequestParameters());
}
#endif

}  // namespace download
