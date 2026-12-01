// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/cdm/fuchsia/fuchsia_cdm.h"

#include <fuchsia/media/drm/cpp/fidl.h>
#include <fuchsia/media/drm/cpp/fidl_test_base.h>
#include <lib/fidl/cpp/binding.h>
#include <lib/fidl/cpp/interface_handle.h>
#include <lib/fidl/cpp/interface_request.h>
#include <lib/fpromise/result.h>
#include <zircon/errors.h>
#include <zircon/types.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "media/base/cdm_callback_promise.h"
#include "media/base/cdm_factory.h"
#include "media/base/cdm_promise.h"
#include "media/base/content_decryption_module.h"
#include "media/base/eme_constants.h"
#include "media/base/mock_filters.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

namespace {

namespace drm = ::fuchsia::media::drm;

using ::testing::_;
using ::testing::StrictMock;

void FailOnReject(CdmPromise::Exception, uint32_t, const std::string& msg) {
  FAIL() << msg;
}

std::unique_ptr<SimpleCdmPromise> MakeResolvedPromise(
    base::OnceClosure on_resolve) {
  return std::make_unique<CdmCallbackPromise<>>(std::move(on_resolve),
                                                base::BindOnce(&FailOnReject));
}

template <typename... ResolveArgs>
std::unique_ptr<CdmPromiseTemplate<ResolveArgs...>> MakeRejectedPromise(
    base::OnceClosure on_reject) {
  return std::make_unique<CdmCallbackPromise<ResolveArgs...>>(
      base::BindOnce([](const ResolveArgs&...) { FAIL(); }),
      base::BindOnce([](base::OnceClosure cb, CdmPromise::Exception, uint32_t,
                        const std::string&) { std::move(cb).Run(); },
                     std::move(on_reject)));
}

class FakeLicenseSession final : public drm::testing::LicenseSession_TestBase {
 public:
  explicit FakeLicenseSession(
      std::optional<drm::Error> initial_error = std::nullopt)
      : next_error_(initial_error) {}
  ~FakeLicenseSession() override = default;

  void Bind(fidl::InterfaceRequest<drm::LicenseSession> request) {
    binding_.Bind(std::move(request));
  }

  bool is_bound() const { return binding_.is_bound(); }

  void set_next_error(drm::Error error) { next_error_ = error; }

  void SendOnReady() { binding_.events().OnReady(); }

  // drm::testing::LicenseSession_TestBase:
  void NotImplemented_(const std::string& name) override { FAIL() << name; }

  void GenerateLicenseRequest(
      drm::LicenseInitData init_data,
      GenerateLicenseRequestCallback callback) override {
    Respond(std::move(callback));
  }

  void GenerateLicenseRelease(
      GenerateLicenseReleaseCallback callback) override {
    Respond(std::move(callback));
  }

  void ProcessLicenseResponse(
      drm::LicenseServerMessage response,
      ProcessLicenseResponseCallback callback) override {
    Respond(std::move(callback));
  }

 private:
  template <typename Callback>
  void Respond(Callback callback) {
    if (next_error_.has_value()) {
      callback(fpromise::error(*std::exchange(next_error_, std::nullopt)));
      return;
    }
    callback(fpromise::ok());
  }

  fidl::Binding<drm::LicenseSession> binding_{this};
  std::optional<drm::Error> next_error_;
};

class FakeContentDecryptionModule final
    : public drm::testing::ContentDecryptionModule_TestBase {
 public:
  enum class LoadSessionBehavior {
    kSucceed,
    kFail,
    kDefer,
  };

  FakeContentDecryptionModule() = default;
  ~FakeContentDecryptionModule() override = default;

  fidl::InterfaceHandle<drm::ContentDecryptionModule> NewHandle() {
    return binding_.NewBinding();
  }

  void SendOnProvisioned() { binding_.events().OnProvisioned(); }

  void Close(zx_status_t status = ZX_ERR_PEER_CLOSED) {
    binding_.Close(status);
  }

  FakeLicenseSession& last_session() { return sessions_.back(); }

  FakeLicenseSession& session(size_t index) { return sessions_[index]; }

  size_t sessions_count() const { return sessions_.size(); }

  void set_next_session_error(drm::Error error) { next_session_error_ = error; }

  void set_load_session_behavior(LoadSessionBehavior behavior) {
    load_session_behavior_ = behavior;
  }

  size_t pending_cert_callbacks_count() const {
    return pending_cert_callbacks_.size();
  }

  // drm::testing::ContentDecryptionModule_TestBase:
  void NotImplemented_(const std::string& name) override { FAIL() << name; }

  void SetServerCertificate(std::vector<uint8_t> certificate,
                            SetServerCertificateCallback callback) override {
    pending_cert_callbacks_.push_back(std::move(callback));
  }

  void CreateLicenseSession(
      drm::LicenseSessionType session_type,
      fidl::InterfaceRequest<drm::LicenseSession> session_request,
      CreateLicenseSessionCallback callback) override {
    FakeLicenseSession& session = sessions_.emplace_back(
        std::exchange(next_session_error_, std::nullopt));
    // Reply on the CDM channel before binding `session` so `OnCreateSession`
    // runs before any `LicenseSession` responses arrive.
    callback("session_" + base::NumberToString(next_session_id_++));
    session.Bind(std::move(session_request));
  }

  void LoadLicenseSession(
      std::string session_id,
      fidl::InterfaceRequest<drm::LicenseSession> session_request) override {
    switch (load_session_behavior_) {
      case LoadSessionBehavior::kSucceed: {
        FakeLicenseSession& session = sessions_.emplace_back();
        session.Bind(std::move(session_request));
        session.SendOnReady();
        break;
      }
      case LoadSessionBehavior::kFail:
        session_request.Close(ZX_ERR_NOT_FOUND);
        break;
      case LoadSessionBehavior::kDefer: {
        FakeLicenseSession& session = sessions_.emplace_back();
        session.Bind(std::move(session_request));
        break;
      }
    }
  }

 private:
  fidl::Binding<drm::ContentDecryptionModule> binding_{this};
  std::deque<FakeLicenseSession> sessions_;
  int next_session_id_ = 1;
  std::optional<drm::Error> next_session_error_;
  LoadSessionBehavior load_session_behavior_ = LoadSessionBehavior::kSucceed;
  std::vector<SetServerCertificateCallback> pending_cert_callbacks_;
};

}  // namespace

class FuchsiaCdmTest : public testing::Test {
 public:
  FuchsiaCdmTest() {
    drm::ContentDecryptionModulePtr cdm_ptr;
    cdm_ptr.Bind(fake_cdm_.NewHandle());

    FuchsiaCdm::SessionCallbacks callbacks;
    callbacks.message_cb = base::BindRepeating(&MockCdmClient::OnSessionMessage,
                                               base::Unretained(&cdm_client_));
    callbacks.closed_cb = base::BindRepeating(&MockCdmClient::OnSessionClosed,
                                              base::Unretained(&cdm_client_));
    callbacks.keys_change_cb = base::BindRepeating(
        &MockCdmClient::OnSessionKeysChange, base::Unretained(&cdm_client_));
    callbacks.expiration_update_cb =
        base::BindRepeating(&MockCdmClient::OnSessionExpirationUpdate,
                            base::Unretained(&cdm_client_));

    cdm_ = base::MakeRefCounted<FuchsiaCdm>(
        std::move(cdm_ptr), ready_future_.GetCallback(), std::move(callbacks));
  }

  ~FuchsiaCdmTest() override = default;

 protected:
  void ProvisionCdm() {
    fake_cdm_.SendOnProvisioned();
    EXPECT_EQ(ready_future_.Take(),
              std::make_tuple(true, CreateCdmStatus::kSuccess));
  }

  std::string CreateSession() {
    base::test::TestFuture<std::string> session_future;
    cdm_->CreateSessionAndGenerateRequest(
        CdmSessionType::kTemporary, EmeInitDataType::CENC, {1, 2, 3},
        std::make_unique<CdmCallbackPromise<std::string>>(
            session_future.GetCallback<const std::string&>(),
            base::BindOnce(&FailOnReject)));
    return session_future.Take();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  FakeContentDecryptionModule fake_cdm_;
  StrictMock<MockCdmClient> cdm_client_;
  base::test::TestFuture<bool, CreateCdmStatus> ready_future_;
  scoped_refptr<FuchsiaCdm> cdm_;
};

TEST_F(FuchsiaCdmTest, ConnectionErrorDestroysCdmDuringClearPromises) {
  base::test::TestFuture<void> first_rejected;
  base::test::TestFuture<void> second_rejected;
  // Reset `cdm_` in both rejection callbacks so whichever promise
  // `CdmPromiseAdapter::Clear()` rejects first drops the last external ref.
  cdm_->SetServerCertificate(
      {1}, MakeRejectedPromise(base::BindLambdaForTesting([&]() {
        cdm_.reset();
        first_rejected.GetCallback().Run();
      })));
  cdm_->SetServerCertificate(
      {2}, MakeRejectedPromise(base::BindLambdaForTesting([&]() {
        cdm_.reset();
        second_rejected.GetCallback().Run();
      })));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_cdm_.pending_cert_callbacks_count() == 2u; }));

  fake_cdm_.Close();
  EXPECT_TRUE(first_rejected.Wait());
  EXPECT_TRUE(second_rejected.Wait());
  EXPECT_EQ(ready_future_.Take(),
            std::make_tuple(false, CreateCdmStatus::kDisconnectionError));
}

TEST_F(FuchsiaCdmTest, GenerateLicenseRequestErrorDestroysCdmInRejectCallback) {
  ProvisionCdm();
  fake_cdm_.set_next_session_error(drm::Error::INTERNAL);

  base::test::TestFuture<void> closed;
  EXPECT_CALL(cdm_client_,
              OnSessionClosed(_, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() { closed.GetCallback().Run(); });

  base::test::TestFuture<void> rejected;
  cdm_->CreateSessionAndGenerateRequest(
      CdmSessionType::kTemporary, EmeInitDataType::CENC, {1, 2, 3},
      MakeRejectedPromise<std::string>(base::BindLambdaForTesting([&]() {
        cdm_.reset();
        rejected.GetCallback().Run();
      })));

  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(closed.Wait());
}

TEST_F(FuchsiaCdmTest, LicenseReleaseErrorDestroysCdmInRejectCallback) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  fake_cdm_.last_session().set_next_error(drm::Error::INTERNAL);

  base::test::TestFuture<void> closed;
  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() { closed.GetCallback().Run(); });

  base::test::TestFuture<void> rejected;
  cdm_->RemoveSession(session_id,
                      MakeRejectedPromise(base::BindLambdaForTesting([&]() {
                        cdm_.reset();
                        rejected.GetCallback().Run();
                      })));

  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(closed.Wait());
}

TEST_F(FuchsiaCdmTest, UpdateSessionReleaseAckDestroysCdmInResolveCallback) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  base::test::TestFuture<void> remove_future;
  cdm_->RemoveSession(session_id,
                      MakeResolvedPromise(remove_future.GetCallback()));
  ASSERT_TRUE(remove_future.Wait());

  base::test::TestFuture<void> closed;
  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() { closed.GetCallback().Run(); });

  base::test::TestFuture<void> updated;
  cdm_->UpdateSession(session_id, {1, 2},
                      MakeResolvedPromise(base::BindLambdaForTesting([&]() {
                        cdm_.reset();
                        updated.GetCallback().Run();
                      })));

  EXPECT_TRUE(updated.Wait());
  EXPECT_TRUE(closed.Wait());
}

TEST_F(FuchsiaCdmTest, CloseSessionDestroysCdmInClosedCallback) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([this]() { cdm_.reset(); });

  base::test::TestFuture<void> closed;
  cdm_->CloseSession(session_id, MakeResolvedPromise(closed.GetCallback()));
  EXPECT_TRUE(closed.Wait());
}

TEST_F(FuchsiaCdmTest, LoadSessionSuccess) {
  ProvisionCdm();

  base::test::TestFuture<std::string> loaded_session;
  cdm_->LoadSession(CdmSessionType::kPersistentLicense, "loaded_session",
                    std::make_unique<CdmCallbackPromise<std::string>>(
                        loaded_session.GetCallback<const std::string&>(),
                        base::BindOnce(&FailOnReject)));
  EXPECT_EQ(loaded_session.Take(), "loaded_session");

  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed("loaded_session", CdmSessionClosedReason::kInternalError))
      .Times(1);

  base::test::TestFuture<void> closed;
  cdm_->CloseSession("loaded_session",
                     MakeResolvedPromise(closed.GetCallback()));
  EXPECT_TRUE(closed.Wait());
}

TEST_F(FuchsiaCdmTest, LoadSessionFailureDestroysCdmInResolveCallback) {
  ProvisionCdm();
  fake_cdm_.set_load_session_behavior(
      FakeContentDecryptionModule::LoadSessionBehavior::kFail);

  base::test::TestFuture<std::string> loaded_session;
  cdm_->LoadSession(
      CdmSessionType::kPersistentLicense, "missing_session",
      std::make_unique<CdmCallbackPromise<std::string>>(
          base::BindLambdaForTesting([&](const std::string& session_id) {
            cdm_.reset();
            loaded_session.GetCallback<const std::string&>().Run(session_id);
          }),
          base::BindOnce(&FailOnReject)));

  EXPECT_EQ(loaded_session.Take(), std::string());
}

TEST_F(FuchsiaCdmTest, DestroyCdmWithPendingLoadSession) {
  ProvisionCdm();
  fake_cdm_.set_load_session_behavior(
      FakeContentDecryptionModule::LoadSessionBehavior::kDefer);

  base::test::TestFuture<void> rejected;
  cdm_->LoadSession(CdmSessionType::kPersistentLicense, "pending_session",
                    MakeRejectedPromise<std::string>(rejected.GetCallback()));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return fake_cdm_.sessions_count() == 1u; }));

  cdm_.reset();
  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !fake_cdm_.last_session().is_bound(); }));
}

TEST_F(FuchsiaCdmTest, ConnectionErrorCancelsPendingLoadSession) {
  ProvisionCdm();
  fake_cdm_.set_load_session_behavior(
      FakeContentDecryptionModule::LoadSessionBehavior::kDefer);

  base::test::TestFuture<void> rejected;
  cdm_->LoadSession(CdmSessionType::kPersistentLicense, "pending_session",
                    MakeRejectedPromise<std::string>(rejected.GetCallback()));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return fake_cdm_.sessions_count() == 1u; }));

  fake_cdm_.Close();
  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !fake_cdm_.last_session().is_bound(); }));
}

TEST_F(FuchsiaCdmTest, ConcurrentDuplicateLoadSessionRejectsSecond) {
  ProvisionCdm();
  fake_cdm_.set_load_session_behavior(
      FakeContentDecryptionModule::LoadSessionBehavior::kDefer);

  base::test::TestFuture<std::string> first_loaded;
  cdm_->LoadSession(CdmSessionType::kPersistentLicense, "dup_session",
                    std::make_unique<CdmCallbackPromise<std::string>>(
                        first_loaded.GetCallback<const std::string&>(),
                        base::BindOnce(&FailOnReject)));

  base::test::TestFuture<CdmPromise::Exception> second_rejected;
  cdm_->LoadSession(
      CdmSessionType::kPersistentLicense, "dup_session",
      std::make_unique<CdmCallbackPromise<std::string>>(
          base::BindOnce([](const std::string&) { FAIL(); }),
          base::BindLambdaForTesting([&](CdmPromise::Exception exception,
                                         uint32_t, const std::string&) {
            second_rejected.GetCallback().Run(exception);
          })));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return fake_cdm_.sessions_count() == 2u; }));

  fake_cdm_.session(0).SendOnReady();
  EXPECT_EQ(first_loaded.Take(), "dup_session");

  fake_cdm_.session(1).SendOnReady();
  EXPECT_EQ(second_rejected.Take(),
            CdmPromise::Exception::QUOTA_EXCEEDED_ERROR);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !fake_cdm_.session(1).is_bound(); }));

  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed("dup_session", CdmSessionClosedReason::kInternalError))
      .Times(1);

  base::test::TestFuture<void> closed;
  cdm_->CloseSession("dup_session", MakeResolvedPromise(closed.GetCallback()));
  EXPECT_TRUE(closed.Wait());
}

}  // namespace media
