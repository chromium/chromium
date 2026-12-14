// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/credential_selection_picker.pb.h"
#include "components/affiliations/core/browser/mock_affiliation_service.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_service.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/fake_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"
#include "url/gurl.h"

namespace actor {
namespace {

using ::testing::_;

std::unique_ptr<KeyedService> CreateMockAffiliationService(
    content::BrowserContext* context) {
  auto service = std::make_unique<
      testing::NiceMock<affiliations::MockAffiliationService>>();
  ON_CALL(*service, GetAffiliationsAndBranding(_, _))
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<1>(
          std::vector<affiliations::Facet>(), /*success=*/true));
  ON_CALL(*service, UpdateAffiliationsAndBranding(_, _))
      .WillByDefault(base::test::RunOnceCallbackRepeatedly<1>());
  return service;
}

// ExecutionEngine subclass that injects `MockActorLoginService` while leaving
// `PromptToSelectCredential()` real so prompts flow through `ActorTaskDelegate`
// (`ActorKeyedServiceAdapter`) end-to-end.
class TestLoginExecutionEngine : public ExecutionEngine {
 public:
  TestLoginExecutionEngine(ActorTask& task,
                           MockActorLoginService* login_service)
      : ExecutionEngine(task), login_service_(login_service) {}
  ~TestLoginExecutionEngine() override = default;

  actor_login::ActorLoginService& GetActorLoginService() override {
    return *login_service_;
  }

  favicon::FaviconService* GetFaviconService() override { return nullptr; }

 private:
  raw_ptr<MockActorLoginService> login_service_;
};

// `FakeTabContextSyncService` that supports `UploadPageContext()`, toggles
// Trusted Vault vs. ephemeral fallback, and captures uploaded payload bytes.
class FakeUploadingTabContextSyncService
    : public sync_tab_context::FakeTabContextSyncService {
 public:
  FakeUploadingTabContextSyncService() = default;
  ~FakeUploadingTabContextSyncService() override = default;

  void set_trusted_vault_enabled(bool enabled) {
    trusted_vault_enabled_ = enabled;
  }

  void set_upload_outcome(sync_tab_context::UploadOutcome outcome) {
    upload_outcome_ = outcome;
  }

  void set_defer_upload_completion(bool defer) {
    defer_upload_completion_ = defer;
  }

  std::optional<sync_tab_context::ContainerId> CreateContainer() override {
    if (!trusted_vault_enabled_) {
      return std::nullopt;
    }
    return FakeTabContextSyncService::CreateContainer();
  }

  std::optional<sync_tab_context::ContainerId>
  CreateContainerPossiblyUnencryptedEphemeral() override {
    return FakeTabContextSyncService::CreateContainer();
  }

  using UploadCallback =
      base::OnceCallback<void(sync_tab_context::UploadOutcome)>;

  void UploadPageContext(const sync_tab_context::ContainerId& container_id,
                         const std::string& entry_id,
                         std::string page_context,
                         UploadCallback callback) override {
    last_container_id_ = container_id;
    last_entry_id_ = entry_id;
    last_payload_ = std::move(page_context);
    if (defer_upload_completion_) {
      pending_upload_callback_.SetValue(std::move(callback));
      return;
    }
    std::move(callback).Run(upload_outcome_);
  }

  void WaitForUploadStarted() { ASSERT_TRUE(pending_upload_callback_.Wait()); }

  void CompleteDeferredUpload(sync_tab_context::UploadOutcome outcome) {
    ASSERT_TRUE(pending_upload_callback_.IsReady());
    pending_upload_callback_.Take().Run(outcome);
  }

  const std::optional<sync_tab_context::ContainerId>& last_container_id()
      const {
    return last_container_id_;
  }
  const std::string& last_entry_id() const { return last_entry_id_; }
  const std::string& last_payload() const { return last_payload_; }

 private:
  bool trusted_vault_enabled_ = true;
  sync_tab_context::UploadOutcome upload_outcome_ =
      sync_tab_context::UploadOutcome::kSucceeded;
  bool defer_upload_completion_ = false;
  std::optional<sync_tab_context::ContainerId> last_container_id_;
  std::string last_entry_id_;
  std::string last_payload_;
  base::test::TestFuture<UploadCallback> pending_upload_callback_;
};

class FakeTransportSession : public stream_transport::TransportSession {
 public:
  explicit FakeTransportSession(std::string_view session_id)
      : session_id_(session_id) {}
  ~FakeTransportSession() override = default;

  std::string_view GetSessionId() const override { return session_id_; }

  base::expected<void, stream_transport::SendUpstreamMessageError>
  SendUpstreamMessage(stream_transport::PayloadType payload_type,
                      const google::protobuf::MessageLite& message) override {
    EXPECT_EQ(payload_type, stream_transport::PayloadType::kActuation);
    proto::BrowserToServerPayload upstream;
    EXPECT_TRUE(upstream.ParseFromString(message.SerializeAsString()));
    sent_messages_.SetValue(std::move(upstream));
    return {};
  }

  void OnWakeMessage(stream_transport::PayloadType payload_type,
                     std::string_view serialized_payload) override {}

  void Close() override {}

  proto::BrowserToServerPayload TakeNextMessage() {
    return sent_messages_.Take();
  }

 private:
  std::string session_id_;
  base::test::TestFuture<proto::BrowserToServerPayload> sent_messages_{
      base::test::TestFutureMode::kQueue};
};

class ActorKeyedServiceAdapterCredentialSelectionBrowserTest
    : public ActorToolsTest {
 public:
  ActorKeyedServiceAdapterCredentialSelectionBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {password_manager::features::kActorLogin,
         password_manager::features::kBiometricTouchToFill,
         features::kGlicActor, syncer::kSyncEncryptedTabContext},
        /*disabled_features=*/
        {kGlicCrossOriginNavigationGating,
         features::kFedCmEmbedderInitiatedLogin});
  }
  ~ActorKeyedServiceAdapterCredentialSelectionBrowserTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    ActorToolsTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  IdentityTestEnvironmentProfileAdaptor::
                      SetIdentityTestEnvironmentFactoriesOnBrowserContext(
                          context);
                  AffiliationServiceFactory::GetInstance()->SetTestingFactory(
                      context,
                      base::BindRepeating(&CreateMockAffiliationService));
                  TabContextSyncServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindRepeating(
                              [](content::BrowserContext*)
                                  -> std::unique_ptr<KeyedService> {
                                return std::make_unique<
                                    FakeUploadingTabContextSyncService>();
                              }));
                }));
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(GetProfile());
    signin::IdentityTestEnvironment* identity_test_env =
        identity_test_env_adaptor_->identity_test_env();
    if (!identity_test_env->identity_manager()->HasPrimaryAccount(
            signin::ConsentLevel::kSignin)) {
      identity_test_env->MakePrimaryAccountAvailable(
          "user@example.com", signin::ConsentLevel::kSignin);
    }
    primary_gaia_id_ =
        identity_test_env->identity_manager()
            ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
            .gaia.ToString();
    ASSERT_FALSE(primary_gaia_id_.empty());

    tab_context_service_ = static_cast<FakeUploadingTabContextSyncService*>(
        TabContextSyncServiceFactory::GetForProfile(GetProfile()));
    ASSERT_TRUE(tab_context_service_);

    factory_ = std::make_unique<ChromeActuationTransportHandlerFactory>(
        &actor_keyed_service());
    session_ = std::make_unique<FakeTransportSession>("cred-yield-session");
    handler_ = factory_->OnNewSession(session_.get());
    ASSERT_TRUE(handler_);
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    session_.reset();
    ActorToolsTest::TearDownOnMainThread();
    factory_.reset();
    identity_test_env_adaptor_.reset();
    tab_context_service_ = nullptr;
  }

 protected:
  void SendDownstream(const proto::ServerToBrowserPayload& downstream) {
    handler_->OnMessage(stream_transport::PayloadType::kActuation,
                        downstream.SerializeAsString());
  }

  void StartTransportTaskBoundToActiveTab(std::string_view server_task_id) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id("req_start");
    proto::TargetSurface* surface =
        downstream.mutable_start_task()->add_target_surfaces();
    surface->set_tab_id(
        ActorSurfaceHandle::From(active_tab()->GetHandle()).raw_value());
    surface->set_execution_mode(proto::TargetSurface::HEADED);

    SendDownstream(downstream);
    const proto::BrowserToServerPayload start_reply =
        session_->TakeNextMessage();
    ASSERT_TRUE(start_reply.has_start_task());
    ASSERT_EQ(start_reply.start_task().status(),
              proto::StartTaskResponse::STATUS_OK);
  }

  void SendAttemptLoginAction(std::string_view server_task_id,
                              std::string_view request_id) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id(std::string(request_id));
    proto::PerformActionsRequest* act = downstream.mutable_perform_actions();
    act->mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    act->add_actions()->mutable_attempt_login()->set_tab_id(
        ActorSurfaceHandle::From(active_tab()->GetHandle()).raw_value());
    SendDownstream(downstream);
  }

  void SendZeroWaitAction(std::string_view server_task_id,
                          std::string_view request_id) {
    proto::ServerToBrowserPayload downstream;
    downstream.set_task_id(std::string(server_task_id));
    downstream.set_request_id(std::string(request_id));
    proto::PerformActionsRequest* act = downstream.mutable_perform_actions();
    act->mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    act->add_actions()->mutable_wait()->set_wait_time_ms(0);
    SendDownstream(downstream);
  }

  void ConfigureTwoCredentials(const GURL& url) {
    actor_login::Credential first = MakeTestCredential(
        u"alice@example.com", url, /*immediately_available_to_login=*/true);
    first.id = actor_login::Credential::Id(101);
    actor_login::Credential second = MakeTestCredential(
        u"bob@example.com", url, /*immediately_available_to_login=*/true);
    second.id = actor_login::Credential::Id(202);
    mock_login_service_.SetCredentials(
        std::vector<actor_login::Credential>{first, second});
    mock_login_service_.SetLoginStatus(
        actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled);
  }

  MockActorLoginService& mock_login_service() { return mock_login_service_; }
  FakeUploadingTabContextSyncService& tab_context_service() {
    return *tab_context_service_;
  }
  FakeTransportSession& session() { return *session_; }
  const std::string& primary_gaia_id() const { return primary_gaia_id_; }

 private:
  autofill::test::AutofillBrowserTestEnvironment autofill_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  MockActorLoginService mock_login_service_;
  ScopedExecutionEngineFactory execution_engine_factory_{base::BindRepeating(
      [](MockActorLoginService* login_service,
         ActorTask& task) -> std::unique_ptr<ExecutionEngine> {
        return std::make_unique<TestLoginExecutionEngine>(task, login_service);
      },
      base::Unretained(&mock_login_service_))};
  std::string primary_gaia_id_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<FakeUploadingTabContextSyncService> tab_context_service_ = nullptr;
  std::unique_ptr<ChromeActuationTransportHandlerFactory> factory_;
  std::unique_ptr<FakeTransportSession> session_;
  std::unique_ptr<stream_transport::TransportHandler> handler_;
};

IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterCredentialSelectionBrowserTest,
    AttemptLoginYieldsAndResolvesAllowAlwaysWithRetryOnInvalidChoice) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ConfigureTwoCredentials(url);

  StartTransportTaskBoundToActiveTab("task-allow-always");
  const base::Time request_time = base::Time::Now();
  SendAttemptLoginAction("task-allow-always", "req_login");

  // Wait for STATUS_YIELDED_TO_USER on the wire.
  const proto::BrowserToServerPayload yield_msg = session().TakeNextMessage();
  const base::Time after_yield_time = base::Time::Now();
  EXPECT_EQ(yield_msg.request_id(), "req_login");
  ASSERT_TRUE(yield_msg.has_perform_actions());
  EXPECT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  ASSERT_TRUE(yield_msg.perform_actions().has_user_yield());
  const proto::UserYield& user_yield = yield_msg.perform_actions().user_yield();
  ASSERT_TRUE(user_yield.has_credential_selection());

  // Verify TabContextItemRef and encrypted picker payload contents.
  const proto::TabContextItemRef& ref =
      user_yield.credential_selection().tab_context_item();
  ASSERT_TRUE(tab_context_service().last_container_id().has_value());
  EXPECT_EQ(ref.encryption_scheme(),
            proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  EXPECT_EQ(
      ref.container_id(),
      tab_context_service().last_container_id()->value().AsLowercaseString());
  EXPECT_EQ(ref.item_id(), tab_context_service().last_entry_id());
  EXPECT_EQ(ref.obfuscated_gaia_id(), primary_gaia_id());

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(tab_context_service().last_payload()));
  ASSERT_EQ(picker.choices_size(), 2);
  EXPECT_EQ(picker.choices(0).username(), "alice@example.com");
  EXPECT_EQ(picker.choices(1).username(), "bob@example.com");
  EXPECT_EQ(picker.expire_time().seconds(),
            user_yield.expiration_timestamp_sec());
  const base::Time expiration = base::Time::FromSecondsSinceUnixEpoch(
      user_yield.expiration_timestamp_sec());
  EXPECT_GE(expiration, request_time + base::Hours(24) - base::Seconds(1));
  EXPECT_LE(expiration, after_yield_time + base::Hours(24));

  // Invalid choice ID returns STATUS_INVALID_ANSWER without filling login.
  proto::ServerToBrowserPayload invalid_resolve;
  invalid_resolve.set_task_id("task-allow-always");
  invalid_resolve.set_request_id("req_resolve_invalid");
  invalid_resolve.mutable_resolve_yield()->set_yield_id(user_yield.yield_id());
  invalid_resolve.mutable_resolve_yield()
      ->mutable_credential_selection()
      ->set_opaque_choice_id("not-a-valid-choice");
  SendDownstream(invalid_resolve);

  const proto::BrowserToServerPayload invalid_reply =
      session().TakeNextMessage();
  EXPECT_EQ(invalid_reply.request_id(), "req_resolve_invalid");
  ASSERT_TRUE(invalid_reply.has_resolve_yield());
  EXPECT_EQ(invalid_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(mock_login_service().last_credential_used().has_value());

  // Valid allow-always choice fills the chosen credential and finishes Act().
  proto::ServerToBrowserPayload valid_resolve;
  valid_resolve.set_task_id("task-allow-always");
  valid_resolve.set_request_id("req_resolve_valid");
  valid_resolve.mutable_resolve_yield()->set_yield_id(user_yield.yield_id());
  valid_resolve.mutable_resolve_yield()
      ->mutable_observation_config()
      ->set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  valid_resolve.mutable_resolve_yield()
      ->mutable_credential_selection()
      ->set_opaque_choice_id(picker.choices(1).allow_always_choice_id());
  SendDownstream(valid_resolve);

  const proto::BrowserToServerPayload resolve_reply =
      session().TakeNextMessage();
  EXPECT_EQ(resolve_reply.request_id(), "req_resolve_valid");
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  ASSERT_TRUE(mock_login_service().last_credential_used().has_value());
  EXPECT_EQ(mock_login_service().last_credential_used()->username,
            u"bob@example.com");
  EXPECT_TRUE(mock_login_service().last_permission_was_permanent());
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceAdapterCredentialSelectionBrowserTest,
                       AttemptLoginYieldAllowOnceWithEphemeralFallbackTtl) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ConfigureTwoCredentials(url);
  tab_context_service().set_trusted_vault_enabled(false);

  StartTransportTaskBoundToActiveTab("task-ephemeral");
  const base::Time request_time = base::Time::Now();
  SendAttemptLoginAction("task-ephemeral", "req_login");

  const proto::BrowserToServerPayload yield_msg = session().TakeNextMessage();
  const base::Time after_yield_time = base::Time::Now();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const proto::UserYield& user_yield = yield_msg.perform_actions().user_yield();

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(tab_context_service().last_payload()));
  ASSERT_EQ(picker.choices_size(), 2);
  EXPECT_EQ(picker.expire_time().seconds(),
            user_yield.expiration_timestamp_sec());
  const base::Time expiration = base::Time::FromSecondsSinceUnixEpoch(
      user_yield.expiration_timestamp_sec());
  EXPECT_GE(expiration, request_time + base::Minutes(30) - base::Seconds(1));
  EXPECT_LE(expiration, after_yield_time + base::Minutes(30));

  proto::ServerToBrowserPayload resolve;
  resolve.set_task_id("task-ephemeral");
  resolve.set_request_id("req_resolve_once");
  resolve.mutable_resolve_yield()->set_yield_id(user_yield.yield_id());
  resolve.mutable_resolve_yield()->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  resolve.mutable_resolve_yield()
      ->mutable_credential_selection()
      ->set_opaque_choice_id(picker.choices(0).allow_once_choice_id());
  SendDownstream(resolve);

  const proto::BrowserToServerPayload resolve_reply =
      session().TakeNextMessage();
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  ASSERT_TRUE(mock_login_service().last_credential_used().has_value());
  EXPECT_EQ(mock_login_service().last_credential_used()->username,
            u"alice@example.com");
  EXPECT_FALSE(mock_login_service().last_permission_was_permanent());
}

IN_PROC_BROWSER_TEST_F(ActorKeyedServiceAdapterCredentialSelectionBrowserTest,
                       AttemptLoginYieldDeniedReturnsActionFailedAndKeepsTask) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ConfigureTwoCredentials(url);

  StartTransportTaskBoundToActiveTab("task-denied");
  SendAttemptLoginAction("task-denied", "req_login");

  const proto::BrowserToServerPayload yield_msg = session().TakeNextMessage();
  ASSERT_EQ(yield_msg.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  proto::ServerToBrowserPayload resolve;
  resolve.set_task_id("task-denied");
  resolve.set_request_id("req_resolve_denied");
  resolve.mutable_resolve_yield()->set_yield_id(
      yield_msg.perform_actions().user_yield().yield_id());
  resolve.mutable_resolve_yield()->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  resolve.mutable_resolve_yield()->mutable_credential_selection()->set_denied(
      true);
  SendDownstream(resolve);

  const proto::BrowserToServerPayload resolve_reply =
      session().TakeNextMessage();
  ASSERT_TRUE(resolve_reply.has_resolve_yield());
  EXPECT_EQ(resolve_reply.resolve_yield().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_reply.resolve_yield().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(
      resolve_reply.resolve_yield().perform_actions().action_status_code(),
      static_cast<int32_t>(
          mojom::ActionResultCode::kLoginNoCredentialsAvailable));
  EXPECT_FALSE(mock_login_service().last_credential_used().has_value());

  // Task remains alive so the caller can recover with follow-up actions.
  SendZeroWaitAction("task-denied", "req_followup_wait");
  const proto::BrowserToServerPayload followup_reply =
      session().TakeNextMessage();
  EXPECT_EQ(followup_reply.request_id(), "req_followup_wait");
  ASSERT_TRUE(followup_reply.has_perform_actions());
  EXPECT_EQ(followup_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterCredentialSelectionBrowserTest,
    AttemptLoginUploadFailureDeclinesActionAndKeepsTaskAlive) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ConfigureTwoCredentials(url);
  tab_context_service().set_upload_outcome(
      sync_tab_context::UploadOutcome::kFailed);

  StartTransportTaskBoundToActiveTab("task-upload-fail");
  SendAttemptLoginAction("task-upload-fail", "req_login");

  const proto::BrowserToServerPayload act_reply = session().TakeNextMessage();
  EXPECT_TRUE(tab_context_service().last_container_id().has_value());
  EXPECT_FALSE(tab_context_service().last_payload().empty());
  EXPECT_EQ(act_reply.request_id(), "req_login");
  ASSERT_TRUE(act_reply.has_perform_actions());
  EXPECT_EQ(act_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(act_reply.perform_actions().action_status_code(),
            static_cast<int32_t>(
                mojom::ActionResultCode::kLoginNoCredentialsAvailable));
  EXPECT_FALSE(mock_login_service().last_credential_used().has_value());

  // Task remains alive so the caller can fall back to manual recovery.
  SendZeroWaitAction("task-upload-fail", "req_followup_wait");
  const proto::BrowserToServerPayload followup_reply =
      session().TakeNextMessage();
  EXPECT_EQ(followup_reply.request_id(), "req_followup_wait");
  ASSERT_TRUE(followup_reply.has_perform_actions());
  EXPECT_EQ(followup_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

IN_PROC_BROWSER_TEST_F(
    ActorKeyedServiceAdapterCredentialSelectionBrowserTest,
    AttemptLoginPauseDuringUploadDeliversPausedAndAllowsResume) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ConfigureTwoCredentials(url);
  tab_context_service().set_defer_upload_completion(true);

  StartTransportTaskBoundToActiveTab("task-pause-upload");
  SendAttemptLoginAction("task-pause-upload", "req_login");
  tab_context_service().WaitForUploadStarted();

  // Pause while upload is in flight.
  proto::ServerToBrowserPayload pause;
  pause.set_task_id("task-pause-upload");
  pause.set_request_id("req_pause");
  pause.mutable_pause_task()->set_reason(
      proto::PauseTaskRequest::USER_REQUESTED);
  SendDownstream(pause);

  // Expect both PauseTaskResponse(STATUS_OK) and
  // PerformActionsResponse(STATUS_TASK_PAUSED_BY_USER) (in either order).
  const proto::BrowserToServerPayload msg1 = session().TakeNextMessage();
  const proto::BrowserToServerPayload msg2 = session().TakeNextMessage();
  bool saw_pause_ok = false;
  bool saw_act_paused = false;
  for (const proto::BrowserToServerPayload* msg : {&msg1, &msg2}) {
    if (msg->has_pause_task()) {
      EXPECT_EQ(msg->request_id(), "req_pause");
      EXPECT_EQ(msg->pause_task().status(),
                proto::PauseTaskResponse::STATUS_OK);
      saw_pause_ok = true;
    } else if (msg->has_perform_actions()) {
      EXPECT_EQ(msg->request_id(), "req_login");
      EXPECT_EQ(msg->perform_actions().status(),
                proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER);
      saw_act_paused = true;
    }
  }
  EXPECT_TRUE(saw_pause_ok);
  EXPECT_TRUE(saw_act_paused);

  // Completing the deferred upload after pause must not emit a zombie yield.
  // Flush the single-hop upload completion and the `ActorTask::OnFinishedAct`
  // callback posted by `ExecutionEngine::CancelOngoingAct` during `PauseTask`
  // before resuming and calling `Act` again (see crbug.com/472322151:
  // `PauseTask` and `ResumeTask(OBSERVATION_LEVEL_NONE)` both reply
  // synchronously, so without draining here the stale `OnFinishedAct` races
  // with the follow-up `Act`). `FakeTransportSession`'s queued `TestFuture`
  // surfaces any stray yield on the next `TakeNextMessage()` or fails on
  // destruction.
  tab_context_service().CompleteDeferredUpload(
      sync_tab_context::UploadOutcome::kSucceeded);
  WaitForPostedTask();

  proto::ServerToBrowserPayload resume;
  resume.set_task_id("task-pause-upload");
  resume.set_request_id("req_resume");
  resume.mutable_resume_task()->mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  SendDownstream(resume);
  const proto::BrowserToServerPayload resume_reply =
      session().TakeNextMessage();
  ASSERT_TRUE(resume_reply.has_resume_task());
  EXPECT_EQ(resume_reply.resume_task().status(),
            proto::ResumeTaskResponse::STATUS_OK);

  SendZeroWaitAction("task-pause-upload", "req_after_resume");
  const proto::BrowserToServerPayload followup_reply =
      session().TakeNextMessage();
  EXPECT_EQ(followup_reply.request_id(), "req_after_resume");
  ASSERT_TRUE(followup_reply.has_perform_actions());
  EXPECT_EQ(followup_reply.perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

}  // namespace
}  // namespace actor
