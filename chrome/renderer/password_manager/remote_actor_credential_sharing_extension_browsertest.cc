// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/password_manager/remote_actor_credential_sharing_extension.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "content/public/renderer/render_frame.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-value.h"

namespace {

constexpr char kAllowedUrl[] = "https://gemini.google.com/app";

class FakeRemoteActorCredentialSharing
    : public chrome::mojom::RemoteActorCredentialSharing {
 public:
  void Bind(mojo::ScopedInterfaceEndpointHandle handle) {
    ++bind_count_;
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<
            chrome::mojom::RemoteActorCredentialSharing>(std::move(handle)));
    receiver_.set_disconnect_handler(
        base::BindOnce(&FakeRemoteActorCredentialSharing::OnDisconnect,
                       base::Unretained(this)));
  }

  void RequestAgentAuthentication(
      const std::string& gaia_id,
      const std::string& domain,
      const std::string& task_id,
      chrome::mojom::RequestAgentAuthenticationOptionsPtr options,
      RequestAgentAuthenticationCallback callback) override {
    ++request_count_;
    last_gaia_id_ = gaia_id;
    last_domain_ = domain;
    last_task_id_ = task_id;
    last_user_has_already_consented_ =
        options && options->user_has_already_consented;
    if (hold_callback_) {
      pending_callback_ = std::move(callback);
    } else {
      std::move(callback).Run(next_result_);
    }
  }

  void set_next_result(bool result) { next_result_ = result; }
  void set_hold_callback(bool hold) { hold_callback_ = hold; }

  void CompletePendingCallback(bool result) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(result);
  }

  int bind_count() const { return bind_count_; }
  int disconnect_count() const { return disconnect_count_; }
  int request_count() const { return request_count_; }
  const std::string& last_gaia_id() const { return last_gaia_id_; }
  const std::string& last_domain() const { return last_domain_; }
  const std::string& last_task_id() const { return last_task_id_; }
  bool last_user_has_already_consented() const {
    return last_user_has_already_consented_;
  }

 private:
  void OnDisconnect() { ++disconnect_count_; }

  mojo::AssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
      receiver_{this};
  int bind_count_ = 0;
  int disconnect_count_ = 0;
  int request_count_ = 0;
  bool next_result_ = true;
  bool hold_callback_ = false;
  std::string last_gaia_id_;
  std::string last_domain_;
  std::string last_task_id_;
  bool last_user_has_already_consented_ = false;
  RequestAgentAuthenticationCallback pending_callback_;
};

class RemoteActorCredentialSharingExtensionTest : public ChromeRenderViewTest {
 protected:
  explicit RemoteActorCredentialSharingExtensionTest(
      bool enable_already_consented = true,
      bool require_user_activation = true) {
    feature_list_.InitWithFeatureStates({
        {password_manager::features::kRemoteActorCredentialSharing, true},
        {password_manager::features::
             kRemoteActorCredentialSharingAlreadyConsented,
         enable_already_consented},
        {password_manager::features::
             kRemoteActorCredentialSharingRequireUserActivation,
         require_user_activation},
    });
  }
  // ChromeRenderViewTest:
  void RegisterMainFrameRemoteInterfaces() override {
    GetMainRenderFrame()
        ->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(
            chrome::mojom::RemoteActorCredentialSharing::Name_,
            base::BindRepeating(&FakeRemoteActorCredentialSharing::Bind,
                                base::Unretained(&fake_service_)));
  }

  std::optional<bool> IsApiExposedInMainWorld() {
    int exposed = 0;
    if (!ExecuteJavaScriptAndReturnIntValue(
            u"typeof chrome !== 'undefined' && "
            u"typeof chrome.requestAgentAuthentication === 'function' ? 1 : 0;",
            &exposed)) {
      return std::nullopt;
    }
    return exposed == 1;
  }

  std::optional<bool> CallRequestAgentAuthentication(
      std::string_view gaia_id,
      std::string_view domain,
      std::string_view task_id,
      std::optional<std::string_view> options_js = std::nullopt) {
    std::string script = base::StrCat({
        "window.authResult = -1;"
        "chrome.requestAgentAuthentication('",
        gaia_id,
        "', '",
        domain,
        "', '",
        task_id,
        "', ",
        options_js ? base::StrCat({*options_js, ", "}) : "",
        "(ok) => { window.authResult = "
        "typeof ok === 'boolean' ? (ok ? 1 : 0) : -2; });",
    });
    ExecuteJavaScriptForTests(script);
    base::RunLoop().RunUntilIdle();

    int result = -1;
    if (!ExecuteJavaScriptAndReturnIntValue(u"window.authResult;", &result) ||
        (result != 0 && result != 1)) {
      return std::nullopt;
    }
    return result == 1;
  }

  [[nodiscard]] bool DoesCallThrowTypeError(std::string_view call_js) {
    ExecuteJavaScriptForTests(base::StrCat({
        "window.threwTypeError = 0;"
        "try { ",
        call_js,
        " } catch (e) { window.threwTypeError = (e instanceof TypeError) ? 1 : "
        "2; }",
    }));

    int threw = 0;
    return ExecuteJavaScriptAndReturnIntValue(u"window.threwTypeError;",
                                              &threw) &&
           threw == 1;
  }

  base::test::ScopedFeatureList feature_list_;
  std::optional<base::AutoReset<std::optional<bool>>> site_lock_override_{
      RemoteActorCredentialSharingExtension::SetIsLockedToSiteForTesting(true)};
  FakeRemoteActorCredentialSharing fake_service_;
};

TEST_F(RemoteActorCredentialSharingExtensionTest,
       NotExposedWhenProcessNotLockedToSite) {
  // Clearing the override falls back to `blink::Platform::IsLockedToSite()`,
  // which returns false inside `ChromeRenderViewTest`.
  site_lock_override_.reset();
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), false);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ExposedOnlyOnAllowedMainFrameOrigin) {
  constexpr char kDisallowedUrl[] = "https://example.com/";
  LoadHTMLWithUrlOverride("<html><body></body></html>", kDisallowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), false);

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       NotExposedInIsolatedWorldOrSubframe) {
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  // Isolated worlds (such as Chrome extension content scripts) must not see
  // `chrome.requestAgentAuthentication`.
  v8::Isolate* isolate = Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Value> isolated_result =
      GetMainFrame()->ExecuteScriptInIsolatedWorldAndReturnValue(
          ISOLATED_WORLD_ID_EXTENSIONS,
          blink::WebScriptSource(
              "typeof chrome !== 'undefined' && "
              "typeof chrome.requestAgentAuthentication === 'function'"),
          blink::BackForwardCacheAware::kAllow);
  ASSERT_FALSE(isolated_result.IsEmpty());
  ASSERT_TRUE(isolated_result->IsBoolean());
  EXPECT_FALSE(isolated_result->BooleanValue(isolate));

  // Child iframe must not see `chrome.requestAgentAuthentication`.
  blink::WebFrame* child_frame = GetMainFrame()->FirstChild();
  ASSERT_NE(child_frame, nullptr);
  ASSERT_TRUE(child_frame->IsWebLocalFrame());
  v8::Local<v8::Value> subframe_result =
      child_frame->ToWebLocalFrame()->ExecuteScriptAndReturnValue(
          blink::WebScriptSource(
              "typeof chrome !== 'undefined' && "
              "typeof chrome.requestAgentAuthentication === 'function'"));
  ASSERT_FALSE(subframe_result.IsEmpty());
  ASSERT_TRUE(subframe_result->IsBoolean());
  EXPECT_FALSE(subframe_result->BooleanValue(isolate));
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       WithoutUserGestureResolvesFalseWithoutCallingMojo) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  EXPECT_EQ(CallRequestAgentAuthentication("gaia", "example.com", "task"),
            false);
  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.request_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       WithUserGestureCallsMojoAndResetsOnNewDocument) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_1", "example.com", "task_1"),
            true);
  EXPECT_EQ(fake_service_.bind_count(), 1);
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_EQ(fake_service_.last_gaia_id(), "gaia_1");
  EXPECT_EQ(fake_service_.last_domain(), "example.com");
  EXPECT_EQ(fake_service_.last_task_id(), "task_1");
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());

  // A second request in the same document reuses the cached Mojo remote and
  // propagates a `false` reply.
  fake_service_.set_next_result(false);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_2", "example.com", "task_2"),
            false);
  EXPECT_EQ(fake_service_.bind_count(), 1);
  EXPECT_EQ(fake_service_.request_count(), 2);

  // Navigating to a new document resets `remote_interface_`, so a subsequent
  // request re-binds the Mojo interface.
  fake_service_.set_next_result(true);
  LoadHTMLWithUrlOverride("<html><body>new doc</body></html>", kAllowedUrl);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_service_.disconnect_count(), 1);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_3", "example.com", "task_3"),
            true);
  EXPECT_EQ(fake_service_.bind_count(), 2);
  EXPECT_EQ(fake_service_.request_count(), 3);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       IgnoresCallbackFromDifferentRealm) {
  // Cross-realm callback (function created in an iframe) must not execute.
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ExecuteJavaScriptForTests(
      "window.callbackRan = 0;"
      "const childFn = document.getElementById('child').contentWindow.Function("
      "    'window.parent.callbackRan = 1;');"
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "    childFn);");
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(fake_service_.request_count(), 1);
  int callback_ran = -1;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"window.callbackRan;",
                                                 &callback_ran));
  EXPECT_EQ(callback_ran, 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ThrowsTypeErrorWhenCalledFromStaleContext) {
  LoadHTMLWithUrlOverride("<html><body>doc 1</body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  v8::Isolate* isolate = Isolate();
  v8::Global<v8::Context> old_context;
  v8::Global<v8::Function> stale_fn;
  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = GetMainFrame()->MainWorldScriptContext();
    ASSERT_FALSE(ctx.IsEmpty());
    old_context.Reset(isolate, ctx);

    v8::Local<v8::Value> fn_val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("chrome.requestAgentAuthentication"));
    ASSERT_FALSE(fn_val.IsEmpty());
    ASSERT_TRUE(fn_val->IsFunction());
    stale_fn.Reset(isolate, fn_val.As<v8::Function>());
  }

  // Navigating to a new document replaces the main world's script context,
  // making `old_context` stale (`context !=
  // web_frame->MainWorldScriptContext()`).
  LoadHTMLWithUrlOverride("<html><body>doc 2</body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = old_context.Get(isolate);
    v8::Context::Scope context_scope(ctx);
    v8::Local<v8::Function> cb =
        v8::Function::New(ctx, [](const v8::FunctionCallbackInfo<v8::Value>&) {
        }).ToLocalChecked();
    std::array<v8::Local<v8::Value>, 4> argv = {
        v8::String::NewFromUtf8Literal(isolate, "gaia"),
        v8::String::NewFromUtf8Literal(isolate, "example.com"),
        v8::String::NewFromUtf8Literal(isolate, "task"),
        cb,
    };

    v8::TryCatch try_catch(isolate);
    EXPECT_TRUE(stale_fn.Get(isolate)
                    ->Call(ctx, ctx->Global(), argv.size(), argv.data())
                    .IsEmpty());
    ASSERT_TRUE(try_catch.HasCaught());
    v8::String::Utf8Value exception_str(isolate, try_catch.Exception());
    EXPECT_EQ(std::string_view(*exception_str, exception_str.length()),
              "TypeError: Invalid execution context.");
  }

  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.request_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ResetsMojoPipeAndDropsPendingCallbackOnNavigation) {
  // Navigating to a new document calls `DidCreateNewDocument()`, which resets
  // `remote_interface_` and disconnects the Mojo pipe before any pending reply
  // completes.
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  fake_service_.set_hold_callback(true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ExecuteJavaScriptForTests(
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task_stale', "
      "    () => {});");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_EQ(fake_service_.disconnect_count(), 0);

  LoadHTMLWithUrlOverride("<html><body>navigated</body></html>", kAllowedUrl);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_service_.disconnect_count(), 1);

  // Completing the orphaned callback after pipe disconnect must not crash.
  fake_service_.CompletePendingCallback(true);
  base::RunLoop().RunUntilIdle();
}

class RemoteActorCredentialSharingExtensionAlreadyConsentedDisabledTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  RemoteActorCredentialSharingExtensionAlreadyConsentedDisabledTest()
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/false) {}
};

TEST_F(RemoteActorCredentialSharingExtensionAlreadyConsentedDisabledTest,
       FiveArgCallIgnoresOptionsWhenOptionsFeatureDisabled) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  // When the options feature is disabled, 5-arg calls succeed and ignore
  // `options` fields (forwarding default
  // `user_has_already_consented = false`).
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia", "example.com", "task",
                                           "{userHasAlreadyConsented: true}"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());

  // Property getters on `options` are not evaluated when the feature is
  // disabled.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication(
                "gaia", "example.com", "task",
                "{ get userHasAlreadyConsented() { "
                "throw new RangeError('should not run'); } }"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 2);
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());

  // Malformed 5-arg calls (non-object `options` / non-function callback) still
  // throw TypeError without preventing a subsequent valid call from succeeding.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_TRUE(DoesCallThrowTypeError(
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', 123, "
      "() => {});"));
  EXPECT_TRUE(DoesCallThrowTypeError(
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', {}, "
      "'not_a_fn');"));
  EXPECT_EQ(fake_service_.request_count(), 2);

  EXPECT_EQ(CallRequestAgentAuthentication("gaia", "example.com", "task"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 3);
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       SupportsFourArgAndFiveArgOptionsForms) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  // 4-arg backwards compatibility.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_4", "example.com", "task_4"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());

  // 5-arg with `{userHasAlreadyConsented: true}`.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_5t", "example.com", "task_5t",
                                           "{userHasAlreadyConsented: true}"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 2);
  EXPECT_EQ(fake_service_.last_gaia_id(), "gaia_5t");
  EXPECT_TRUE(fake_service_.last_user_has_already_consented());

  // 5-arg with `{userHasAlreadyConsented: false}`.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_5f", "example.com", "task_5f",
                                           "{userHasAlreadyConsented: false}"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 3);
  EXPECT_FALSE(fake_service_.last_user_has_already_consented());

  // 5-arg with `{}`, `{userHasAlreadyConsented: undefined}`, and unknown keys
  // default to `user_has_already_consented = false`.
  for (std::string_view options_js :
       {"{}", "{userHasAlreadyConsented: undefined}", "{unknownOption: 123}"}) {
    SCOPED_TRACE(options_js);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    EXPECT_EQ(CallRequestAgentAuthentication("gaia_d", "example.com", "task_d",
                                             options_js),
              true);
    EXPECT_FALSE(fake_service_.last_user_has_already_consented());
  }
  EXPECT_EQ(fake_service_.request_count(), 6);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       FiveArgStillRequiresUserActivation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  EXPECT_EQ(CallRequestAgentAuthentication("gaia", "example.com", "task",
                                           "{userHasAlreadyConsented: true}"),
            false);
  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.request_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       RejectsInvalidOptionAndArgumentTypes) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);

  constexpr std::string_view kInvalidCalls[] = {
      // Invalid argument counts.
      "chrome.requestAgentAuthentication('gaia', 'example.com', () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', {}, "
      "() => {}, 'extra');",
      // Non-string `gaiaId`, `domain`, or `taskId` (4-arg and 5-arg forms).
      "chrome.requestAgentAuthentication(123, 'example.com', 'task', () => "
      "{});",
      "chrome.requestAgentAuthentication('gaia', null, 'task', () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 456, "
      "{userHasAlreadyConsented: true}, () => {});",
      // Non-object / array / function `options`.
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', null, "
      "() => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "undefined, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', true, "
      "() => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', 123, "
      "() => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', 'str', "
      "() => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', [], "
      "() => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "() => {}, () => {});",
      // Non-boolean `options.userHasAlreadyConsented` (must not coerce
      // truthy/falsy values).
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: 'true'}, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: 'false'}, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: 1}, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: 0}, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: null}, () => {});",
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: {}}, () => {});",
      // Non-function callback.
      "chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "{userHasAlreadyConsented: true}, 'not_a_fn');",
  };

  for (std::string_view call_js : kInvalidCalls) {
    SCOPED_TRACE(call_js);
    EXPECT_TRUE(DoesCallThrowTypeError(call_js));
  }
  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.request_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       PropagatesExceptionFromOptionsGetterWithoutCallingMojo) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ExecuteJavaScriptForTests(
      "window.caughtMessage = '';"
      "const opts = { get userHasAlreadyConsented() { "
      "  throw new RangeError('boom'); } };"
      "try {"
      "  chrome.requestAgentAuthentication('gaia', 'example.com', 'task', "
      "      opts, () => {});"
      "} catch (e) {"
      "  window.caughtMessage = e.name + ':' + e.message;"
      "}");

  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.request_count(), 0);
  int matched = 0;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(
      u"window.caughtMessage === 'RangeError:boom' ? 1 : 0;", &matched));
  EXPECT_EQ(matched, 1);
}

class RemoteActorCredentialSharingExtensionRelaxUserActivationTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  RemoteActorCredentialSharingExtensionRelaxUserActivationTest()
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/true,
            /*require_user_activation=*/false) {}
};

TEST_F(RemoteActorCredentialSharingExtensionRelaxUserActivationTest,
       AllowsCallsWithoutUserGesture) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  EXPECT_EQ(CallRequestAgentAuthentication("gaia_1", "example.com", "task_1"),
            true);
  EXPECT_EQ(fake_service_.bind_count(), 1);
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_EQ(fake_service_.last_gaia_id(), "gaia_1");
  EXPECT_EQ(fake_service_.last_domain(), "example.com");
  EXPECT_EQ(fake_service_.last_task_id(), "task_1");

  // Subsequent calls without user activation continue to reach Mojo.
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_2", "example.com", "task_2"),
            true);
  EXPECT_EQ(fake_service_.bind_count(), 1);
  EXPECT_EQ(fake_service_.request_count(), 2);
}

class RemoteActorCredentialSharingExtensionRequireUserActivationTrialTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  static constexpr char kTrialName[] = "RequireUserActivationRendererTestTrial";

  RemoteActorCredentialSharingExtensionRequireUserActivationTrialTest() {
    scoped_refptr<base::FieldTrial> trial =
        base::FieldTrialList::CreateFieldTrial(kTrialName, "Disabled");
    CHECK(trial);

    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        password_manager::features::kRemoteActorCredentialSharing.name,
        /*disable_features=*/"");
    feature_list->RegisterFieldTrialOverride(
        password_manager::features::
            kRemoteActorCredentialSharingRequireUserActivation.name,
        base::FeatureList::OVERRIDE_DISABLE_FEATURE, trial.get());
    trial_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

 private:
  base::test::ScopedFeatureList trial_feature_list_;
};

TEST_F(RemoteActorCredentialSharingExtensionRequireUserActivationTrialTest,
       ActivatesFieldTrialOnlyOnFallback) {
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 1. A user-activated call reaches Mojo without querying
  //    `kRemoteActorCredentialSharingRequireUserActivation` or activating the
  //    field trial.
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_1", "example.com", "task_1"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 2. Reloading clears transient user activation; a gestureless call falls
  //    back to querying the feature, activating the field trial and allowing
  //    the request to reach Mojo.
  LoadHTMLWithUrlOverride("<html><body>reloaded</body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_2", "example.com", "task_2"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 2);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}

}  // namespace
