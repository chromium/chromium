// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/web_install/navigator_web_install.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/web_install/web_install.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits_impl.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_install_params.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_web_install_result.h"
#include "third_party/blink/renderer/core/dom/document_encoding_data.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/permissions_policy/permissions_policy_parser.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

namespace {

class MockWebInstallService : public mojom::blink::WebInstallService {
 public:
  MockWebInstallService() = default;
  ~MockWebInstallService() override = default;

  void BindHandle(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this, mojo::PendingReceiver<mojom::blink::WebInstallService>(
                             std::move(handle)));
  }

  // mojom::blink::WebInstallService impl:
  void IsInstalled(mojom::blink::ManifestInstallOptionsPtr options,
                   IsInstalledCallback callback) override {
    std::move(callback).Run(false);
  }

  void InstallFromManifest(mojom::blink::ManifestInstallOptionsPtr options,
                           InstallFromManifestCallback callback) override {
    CHECK(!manifest_callback_) << "Keep the tests simple: one call at a time.";
    manifest_options_ = std::move(options);
    manifest_callback_ = std::move(callback);
    manifest_called_.SetValue();
  }

  void ElementInstallFromManifest(
      mojom::blink::ManifestInstallOptionsPtr options,
      InstallFromManifestCallback callback) override {
    NOTIMPLEMENTED();
  }

  void WaitForManifestCall() { EXPECT_TRUE(manifest_called_.Wait()); }

  bool manifest_called() const { return manifest_called_.IsReady(); }

  const mojom::blink::ManifestInstallOptions* manifest_options() const {
    return manifest_options_.get();
  }

  void RespondToManifestInstallWithSuccess() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kSuccess);
    manifest_called_.Clear();
  }

  void RespondToManifestInstallWithAbortError() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kAbortError);
    manifest_called_.Clear();
  }

  void RespondToManifestInstallWithDataError() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kDataError);
    manifest_called_.Clear();
  }

  void RespondToManifestInstallWithMissingActivationError() {
    ASSERT_TRUE(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kMissingActivationError);
    manifest_called_.Clear();
  }

 private:
  mojo::ReceiverSet<mojom::blink::WebInstallService> receivers_;
  mojom::blink::ManifestInstallOptionsPtr manifest_options_;
  InstallFromManifestCallback manifest_callback_;
  base::test::TestFuture<void> manifest_called_;
};

}  // namespace

class NavigatorWebInstallTest : public testing::Test {
 public:
  NavigatorWebInstallTest()
      : holder_(std::make_unique<DummyPageHolder>()),
        handle_scope_(GetScriptState()->GetIsolate()),
        context_(GetScriptState()->GetContext()),
        context_scope_(context_) {}

  LocalFrame& GetFrame() { return holder_->GetFrame(); }

  ScriptState* GetScriptState() const {
    return ToScriptStateForMainWorld(&holder_->GetFrame());
  }

  Navigator* GetNavigator() { return GetFrame().DomWindow()->navigator(); }

 protected:
  void SetUp() override {
    // WebAppInstallation is disabled by default on Android. This test-only
    // override exercises implementation code without exposing the API on
    // Android or weakening the production CHECK.
    scoped_feature_list_.InitAndEnableFeature(features::kWebAppInstallation);

    GetFrame().Loader().CommitNavigation(
        WebNavigationParams::CreateWithEmptyHTMLForTesting(
            KURL("https://example.com")),
        /*extra_data=*/nullptr);
    test::RunPendingTasks();

    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_,
        BindRepeating(&MockWebInstallService::BindHandle,
                      Unretained(&mock_service_)));
  }

  void TearDown() override {
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_, {});
  }

  MockWebInstallService& mock_service() { return mock_service_; }

 private:
  test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  MockWebInstallService mock_service_;

  std::unique_ptr<DummyPageHolder> holder_;
  v8::HandleScope handle_scope_;
  v8::Local<v8::Context> context_;
  v8::Context::Scope context_scope_;
};

TEST_F(NavigatorWebInstallTest, Success) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  EXPECT_FALSE(mock_service().manifest_options());
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  // The manifest install flow resolves with an empty WebInstallResult
  // dictionary: success is reported but no manifest ID is exposed to the caller
  DummyExceptionStateForTesting conversion_exception_state;
  WebInstallResult* result = NativeValueTraits<WebInstallResult>::NativeValue(
      GetScriptState()->GetIsolate(), tester.Value().V8Value(),
      conversion_exception_state);
  ASSERT_FALSE(conversion_exception_state.HadException());
  ASSERT_TRUE(result);
}

TEST_F(NavigatorWebInstallTest, AbortError) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  EXPECT_FALSE(mock_service().manifest_options());
  mock_service().RespondToManifestInstallWithAbortError();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  auto* dom_exception = V8DOMException::ToWrappable(
      GetScriptState()->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "AbortError");
}

TEST_F(NavigatorWebInstallTest, DataError) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  EXPECT_FALSE(mock_service().manifest_options());
  mock_service().RespondToManifestInstallWithDataError();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  auto* dom_exception = V8DOMException::ToWrappable(
      GetScriptState()->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "DataError");
}

TEST_F(NavigatorWebInstallTest, BlockedInSandbox) {
  GetFrame().DomWindow()->GetSecurityContext().SetSandboxFlags(
      network::mojom::blink::WebSandboxFlags::kAll);

  DummyExceptionStateForTesting exception_state;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kSecurityError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
}

TEST_F(NavigatorWebInstallTest, BlockedByPermissionsPolicy) {
  network::ParsedPermissionsPolicy parsed_policy;
  DisallowFeature(network::mojom::PermissionsPolicyFeature::kWebAppInstallation,
                  parsed_policy);
  auto origin = SecurityOrigin::CreateFromString("https://example.com");
  GetFrame().DomWindow()->GetSecurityContext().SetPermissionsPolicy(
      network::PermissionsPolicy::CreateFromParsedPolicy(
          parsed_policy, origin->ToUrlOrigin()));

  DummyExceptionStateForTesting exception_state;
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kSecurityError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
}

TEST_F(NavigatorWebInstallTest, BlockedWithoutUserActivation) {
  DummyExceptionStateForTesting exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
}

TEST_F(NavigatorWebInstallTest, DetachedNavigator) {
  ScriptState* script_state = GetScriptState();
  Navigator* navigator = GetNavigator();
  GetFrame().Detach(FrameDetachType::kRemove);

  DummyExceptionStateForTesting exception_state;
  auto promise =
      NavigatorWebInstall::install(script_state, *navigator, exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
  EXPECT_FALSE(mock_service().manifest_called());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_Success) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/manifest.json"));
  EXPECT_FALSE(mock_service().manifest_options()->manifest_id);
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_WithIdSuccess) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");
  params->setManifestId("https://example.com/app/");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/manifest.json"));
  EXPECT_EQ(mock_service().manifest_options()->manifest_id,
            KURL("https://example.com/app/"));
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_RelativeManifestSuccess) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("/resources/manifest.json");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/resources/manifest.json"));
  EXPECT_FALSE(mock_service().manifest_options()->manifest_id);
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromManifest_RelativeManifestUsesDocumentBaseUrl) {
  GetFrame().GetDocument()->SetBaseURLOverride(
      KURL("https://example.com/resources/"));
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("manifest.json");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/resources/manifest.json"));
  EXPECT_FALSE(mock_service().manifest_options()->manifest_id);
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromManifest_RelativeManifestWithSurroundingWhitespace) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest(" \t\n /resources/manifest.json \r\f ");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/resources/manifest.json"));
  EXPECT_FALSE(mock_service().manifest_options()->manifest_id);
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_AbortError) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  mock_service().RespondToManifestInstallWithAbortError();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  auto* dom_exception = V8DOMException::ToWrappable(
      GetScriptState()->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "AbortError");
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_DataError) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  mock_service().RespondToManifestInstallWithDataError();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  auto* dom_exception = V8DOMException::ToWrappable(
      GetScriptState()->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "DataError");
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_EmptyManifestUrl) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  EXPECT_FALSE(mock_service().manifest_options());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_WhitespaceOnlyManifestUrl) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest(" \t\n ");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  EXPECT_FALSE(mock_service().manifest_options());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_InvalidManifestUrl) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://[");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_EmptyId) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");
  params->setManifestId("");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromManifest_RelativeIdWithSurroundingWhitespace) {
  GetFrame().GetDocument()->SetURL(KURL("https://example.com/page/index.html"));
  GetFrame().GetDocument()->SetBaseURLOverride(
      KURL("https://example.com/catalog/"));
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifests/app.json");
  params->setManifestId(" \t\n app-id \r\f ");

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/manifests/app.json"));
  EXPECT_EQ(mock_service().manifest_options()->manifest_id,
            KURL("https://example.com/catalog/app-id"));
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromManifest_IdUsesUtf8OnLegacyEncodedDocument) {
  DocumentEncodingData encoding_data;
  encoding_data.SetEncoding(TextEncoding("windows-1252"));
  GetFrame().GetDocument()->SetEncodingData(encoding_data);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");
  params->setManifestId(String(u"https://example.com/?id=\u00E9"));

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_id,
            KURL("https://example.com/?id=%C3%A9"));
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_NullIdTreatedAsAbsent) {
  // `manifestId` is declared `USVString?` in install_params.idl. When JS passes
  // `null`, the binding produces a null `String`; this should be treated the
  // same as omitting `manifestId` entirely, and no `manifest_id` should be set
  // on the mojo options struct.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");
  params->setManifestId(String());

  NonThrowableExceptionState exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  ASSERT_TRUE(mock_service().manifest_options());
  EXPECT_EQ(mock_service().manifest_options()->manifest_url,
            KURL("https://example.com/manifest.json"));
  EXPECT_FALSE(mock_service().manifest_options()->manifest_id);
  mock_service().RespondToManifestInstallWithSuccess();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_InvalidId) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");
  params->setManifestId("https://[");

  DummyExceptionStateForTesting exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromManifest_BlockedWithoutUserActivation) {
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  DummyExceptionStateForTesting exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_DetachedNavigator) {
  ScriptState* script_state = GetScriptState();
  Navigator* navigator = GetNavigator();
  GetFrame().Detach(FrameDetachType::kRemove);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  DummyExceptionStateForTesting exception_state;
  auto promise = NavigatorWebInstall::install(script_state, *navigator, params,
                                              exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
  EXPECT_FALSE(mock_service().manifest_called());
}

TEST_F(NavigatorWebInstallTest, InstallFromManifest_BlockedInSandbox) {
  GetFrame().DomWindow()->GetSecurityContext().SetSandboxFlags(
      network::mojom::blink::WebSandboxFlags::kAll);
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);

  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  DummyExceptionStateForTesting exception_state;
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              params, exception_state);

  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(DOMExceptionCode::kSecurityError,
            exception_state.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(promise.IsEmpty());
}

TEST_F(NavigatorWebInstallTest, MissingActivationErrorFromService) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto promise = NavigatorWebInstall::install(GetScriptState(), *GetNavigator(),
                                              ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(GetScriptState(), promise);

  mock_service().WaitForManifestCall();
  mock_service().RespondToManifestInstallWithMissingActivationError();

  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  auto* dom_exception = V8DOMException::ToWrappable(
      GetScriptState()->GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "NotAllowedError");
  EXPECT_EQ(dom_exception->message(),
            "Unable to install app. This API can only be called shortly after "
            "a user activation.");
}

TEST_F(NavigatorWebInstallTest, ConsumesTransientUserActivationLocally) {
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));

  // First call consumes transient user activation in this renderer.
  auto first_promise = NavigatorWebInstall::install(
      GetScriptState(), *GetNavigator(), ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  ScriptPromiseTester first_tester(GetScriptState(), first_promise);

  // Second call in the same turn is rejected locally without hitting Mojo.
  DummyExceptionStateForTesting second_exception;
  auto second_promise = NavigatorWebInstall::install(
      GetScriptState(), *GetNavigator(), second_exception);
  EXPECT_TRUE(second_exception.HadException());
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
            second_exception.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(second_promise.IsEmpty());

  mock_service().WaitForManifestCall();
  mock_service().RespondToManifestInstallWithSuccess();
  first_tester.WaitUntilSettled();
  EXPECT_TRUE(first_tester.IsFulfilled());

  // Same behavior applies to the 1-arg `install(params)` signature.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::UserActivationNotificationType::kTest);
  auto* params = MakeGarbageCollected<InstallParams>();
  params->setManifest("https://example.com/manifest.json");

  auto params_first_promise = NavigatorWebInstall::install(
      GetScriptState(), *GetNavigator(), params, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  ScriptPromiseTester params_tester(GetScriptState(), params_first_promise);

  DummyExceptionStateForTesting params_second_exception;
  auto params_second_promise = NavigatorWebInstall::install(
      GetScriptState(), *GetNavigator(), params, params_second_exception);
  EXPECT_TRUE(params_second_exception.HadException());
  EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
            params_second_exception.CodeAs<DOMExceptionCode>());
  EXPECT_TRUE(params_second_promise.IsEmpty());

  mock_service().WaitForManifestCall();
  mock_service().RespondToManifestInstallWithSuccess();
  params_tester.WaitUntilSettled();
  EXPECT_TRUE(params_tester.IsFulfilled());
}

TEST_F(NavigatorWebInstallTest,
       InstallFromParams_InvalidManifestAndId_ConsumesUserActivation) {
  // Invalid manifest URL rejects with `TypeError` and consumes activation.
  {
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));

    auto* params = MakeGarbageCollected<InstallParams>();
    params->setManifest("https://[invalid");
    auto promise = NavigatorWebInstall::install(
        GetScriptState(), *GetNavigator(), params, ASSERT_NO_EXCEPTION);
    EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));

    ScriptPromiseTester tester(GetScriptState(), promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    EXPECT_FALSE(mock_service().manifest_called());
  }

  // Invalid `manifestId` rejects with `TypeError` and consumes activation.
  {
    LocalFrame::NotifyUserActivation(
        &GetFrame(), mojom::UserActivationNotificationType::kTest);
    ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));

    auto* params = MakeGarbageCollected<InstallParams>();
    params->setManifest("https://example.com/manifest.json");
    params->setManifestId("   ");
    auto promise = NavigatorWebInstall::install(
        GetScriptState(), *GetNavigator(), params, ASSERT_NO_EXCEPTION);
    EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));

    ScriptPromiseTester tester(GetScriptState(), promise);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    EXPECT_FALSE(mock_service().manifest_called());
  }
}

TEST_F(NavigatorWebInstallTest,
       CrossWindow_ReceiverBlockedByPermissionsPolicy) {
  auto popup_holder = std::make_unique<DummyPageHolder>();
  popup_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(
          KURL("https://example.com")),
      /*extra_data=*/nullptr);
  test::RunPendingTasks();

  // Caller window allows `web-app-installation`, while receiver popup disables
  // it via Permissions Policy.
  network::ParsedPermissionsPolicy parsed_policy;
  DisallowFeature(network::mojom::PermissionsPolicyFeature::kWebAppInstallation,
                  parsed_policy);
  auto origin = SecurityOrigin::CreateFromString("https://example.com");
  popup_holder->GetFrame()
      .DomWindow()
      ->GetSecurityContext()
      .SetPermissionsPolicy(network::PermissionsPolicy::CreateFromParsedPolicy(
          parsed_policy, origin->ToUrlOrigin()));

  ASSERT_TRUE(GetFrame().DomWindow()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kWebAppInstallation));
  ASSERT_FALSE(popup_holder->GetFrame().DomWindow()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kWebAppInstallation));

  MockWebInstallService popup_service;
  popup_holder->GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::WebInstallService::Name_,
      BindRepeating(&MockWebInstallService::BindHandle,
                    Unretained(&popup_service)));

  LocalFrame::NotifyUserActivation(
      &popup_holder->GetFrame(), mojom::UserActivationNotificationType::kTest);
  Navigator* popup_navigator =
      popup_holder->GetFrame().DomWindow()->navigator();

  // 0-arg `install()`.
  {
    DummyExceptionStateForTesting exception_state;
    auto promise = NavigatorWebInstall::install(
        GetScriptState(), *popup_navigator, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kSecurityError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_TRUE(promise.IsEmpty());
  }

  // 1-arg `install(params)`.
  {
    auto* params = MakeGarbageCollected<InstallParams>();
    params->setManifest("https://example.com/manifest.json");
    DummyExceptionStateForTesting exception_state;
    auto promise = NavigatorWebInstall::install(
        GetScriptState(), *popup_navigator, params, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kSecurityError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_TRUE(promise.IsEmpty());
  }

  test::RunPendingTasks();
  EXPECT_FALSE(popup_service.manifest_called());
  EXPECT_FALSE(mock_service().manifest_called());

  popup_holder->GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::WebInstallService::Name_, {});
}

TEST_F(NavigatorWebInstallTest, InvalidCallerScriptState_ThrowsInvalidState) {
  auto caller_holder = std::make_unique<DummyPageHolder>();
  caller_holder->GetFrame().Loader().CommitNavigation(
      WebNavigationParams::CreateWithEmptyHTMLForTesting(
          KURL("https://example.com")),
      /*extra_data=*/nullptr);
  test::RunPendingTasks();

  ScriptState* caller_script_state =
      ToScriptStateForMainWorld(&caller_holder->GetFrame());
  ASSERT_TRUE(caller_script_state);
  ASSERT_TRUE(caller_script_state->ContextIsValid());

  // Detaching the caller frame invalidates `caller_script_state` while the
  // target `Navigator` remains attached. Also sandbox the receiver frame to
  // verify invalid caller state throws `InvalidStateError` before
  // `SecurityError`.
  GetFrame().DomWindow()->GetSecurityContext().SetSandboxFlags(
      network::mojom::blink::WebSandboxFlags::kAll);
  caller_holder->GetFrame().Detach(FrameDetachType::kRemove);
  ASSERT_FALSE(caller_script_state->ContextIsValid());

  // 0-arg `install()`.
  {
    DummyExceptionStateForTesting exception_state;
    auto promise = NavigatorWebInstall::install(
        caller_script_state, *GetNavigator(), exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_TRUE(promise.IsEmpty());
  }

  // 1-arg `install(params)`.
  {
    auto* params = MakeGarbageCollected<InstallParams>();
    params->setManifest("https://example.com/manifest.json");
    DummyExceptionStateForTesting exception_state;
    auto promise = NavigatorWebInstall::install(
        caller_script_state, *GetNavigator(), params, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kInvalidStateError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_TRUE(promise.IsEmpty());
  }

  EXPECT_FALSE(mock_service().manifest_called());
}

}  // namespace blink
