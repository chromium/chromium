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

#include "base/fuchsia/mem_buffer_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread.h"
#include "media/base/callback_registry.h"
#include "media/base/cdm_callback_promise.h"
#include "media/base/cdm_context.h"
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

  void DeferRequests() { defer_requests_ = true; }

  void SendOnLicenseMessageGenerated(drm::LicenseMessage message) {
    binding_.events().OnLicenseMessageGenerated(std::move(message));
  }

  void SendOnKeyStatesChanged(std::vector<drm::KeyState> key_states) {
    binding_.events().OnKeyStatesChanged(std::move(key_states));
  }

  // drm::testing::LicenseSession_TestBase:
  void NotImplemented_(const std::string& name) override { FAIL() << name; }

  void GenerateLicenseRequest(
      drm::LicenseInitData init_data,
      GenerateLicenseRequestCallback callback) override {
    if (defer_requests_) {
      pending_generate_request_callbacks_.push_back(std::move(callback));
      return;
    }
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
  bool defer_requests_ = false;
  std::vector<GenerateLicenseRequestCallback>
      pending_generate_request_callbacks_;
};

class FakeContentDecryptionModule final
    : public drm::testing::ContentDecryptionModule_TestBase {
 public:
  enum class LoadSessionBehavior {
    kSucceed,
    kFail,
    kDefer,
  };

  enum class CreateSessionBehavior {
    kSucceed,
    kReturnEmptyId,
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

  bool is_bound() const { return binding_.is_bound(); }

  FakeLicenseSession& last_session() { return sessions_.back(); }

  FakeLicenseSession& session(size_t index) { return sessions_[index]; }

  size_t sessions_count() const { return sessions_.size(); }

  size_t decryptors_count() const { return decryptors_count_; }

  void set_next_session_error(drm::Error error) { next_session_error_ = error; }

  void set_load_session_behavior(LoadSessionBehavior behavior) {
    load_session_behavior_ = behavior;
  }

  void set_create_session_behavior(CreateSessionBehavior behavior) {
    create_session_behavior_ = behavior;
  }

  size_t pending_cert_callbacks_count() const {
    return pending_cert_callbacks_.size();
  }

  size_t pending_create_session_callbacks_count() const {
    return pending_create_session_callbacks_.size();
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
    switch (create_session_behavior_) {
      case CreateSessionBehavior::kSucceed: {
        FakeLicenseSession& session = sessions_.emplace_back(
            std::exchange(next_session_error_, std::nullopt));
        // Reply on the CDM channel before binding `session` so
        // `OnCreateSession` runs before any `LicenseSession` responses arrive.
        callback("session_" + base::NumberToString(next_session_id_++));
        session.Bind(std::move(session_request));
        break;
      }
      case CreateSessionBehavior::kReturnEmptyId: {
        // Defer `GenerateLicenseRequest` so `OnCreateSession` handles the
        // empty session id before any session channel response or error.
        FakeLicenseSession& session = sessions_.emplace_back();
        session.DeferRequests();
        session.Bind(std::move(session_request));
        callback(std::string());
        break;
      }
      case CreateSessionBehavior::kDefer: {
        FakeLicenseSession& session = sessions_.emplace_back();
        session.DeferRequests();
        session.Bind(std::move(session_request));
        pending_create_session_callbacks_.push_back(std::move(callback));
        break;
      }
    }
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

  void CreateDecryptor(drm::DecryptorParams params,
                       fidl::InterfaceRequest<fuchsia::media::StreamProcessor>
                           request) override {
    ++decryptors_count_;
  }

 private:
  fidl::Binding<drm::ContentDecryptionModule> binding_{this};
  std::deque<FakeLicenseSession> sessions_;
  size_t decryptors_count_ = 0;
  int next_session_id_ = 1;
  std::optional<drm::Error> next_session_error_;
  LoadSessionBehavior load_session_behavior_ = LoadSessionBehavior::kSucceed;
  CreateSessionBehavior create_session_behavior_ =
      CreateSessionBehavior::kSucceed;
  std::vector<SetServerCertificateCallback> pending_cert_callbacks_;
  std::vector<CreateLicenseSessionCallback> pending_create_session_callbacks_;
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

  // Calls CreateStreamDecryptor() on another thread, as media decoders do.
  // Joins that thread without running the main loop, so the CreateDecryptor()
  // task posted back to this thread is still pending on return.
  void CreateStreamDecryptorOnMediaThread() {
    base::Thread media_thread("Media");
    ASSERT_TRUE(media_thread.StartWithOptions(
        base::Thread::Options(base::MessagePumpType::IO, 0)));
    media_thread.task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          cdm_->CreateStreamDecryptor(/*secure_mode=*/false);
        }));
    media_thread.Stop();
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

TEST_F(FuchsiaCdmTest, CloseSessionReentrantInClosedCallback) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  base::test::TestFuture<void> inner_closed;
  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() {
        cdm_->CloseSession(session_id,
                           MakeResolvedPromise(inner_closed.GetCallback()));
      });

  base::test::TestFuture<void> outer_closed;
  cdm_->CloseSession(session_id,
                     MakeResolvedPromise(outer_closed.GetCallback()));
  EXPECT_TRUE(inner_closed.Wait());
  EXPECT_TRUE(outer_closed.Wait());
}

TEST_F(FuchsiaCdmTest, CreateSessionEmptyIdDestroysCdmInRejectCallback) {
  ProvisionCdm();
  fake_cdm_.set_create_session_behavior(
      FakeContentDecryptionModule::CreateSessionBehavior::kReturnEmptyId);

  base::test::TestFuture<void> rejected;
  cdm_->CreateSessionAndGenerateRequest(
      CdmSessionType::kTemporary, EmeInitDataType::CENC, {1, 2, 3},
      MakeRejectedPromise<std::string>(base::BindLambdaForTesting([&]() {
        cdm_.reset();
        rejected.GetCallback().Run();
      })));

  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !fake_cdm_.last_session().is_bound(); }));
}

TEST_F(FuchsiaCdmTest, DestroyCdmWithPendingCreateSession) {
  ProvisionCdm();
  fake_cdm_.set_create_session_behavior(
      FakeContentDecryptionModule::CreateSessionBehavior::kDefer);

  base::test::TestFuture<void> rejected;
  cdm_->CreateSessionAndGenerateRequest(
      CdmSessionType::kTemporary, EmeInitDataType::CENC, {1, 2, 3},
      MakeRejectedPromise<std::string>(rejected.GetCallback()));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return fake_cdm_.pending_create_session_callbacks_count() == 1u;
  }));

  cdm_.reset();
  EXPECT_TRUE(rejected.Wait());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !fake_cdm_.last_session().is_bound(); }));
}

TEST_F(
    FuchsiaCdmTest,
    OnKeyStatesChangedNotifiesNewKeyBeforeKeysChangeAndSurvivesCdmDestruction) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  base::test::TestFuture<CdmContext::Event> event_future;
  std::unique_ptr<CallbackRegistration> event_registration =
      cdm_->RegisterEventCB(event_future.GetRepeatingCallback());

  base::test::TestFuture<void> keys_changed;
  EXPECT_CALL(cdm_client_, OnSessionKeysChangeCalled(session_id, true))
      .WillOnce([&]() {
        event_registration.reset();
        cdm_.reset();
        keys_changed.GetCallback().Run();
      });

  base::test::TestFuture<void> closed;
  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() { closed.GetCallback().Run(); });

  drm::KeyState key_state;
  key_state.set_key_id(std::vector<uint8_t>{1, 2, 3, 4});
  key_state.set_status(drm::KeyStatus::USABLE);
  std::vector<drm::KeyState> key_states;
  key_states.push_back(std::move(key_state));
  fake_cdm_.last_session().SendOnKeyStatesChanged(std::move(key_states));

  EXPECT_TRUE(keys_changed.Wait());
  EXPECT_TRUE(closed.Wait());
  EXPECT_EQ(event_future.Take(), CdmContext::Event::kHasAdditionalUsableKey);
}

TEST_F(FuchsiaCdmTest, OnLicenseMessageGeneratedSurvivesSessionClose) {
  ProvisionCdm();
  const std::string session_id = CreateSession();

  base::test::TestFuture<void> closed_cb;
  EXPECT_CALL(
      cdm_client_,
      OnSessionClosed(session_id, CdmSessionClosedReason::kInternalError))
      .WillOnce([&]() { closed_cb.GetCallback().Run(); });

  base::test::TestFuture<void> close_promise;
  base::test::TestFuture<void> message_handled;
  EXPECT_CALL(cdm_client_,
              OnSessionMessage(session_id, CdmMessageType::LICENSE_REQUEST,
                               std::vector<uint8_t>{'m', 's', 'g'}))
      .WillOnce([&](const std::string& message_session_id, CdmMessageType,
                    const std::vector<uint8_t>&) {
        cdm_->CloseSession(message_session_id,
                           MakeResolvedPromise(close_promise.GetCallback()));
        EXPECT_EQ(message_session_id, session_id);
        message_handled.GetCallback().Run();
      });

  drm::LicenseMessage message;
  message.type = drm::LicenseMessageType::REQUEST;
  message.message = base::MemBufferFromString("msg", "test-license-message");
  fake_cdm_.last_session().SendOnLicenseMessageGenerated(std::move(message));

  EXPECT_TRUE(message_handled.Wait());
  EXPECT_TRUE(closed_cb.Wait());
  EXPECT_TRUE(close_promise.Wait());
}

TEST_F(FuchsiaCdmTest, CreateStreamDecryptorOnMediaThread) {
  ProvisionCdm();
  CreateStreamDecryptorOnMediaThread();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return fake_cdm_.decryptors_count() == 1u; }));
}

TEST_F(FuchsiaCdmTest, CreateStreamDecryptorAfterDisconnect) {
  fake_cdm_.Close();
  ASSERT_EQ(ready_future_.Take(),
            std::make_tuple(false, CreateCdmStatus::kDisconnectionError));
  CreateStreamDecryptorOnMediaThread();

  // Run the pending CreateDecryptor() task, which must drop the request.
  base::test::TestFuture<void> flushed;
  task_environment_.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                        flushed.GetCallback());
  EXPECT_TRUE(flushed.Wait());
}

TEST_F(FuchsiaCdmTest, CreateStreamDecryptorThenDestroyCdm) {
  ProvisionCdm();
  CreateStreamDecryptorOnMediaThread();
  cdm_.reset();

  // The fake reads every message queued on the channel before it sees the
  // close, so it would count a CreateDecryptor() sent from the media thread.
  ASSERT_TRUE(base::test::RunUntil([&]() { return !fake_cdm_.is_bound(); }));
  EXPECT_EQ(fake_cdm_.decryptors_count(), 0u);
}

}  // namespace media
