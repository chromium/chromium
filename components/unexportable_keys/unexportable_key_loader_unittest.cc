// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/unexportable_keys/unexportable_key_loader.h"

#include <optional>
#include <variant>

#include "base/check.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/unexportable_keys/background_task_origin.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_service_impl.h"
#include "components/unexportable_keys/unexportable_key_task_manager.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "crypto/sign.h"
#include "crypto/unexportable_key.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace unexportable_keys {

namespace {

using ::base::test::ErrorIs;

constexpr crypto::sign::SignatureKind kAcceptableAlgorithms[] = {
    crypto::sign::ECDSA_SHA256};
constexpr BackgroundTaskPriority kTaskPriority =
    BackgroundTaskPriority::kUserVisible;
constexpr BackgroundTaskOrigin kTaskOrigin =
    BackgroundTaskOrigin::kDeviceBoundSessionCredentials;

}  // namespace

class UnexportableKeyLoaderTest : public testing::Test {
 public:
  UnexportableKeyServiceImpl& service() { return *service_; }

  void RunBackgroundTasks() { task_environment_.RunUntilIdle(); }

  void ResetService() {
    task_manager_.emplace();
    service_.emplace(*task_manager_, kTaskOrigin,
                     crypto::UnexportableKeyProvider::Config());
  }

  void DisableKeyProvider() {
    // Using `emplace()` to destroy the existing scoped object before
    // constructing a new one.
    scoped_key_provider_.emplace<crypto::ScopedNullUnexportableKeyProvider>();
  }

  std::vector<uint8_t> GenerateNewKeyAndReturnWrappedKey() {
    base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>
        generate_future;
    service().GenerateSigningKeySlowlyAsync(
        kAcceptableAlgorithms, kTaskPriority, generate_future.GetCallback());
    RunBackgroundTasks();
    ServiceErrorOr<UnexportableSigningKeyId> key_id = generate_future.Get();
    CHECK(key_id.has_value());

    ServiceErrorOr<std::vector<uint8_t>> wrapped_key =
        service().GetWrappedKey(*key_id);
    CHECK(wrapped_key.has_value());
    return *wrapped_key;
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::ThreadPoolExecutionMode::
          QUEUED};  // QUEUED - tasks don't run until `RunUntilIdle()` is
                    // called.
  // Provides a fake key provider by default.
  std::variant<crypto::ScopedFakeUnexportableKeyProvider,
               crypto::ScopedNullUnexportableKeyProvider>
      scoped_key_provider_;
  std::optional<UnexportableKeyTaskManager> task_manager_{std::in_place};
  std::optional<UnexportableKeyServiceImpl> service_{
      std::in_place, *task_manager_, kTaskOrigin,
      crypto::UnexportableKeyProvider::Config()};
};

TEST_F(UnexportableKeyLoaderTest, CreateFromWrappedKeyCached) {
  std::vector<uint8_t> wrapped_key = GenerateNewKeyAndReturnWrappedKey();

  // `wrapped_key` is already registered in the service, but loading still
  // completes asynchronously on the calling sequence.
  auto key_loader = UnexportableKeyLoader::CreateFromWrappedKey(
      service(), wrapped_key, kTaskPriority);
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kLoading);
  EXPECT_THAT(key_loader->GetKeyIdOrError(),
              ErrorIs(ServiceError::kKeyNotReady));

  RunBackgroundTasks();
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kReady);
  EXPECT_OK(key_loader->GetKeyIdOrError());

  base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>
      on_load_future;
  key_loader->InvokeCallbackAfterKeyLoaded(on_load_future.GetCallback());
  EXPECT_TRUE(on_load_future.IsReady());
  EXPECT_EQ(key_loader->GetKeyIdOrError(), on_load_future.Get());
}

TEST_F(UnexportableKeyLoaderTest, CreateFromWrappedKeyAsync) {
  std::vector<uint8_t> wrapped_key = GenerateNewKeyAndReturnWrappedKey();
  // A new key is still registered inside the service. Reset the service to
  // remove the key.
  ResetService();

  auto key_loader = UnexportableKeyLoader::CreateFromWrappedKey(
      service(), wrapped_key, kTaskPriority);
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kLoading);
  EXPECT_THAT(key_loader->GetKeyIdOrError(),
              ErrorIs(ServiceError::kKeyNotReady));

  base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>
      on_load_future;
  key_loader->InvokeCallbackAfterKeyLoaded(on_load_future.GetCallback());
  EXPECT_FALSE(on_load_future.IsReady());

  RunBackgroundTasks();
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kReady);
  EXPECT_OK(key_loader->GetKeyIdOrError());
  EXPECT_TRUE(on_load_future.IsReady());
  EXPECT_EQ(key_loader->GetKeyIdOrError(), on_load_future.Get());
}

TEST_F(UnexportableKeyLoaderTest, CreateFromWrappedKeyMultipleCallbacks) {
  std::vector<uint8_t> wrapped_key = GenerateNewKeyAndReturnWrappedKey();
  // A new key is still registered inside the service. Reset the service to
  // remove the key.
  ResetService();

  auto key_loader = UnexportableKeyLoader::CreateFromWrappedKey(
      service(), wrapped_key, kTaskPriority);

  std::array<base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>,
             5>
      on_load_futures;
  for (auto& future : on_load_futures) {
    key_loader->InvokeCallbackAfterKeyLoaded(future.GetCallback());
    EXPECT_FALSE(future.IsReady());
  }

  RunBackgroundTasks();
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kReady);
  EXPECT_OK(key_loader->GetKeyIdOrError());
  for (auto& future : on_load_futures) {
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(key_loader->GetKeyIdOrError(), future.Get());
  }
}

TEST_F(UnexportableKeyLoaderTest, CreateWithNewKey) {
  auto key_loader = UnexportableKeyLoader::CreateWithNewKey(
      service(), kAcceptableAlgorithms, kTaskPriority);
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kLoading);
  EXPECT_THAT(key_loader->GetKeyIdOrError(),
              ErrorIs(ServiceError::kKeyNotReady));

  base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>
      on_load_future;
  key_loader->InvokeCallbackAfterKeyLoaded(on_load_future.GetCallback());
  EXPECT_FALSE(on_load_future.IsReady());

  RunBackgroundTasks();
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kReady);
  EXPECT_OK(key_loader->GetKeyIdOrError());
  EXPECT_TRUE(on_load_future.IsReady());
  EXPECT_EQ(key_loader->GetKeyIdOrError(), on_load_future.Get());
}

TEST_F(UnexportableKeyLoaderTest, CreateWithNewKeyFailure) {
  DisableKeyProvider();
  auto key_loader = UnexportableKeyLoader::CreateWithNewKey(
      service(), kAcceptableAlgorithms, kTaskPriority);
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kLoading);
  EXPECT_THAT(key_loader->GetKeyIdOrError(),
              ErrorIs(ServiceError::kKeyNotReady));

  RunBackgroundTasks();
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kReady);
  EXPECT_THAT(key_loader->GetKeyIdOrError(),
              ErrorIs(ServiceError::kNoKeyProvider));
}

TEST_F(UnexportableKeyLoaderTest, SignDataAfterLoading) {
  auto key_loader = UnexportableKeyLoader::CreateWithNewKey(
      service(), kAcceptableAlgorithms, kTaskPriority);

  base::test::TestFuture<ServiceErrorOr<std::vector<uint8_t>>> sign_future;
  key_loader->InvokeCallbackAfterKeyLoaded(base::BindLambdaForTesting(
      [&](ServiceErrorOr<UnexportableSigningKeyId> key_id_or_error) {
        ASSERT_OK(key_id_or_error);
        service().SignSlowlyAsync(*key_id_or_error,
                                  std::vector<uint8_t>({1, 2, 3}),
                                  kTaskPriority, sign_future.GetCallback());
      }));
  EXPECT_FALSE(sign_future.IsReady());
  RunBackgroundTasks();
  EXPECT_TRUE(sign_future.IsReady());
  EXPECT_OK(sign_future.Get());
}

TEST_F(UnexportableKeyLoaderTest, DeletionWhileLoading) {
  auto key_loader = UnexportableKeyLoader::CreateWithNewKey(
      service(), kAcceptableAlgorithms, kTaskPriority);
  EXPECT_EQ(key_loader->GetStateForTesting(),
            UnexportableKeyLoader::State::kLoading);

  base::test::TestFuture<ServiceErrorOr<UnexportableSigningKeyId>>
      on_load_future;
  key_loader->InvokeCallbackAfterKeyLoaded(on_load_future.GetCallback());
  EXPECT_FALSE(on_load_future.IsReady());

  key_loader.reset();
  EXPECT_TRUE(on_load_future.IsReady());
  EXPECT_THAT(on_load_future.Get(), ErrorIs(ServiceError::kOperationCancelled));

  // Run pending background tasks to avoid dangling references on test teardown.
  RunBackgroundTasks();
}

}  // namespace unexportable_keys
