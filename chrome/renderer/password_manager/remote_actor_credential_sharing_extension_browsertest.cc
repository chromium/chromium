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
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/password_manager/remote_actor_credential_sharing.mojom.h"
#include "chrome/test/base/chrome_render_view_test.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/test/frame_load_waiter.h"
#include "gin/function_template.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_script_source.h"
#include "url/gurl.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-function.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-promise.h"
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

  void SaveAgentPassword(chrome::mojom::SaveAgentPasswordOptionsPtr options,
                         SaveAgentPasswordCallback callback) override {
    ++save_count_;
    last_save_options_ = std::move(options);
    if (hold_save_callback_) {
      pending_save_callback_ = std::move(callback);
    } else {
      std::move(callback).Run(next_save_result_);
    }
  }

  void RequestAgentManualAuthentication(
      chrome::mojom::RequestAgentManualAuthenticationOptionsPtr options,
      RequestAgentManualAuthenticationCallback callback) override {
    ++manual_auth_count_;
    last_manual_auth_options_ = std::move(options);
    if (hold_manual_auth_callback_) {
      pending_manual_auth_callback_ = std::move(callback);
    } else {
      std::move(callback).Run(next_manual_auth_result_);
    }
    if (on_manual_auth_request_) {
      std::move(on_manual_auth_request_).Run();
    }
  }

  void set_next_result(chrome::mojom::RequestAgentAuthenticationResult result) {
    next_result_ = result;
  }
  void set_hold_callback(bool hold) { hold_callback_ = hold; }
  void set_next_save_result(chrome::mojom::SaveAgentPasswordResult result) {
    next_save_result_ = result;
  }
  void set_hold_save_callback(bool hold) { hold_save_callback_ = hold; }
  void set_next_manual_auth_result(
      chrome::mojom::RequestAgentAuthenticationResult result) {
    next_manual_auth_result_ = result;
  }
  void set_hold_manual_auth_callback(bool hold) {
    hold_manual_auth_callback_ = hold;
  }
  void set_on_manual_auth_request(base::OnceClosure closure) {
    on_manual_auth_request_ = std::move(closure);
  }
  void set_on_disconnect(base::OnceClosure closure) {
    on_disconnect_ = std::move(closure);
  }
  // Round-trips a message through the pipe, so a reply sent before this call
  // has been dispatched by the time it returns.
  void FlushForTesting() { receiver_.FlushForTesting(); }

  void CompletePendingCallback(
      chrome::mojom::RequestAgentAuthenticationResult result) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(result);
  }

  void CompletePendingSaveCallback(
      chrome::mojom::SaveAgentPasswordResult result) {
    ASSERT_TRUE(pending_save_callback_);
    std::move(pending_save_callback_).Run(result);
  }

  void CompletePendingManualAuthCallback(
      chrome::mojom::RequestAgentAuthenticationResult result) {
    ASSERT_TRUE(pending_manual_auth_callback_);
    std::move(pending_manual_auth_callback_).Run(result);
  }

  int bind_count() const { return bind_count_; }
  int disconnect_count() const { return disconnect_count_; }
  int request_count() const { return request_count_; }
  int save_count() const { return save_count_; }
  int manual_auth_count() const { return manual_auth_count_; }
  const std::string& last_gaia_id() const { return last_gaia_id_; }
  const std::string& last_domain() const { return last_domain_; }
  const std::string& last_task_id() const { return last_task_id_; }
  bool last_user_has_already_consented() const {
    return last_user_has_already_consented_;
  }
  const chrome::mojom::SaveAgentPasswordOptions* last_save_options() const {
    return last_save_options_.get();
  }
  const chrome::mojom::RequestAgentManualAuthenticationOptions*
  last_manual_auth_options() const {
    return last_manual_auth_options_.get();
  }

 private:
  void OnDisconnect() {
    ++disconnect_count_;
    if (on_disconnect_) {
      std::move(on_disconnect_).Run();
    }
  }

  mojo::AssociatedReceiver<chrome::mojom::RemoteActorCredentialSharing>
      receiver_{this};
  int bind_count_ = 0;
  int disconnect_count_ = 0;
  int request_count_ = 0;
  int save_count_ = 0;
  int manual_auth_count_ = 0;
  chrome::mojom::RequestAgentAuthenticationResult next_result_ =
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess;
  bool hold_callback_ = false;
  chrome::mojom::SaveAgentPasswordResult next_save_result_ =
      chrome::mojom::SaveAgentPasswordResult::kSuccess;
  bool hold_save_callback_ = false;
  chrome::mojom::RequestAgentAuthenticationResult next_manual_auth_result_ =
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess;
  bool hold_manual_auth_callback_ = false;
  std::string last_gaia_id_;
  std::string last_domain_;
  std::string last_task_id_;
  bool last_user_has_already_consented_ = false;
  chrome::mojom::SaveAgentPasswordOptionsPtr last_save_options_;
  chrome::mojom::RequestAgentManualAuthenticationOptionsPtr
      last_manual_auth_options_;
  RequestAgentAuthenticationCallback pending_callback_;
  SaveAgentPasswordCallback pending_save_callback_;
  RequestAgentManualAuthenticationCallback pending_manual_auth_callback_;
  base::OnceClosure on_manual_auth_request_;
  base::OnceClosure on_disconnect_;
};

class RemoteActorCredentialSharingExtensionTest : public ChromeRenderViewTest {
 protected:
  explicit RemoteActorCredentialSharingExtensionTest(
      bool enable_already_consented = true,
      bool require_user_activation = true,
      bool enable_save_new_credential = true) {
    feature_list_.InitWithFeatureStates({
        {password_manager::features::kRemoteActorCredentialSharing, true},
        {password_manager::features::
             kRemoteActorCredentialSharingAlreadyConsented,
         enable_already_consented},
        {password_manager::features::
             kRemoteActorCredentialSharingRequireUserActivation,
         require_user_activation},
        {password_manager::features::
             kRemoteActorCredentialSharingSaveNewCredential,
         enable_save_new_credential},
        {password_manager::features::kRemoteActorManualAuthentication, false},
        {password_manager::features::kRemoteActorManualAuthenticationSearch,
         false},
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

  std::optional<bool> IsSaveApiExposedInMainWorld() {
    int exposed = 0;
    if (!ExecuteJavaScriptAndReturnIntValue(
            u"typeof chrome !== 'undefined' && "
            u"typeof chrome.saveAgentPassword === 'function' ? 1 : 0;",
            &exposed)) {
      return std::nullopt;
    }
    return exposed == 1;
  }

  std::optional<bool> IsManualAuthApiExposedInMainWorld() {
    int exposed = 0;
    if (!ExecuteJavaScriptAndReturnIntValue(
            u"typeof chrome !== 'undefined' && "
            u"typeof chrome.requestAgentManualAuthentication === 'function' "
            u"? 1 : 0;",
            &exposed)) {
      return std::nullopt;
    }
    return exposed == 1;
  }

  std::string ReadManualAuthOutcome() {
    v8::Isolate* isolate = Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("window.manualAuthOutcome"));
    if (val.IsEmpty() || !val->IsString()) {
      return "<non-string>";
    }
    v8::String::Utf8Value utf8(isolate, val);
    return std::string(*utf8, utf8.length());
  }

  std::string CallManualAuthenticationJs(std::string_view args_js) {
    const int manual_auth_count_before = fake_service_.manual_auth_count();
    ExecuteJavaScriptForTests(base::StrCat({
        "window.manualAuthOutcome = 'PENDING';"
        "try {"
        "  const p = chrome.requestAgentManualAuthentication(",
        args_js,
        ");"
        "  if (!(p instanceof Promise)) {"
        "    window.manualAuthOutcome = 'NOT_A_PROMISE';"
        "  } else {"
        "    p.then("
        "      (res) => {"
        "        const hasReason = Object.prototype.hasOwnProperty.call("
        "            res, 'reason');"
        "        window.manualAuthOutcome = 'OK:' + res.status + ':' + "
        "            (hasReason ? res.reason : 'NONE');"
        "      },"
        "      (err) => {"
        "        window.manualAuthOutcome = "
        "            'REJECT:' + err.name + ':' + err.message;"
        "      });"
        "  }"
        "} catch (e) {"
        "  window.manualAuthOutcome = 'SYNC_THROW:' + e.name;"
        "}",
    }));
    // Calls that fail before reaching Mojo have already settled. Otherwise,
    // wait for the fake to get the request (it replies right away), then flush
    // the pipe so the reply is dispatched. The extension runs microtasks when
    // it resolves, so the `then()` handler has run by the time this returns.
    // Avoids RunUntil() and RunUntilIdle() (crbug.com/597477513).
    if (ReadManualAuthOutcome() == "PENDING") {
      if (fake_service_.manual_auth_count() == manual_auth_count_before) {
        base::RunLoop request_loop;
        fake_service_.set_on_manual_auth_request(request_loop.QuitClosure());
        request_loop.Run();
      }
      fake_service_.FlushForTesting();
    }
    return ReadManualAuthOutcome();
  }

  // Calls `chrome.saveAgentPassword(...)` with arbitrary JS argument expression
  // `args_js` and returns `"OK:<true|false>:<failureReason_or_NONE>"` if
  // resolved, `"REJECT:<ErrorName>:<message>"` if rejected, or
  // `"SYNC_THROW:<ErrorName>"` if the call threw synchronously instead of
  // returning a Promise.
  std::string CallSaveAgentPasswordJs(std::string_view args_js) {
    ExecuteJavaScriptForTests(base::StrCat({
        "window.saveOutcome = 'PENDING';"
        "try {"
        "  const p = chrome.saveAgentPassword(",
        args_js,
        ");"
        "  if (!(p instanceof Promise)) {"
        "    window.saveOutcome = 'NOT_A_PROMISE';"
        "  } else {"
        "    p.then("
        "      (res) => {"
        "        const hasReason = Object.prototype.hasOwnProperty.call("
        "            res, 'failureReason');"
        "        window.saveOutcome = 'OK:' + String(res.success) + ':' + "
        "            (hasReason ? res.failureReason : 'NONE');"
        "      },"
        "      (err) => {"
        "        window.saveOutcome = 'REJECT:' + err.name + ':' + err.message;"
        "      });"
        "  }"
        "} catch (e) {"
        "  window.saveOutcome = 'SYNC_THROW:' + e.name;"
        "}",
    }));
    base::RunLoop().RunUntilIdle();

    v8::Isolate* isolate = Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("window.saveOutcome"));
    if (val.IsEmpty() || !val->IsString()) {
      return "<non-string>";
    }
    v8::String::Utf8Value utf8(isolate, val);
    return std::string(*utf8, utf8.length());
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

  // Executes `script` in `frame` and runs the loop until `script` invokes
  // `window.__testDone()`. Avoids `base::test::RunUntil()` advancing
  // `RenderViewTest`'s `MOCK_TIME` past Blink's 5s transient user activation
  // expiry before `OnNextIdleCallback` runs.
  void RunScriptAndWaitForDone(blink::WebLocalFrame* frame,
                               std::string_view script) {
    base::RunLoop run_loop;
    {
      v8::Isolate* isolate = Isolate();
      v8::HandleScope handle_scope(isolate);
      v8::Local<v8::Context> context = frame->MainWorldScriptContext();
      v8::Context::Scope context_scope(context);
      v8::MicrotasksScope microtasks_scope(
          context, v8::MicrotasksScope::kDoNotRunMicrotasks);
      CHECK(
          context->Global()
              ->Set(context,
                    v8::String::NewFromUtf8Literal(isolate, "__testDone"),
                    gin::CreateFunctionTemplate(isolate, run_loop.QuitClosure())
                        ->GetFunction(context)
                        .ToLocalChecked())
              .FromMaybe(false));
    }
    frame->ExecuteScript(
        blink::WebScriptSource(blink::WebString::FromUtf8(script)));
    run_loop.Run();
  }

  std::string CallRequestAgentAuthenticationWithDetails() {
    RunScriptAndWaitForDone(
        GetMainFrame(),
        "window.authOutcome = 'PENDING';"
        "chrome.requestAgentAuthentication('gaia_1', 'example.com', 'task_1',"
        "  function(ok, details) {"
        "    if (arguments.length === 1) {"
        "      window.authOutcome = '1:' + String(ok);"
        "    } else {"
        "      const hasReason = details &&"
        "          Object.prototype.hasOwnProperty.call(details, 'reason');"
        "      window.authOutcome = arguments.length + ':' + String(ok) + ':' +"
        "          (details ? details.status : 'NULL') + ':' +"
        "          (hasReason ? details.reason : 'NONE');"
        "    }"
        "    window.__testDone();"
        "  });");

    v8::Isolate* isolate = Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("window.authOutcome"));
    if (val.IsEmpty() || !val->IsString()) {
      return "<non-string>";
    }
    v8::String::Utf8Value utf8(isolate, val);
    return std::string(*utf8, utf8.length());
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
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), true);
}

class RemoteActorCredentialSharingExtensionSaveNewCredentialDisabledTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  RemoteActorCredentialSharingExtensionSaveNewCredentialDisabledTest()
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/true,
            /*require_user_activation=*/true,
            /*enable_save_new_credential=*/false) {}
};

TEST_F(RemoteActorCredentialSharingExtensionSaveNewCredentialDisabledTest,
       NotExposedWhenSaveNewCredentialDisabled) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), false);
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
  fake_service_.set_next_result(
      chrome::mojom::RequestAgentAuthenticationResult::kFailed);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_2", "example.com", "task_2"),
            false);
  EXPECT_EQ(fake_service_.bind_count(), 1);
  EXPECT_EQ(fake_service_.request_count(), 2);

  // Navigating to a new document resets `remote_interface_`, so a subsequent
  // request re-binds the Mojo interface.
  fake_service_.set_next_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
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
  fake_service_.CompletePendingCallback(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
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

class RemoteActorCredentialSharingExtensionSavePasswordTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  explicit RemoteActorCredentialSharingExtensionSavePasswordTest(
      bool require_user_activation = true)
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/true,
            require_user_activation,
            /*enable_save_new_credential=*/true) {}
};

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       ExposedOnlyOnGeminiSiteLockedMainFrame) {
  base::test::ScopedFeatureList search_feature_list(
      password_manager::features::kRemoteActorCredentialSharingSearch);

  // Disallowed origin does not expose `saveAgentPassword`.
  LoadHTMLWithUrlOverride("<html><body></body></html>", "https://example.com/");
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), false);

  // Search origin exposes `requestAgentAuthentication` but NOT
  // `saveAgentPassword` (Gemini-only).
  LoadHTMLWithUrlOverride("<html><body></body></html>",
                          "https://search.google.com/");
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), false);

  // Allowed Gemini origin exposes `saveAgentPassword` only in main frame main
  // world.
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>", kAllowedUrl);
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), true);

  v8::Isolate* isolate = Isolate();
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Value> isolated_result =
      GetMainFrame()->ExecuteScriptInIsolatedWorldAndReturnValue(
          ISOLATED_WORLD_ID_EXTENSIONS,
          blink::WebScriptSource(
              "typeof chrome !== 'undefined' && "
              "typeof chrome.saveAgentPassword === 'function'"),
          blink::BackForwardCacheAware::kAllow);
  ASSERT_FALSE(isolated_result.IsEmpty());
  ASSERT_TRUE(isolated_result->IsBoolean());
  EXPECT_FALSE(isolated_result->BooleanValue(isolate));

  blink::WebFrame* child_frame = GetMainFrame()->FirstChild();
  ASSERT_NE(child_frame, nullptr);
  ASSERT_TRUE(child_frame->IsWebLocalFrame());
  v8::Local<v8::Value> subframe_result =
      child_frame->ToWebLocalFrame()->ExecuteScriptAndReturnValue(
          blink::WebScriptSource(
              "typeof chrome !== 'undefined' && "
              "typeof chrome.saveAgentPassword === 'function'"));
  ASSERT_FALSE(subframe_result.IsEmpty());
  ASSERT_TRUE(subframe_result->IsBoolean());
  EXPECT_FALSE(subframe_result->BooleanValue(isolate));

  // Unlocked process does not expose `saveAgentPassword`.
  site_lock_override_.reset();
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsSaveApiExposedInMainWorld(), false);
}

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       ResolvesPromiseAndConsumesUserActivation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  // Without user activation, resolves with `{success: false, failureReason:
  // 'save_failed'}` and 0 Mojo calls.
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(CallSaveAgentPasswordJs("{gaiaId: 'gaia_1', domain: 'example.com',"
                                    " username: 'alice', password: 'secret123',"
                                    " saveToGpm: true}"),
            "OK:false:save_failed");
  EXPECT_EQ(fake_service_.save_count(), 0);

  // Default targets (`saveToGpm` defaults to `true`, `saveToPassbox` defaults
  // to `false`): forwards UTF-8 gaia/domain and UTF-16 username/password
  // (including non-ASCII), omits `task_id` over IPC, and consumes transient
  // activation.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ASSERT_TRUE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia_1', domain: 'example.com',"
                " username: 'üser\\u{1F511}', password: 'p@ss\\u00E9',"
                " taskId: 'ignored_when_not_passbox'}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 1);
  ASSERT_NE(fake_service_.last_save_options(), nullptr);
  EXPECT_EQ(fake_service_.last_save_options()->gaia_id, "gaia_1");
  EXPECT_EQ(fake_service_.last_save_options()->domain, "example.com");
  EXPECT_EQ(fake_service_.last_save_options()->username, u"üser\xD83D\xDD11");
  EXPECT_EQ(fake_service_.last_save_options()->password, u"p@ss\u00E9");
  EXPECT_FALSE(fake_service_.last_save_options()->save_to_passbox);
  EXPECT_TRUE(fake_service_.last_save_options()->save_to_gpm);
  EXPECT_EQ(fake_service_.last_save_options()->task_id, std::nullopt);
  EXPECT_FALSE(GetMainFrame()->HasTransientUserActivation());

  // Second immediate call without a fresh gesture must fail without calling
  // Mojo.
  EXPECT_EQ(CallSaveAgentPasswordJs("{gaiaId: 'gaia_1', domain: 'example.com',"
                                    " username: 'alice', password: 'secret123',"
                                    " saveToGpm: true}"),
            "OK:false:save_failed");
  EXPECT_EQ(fake_service_.save_count(), 1);

  // `saveToPassbox` only (explicit `saveToGpm: false`) with empty username and
  // required `taskId`.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallSaveAgentPasswordJs("{gaiaId: 'gaia_1', domain: 'example.com',"
                                    " username: '', password: 'secret123',"
                                    " saveToPassbox: true, saveToGpm: false,"
                                    " taskId: 'task_42'}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 2);
  EXPECT_TRUE(fake_service_.last_save_options()->username.empty());
  EXPECT_TRUE(fake_service_.last_save_options()->save_to_passbox);
  EXPECT_FALSE(fake_service_.last_save_options()->save_to_gpm);
  EXPECT_EQ(fake_service_.last_save_options()->task_id, "task_42");

  // Both `saveToPassbox` and `saveToGpm` with inclusive max-length boundary
  // arguments (255, 255, 1024, 1024, 255).
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'g'.repeat(255), domain: 'd'.repeat(255),"
                " username: 'u'.repeat(1024), password: 'p'.repeat(1024),"
                " saveToPassbox: true, saveToGpm: true,"
                " taskId: 't'.repeat(255)}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 3);
  EXPECT_EQ(fake_service_.last_save_options()->gaia_id.size(), 255u);
  EXPECT_EQ(fake_service_.last_save_options()->domain.size(), 255u);
  EXPECT_EQ(fake_service_.last_save_options()->username.size(), 1024u);
  EXPECT_EQ(fake_service_.last_save_options()->password.size(), 1024u);
  EXPECT_TRUE(fake_service_.last_save_options()->save_to_passbox);
  EXPECT_TRUE(fake_service_.last_save_options()->save_to_gpm);
  ASSERT_TRUE(fake_service_.last_save_options()->task_id.has_value());
  EXPECT_EQ(fake_service_.last_save_options()->task_id->size(), 255u);
}

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       MapsAllMojoResultValuesAndResistsPrototypePollution) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  // Poison `Object.prototype.success` and `Object.prototype.failureReason` with
  // throwing setters; `CreateDataProperty` must bypass them cleanly.
  ExecuteJavaScriptForTests(
      "Object.defineProperty(Object.prototype, 'success', {"
      "  configurable: true,"
      "  set() { throw new Error('success setter hijacked'); }"
      "});"
      "Object.defineProperty(Object.prototype, 'failureReason', {"
      "  configurable: true,"
      "  set() { throw new Error('failureReason setter hijacked'); }"
      "});");

  struct ResultMapping {
    chrome::mojom::SaveAgentPasswordResult mojo_result;
    std::string_view expected_outcome;
  };
  constexpr std::array<ResultMapping, 4> kMappings = {{
      {chrome::mojom::SaveAgentPasswordResult::kSuccess, "OK:true:NONE"},
      {chrome::mojom::SaveAgentPasswordResult::kNotSignedIn,
       "OK:false:not_signed_in"},
      {chrome::mojom::SaveAgentPasswordResult::kVaultLocked,
       "OK:false:vault_locked"},
      {chrome::mojom::SaveAgentPasswordResult::kSaveFailed,
       "OK:false:save_failed"},
  }};

  for (const auto& mapping : kMappings) {
    SCOPED_TRACE(mapping.expected_outcome);
    fake_service_.set_next_save_result(mapping.mojo_result);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    EXPECT_EQ(CallSaveAgentPasswordJs(
                  "{gaiaId: 'gaia', domain: 'example.com', username: 'alice',"
                  " password: 'secret123', saveToGpm: true}"),
              mapping.expected_outcome);
  }
  EXPECT_EQ(fake_service_.save_count(), static_cast<int>(kMappings.size()));
}

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       RejectsMalformedCallsWithoutThrowingOrConsumingActivation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  struct InvalidCase {
    std::string_view args_js;
    std::string_view expected_rejection;
  };
  const std::array<InvalidCase, 30> kInvalidCases = {{
      {"", "REJECT:TypeError:Invalid number of arguments."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToGpm: true}, 'extra'",
       "REJECT:TypeError:Invalid number of arguments."},
      {"null", "REJECT:TypeError:options must be an object."},
      {"undefined", "REJECT:TypeError:options must be an object."},
      {"[]", "REJECT:TypeError:options must be an object."},
      {"() => {}", "REJECT:TypeError:options must be an object."},
      {"'not_an_object'", "REJECT:TypeError:options must be an object."},
      {"{gaiaId: 123, domain: 'example.com', username: 'u', password: 'p',"
       " saveToGpm: true}",
       "REJECT:TypeError:gaiaId, domain, username, and password must be "
       "strings."},
      {"{gaiaId: 'g', domain: null, username: 'u', password: 'p',"
       " saveToGpm: true}",
       "REJECT:TypeError:gaiaId, domain, username, and password must be "
       "strings."},
      {"{gaiaId: 'g', domain: 'example.com', username: undefined,"
       " password: 'p', saveToGpm: true}",
       "REJECT:TypeError:gaiaId, domain, username, and password must be "
       "strings."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: {},"
       " saveToGpm: true}",
       "REJECT:TypeError:gaiaId, domain, username, and password must be "
       "strings."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: 'yes', taskId: 't'}",
       "REJECT:TypeError:options.saveToPassbox must be a boolean."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToGpm: 1}",
       "REJECT:TypeError:options.saveToGpm must be a boolean."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: true, taskId: 123}",
       "REJECT:TypeError:options.taskId must be a string."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToGpm: false}",
       "REJECT:TypeError:At least one of options.saveToPassbox or "
       "options.saveToGpm must be true."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: false, saveToGpm: false}",
       "REJECT:TypeError:At least one of options.saveToPassbox or "
       "options.saveToGpm must be true."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: true, taskId: ''}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: '', domain: 'example.com', username: 'u', password: 'p',"
       " saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: '', username: 'u', password: 'p',"
       " saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: '',"
       " saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'a'.repeat(256), domain: 'example.com', username: 'u',"
       " password: 'p', saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'a'.repeat(256), username: 'u', password: 'p',"
       " saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u'.repeat(1025),"
       " password: 'p', saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u',"
       " password: 'p'.repeat(1025), saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " saveToPassbox: true, taskId: 't'.repeat(256)}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g', domain: 'example.com', username: 'u', password: 'p',"
       " taskId: 't'.repeat(256)}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g\\n1', domain: 'example.com', username: 'u',"
       " password: 'p'}",
       "REJECT:TypeError:Invalid argument value."},
      {"{gaiaId: 'g\\u00001', domain: 'example.com', username: 'u',"
       " password: 'p', saveToGpm: true}",
       "REJECT:TypeError:Invalid argument value."},
      {"{get gaiaId() { throw new RangeError('getter boom'); }}",
       "REJECT:RangeError:getter boom"},
  }};

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ASSERT_TRUE(GetMainFrame()->HasTransientUserActivation());

  for (const auto& test_case : kInvalidCases) {
    SCOPED_TRACE(test_case.args_js);
    EXPECT_EQ(CallSaveAgentPasswordJs(test_case.args_js),
              test_case.expected_rejection);
    // Validation failures must not consume transient user activation.
    EXPECT_TRUE(GetMainFrame()->HasTransientUserActivation());
  }
  // NUL characters in remaining fields (domain, username, password, taskId).
  for (std::string_view nul_case : {
           "{gaiaId: 'g', domain: 'example\\u0000.com', username: 'u',"
           " password: 'p', saveToGpm: true}",
           "{gaiaId: 'g', domain: 'example.com', username: 'u\\u00001',"
           " password: 'p', saveToGpm: true}",
           "{gaiaId: 'g', domain: 'example.com', username: 'u',"
           " password: 'p\\u00001', saveToGpm: true}",
           "{gaiaId: 'g', domain: 'example.com', username: 'u',"
           " password: 'p', saveToPassbox: true, taskId: 't\\u00001'}",
       }) {
    SCOPED_TRACE(nul_case);
    EXPECT_EQ(CallSaveAgentPasswordJs(nul_case),
              "REJECT:TypeError:Invalid argument value.");
    EXPECT_TRUE(GetMainFrame()->HasTransientUserActivation());
  }
  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.save_count(), 0);

  // The unconsumed activation still allows a valid call to succeed.
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia', domain: 'example.com', username: 'alice',"
                " password: 'secret123', saveToGpm: true}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 1);
}

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       RejectsStaleContextWithoutCallingMojo) {
  LoadHTMLWithUrlOverride("<html><body>doc 1</body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  v8::Isolate* isolate = Isolate();
  v8::Global<v8::Context> old_context;
  v8::Global<v8::Function> stale_fn;
  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = GetMainFrame()->MainWorldScriptContext();
    ASSERT_FALSE(ctx.IsEmpty());
    old_context.Reset(isolate, ctx);

    v8::Local<v8::Value> fn_val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("chrome.saveAgentPassword"));
    ASSERT_FALSE(fn_val.IsEmpty());
    ASSERT_TRUE(fn_val->IsFunction());
    stale_fn.Reset(isolate, fn_val.As<v8::Function>());
  }

  LoadHTMLWithUrlOverride("<html><body>doc 2</body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = old_context.Get(isolate);
    v8::Context::Scope context_scope(ctx);
    v8::Local<v8::Object> options = v8::Object::New(isolate);
    std::array<v8::Local<v8::Value>, 1> argv = {options};

    v8::TryCatch try_catch(isolate);
    v8::Local<v8::Value> ret;
    ASSERT_TRUE(stale_fn.Get(isolate)
                    ->Call(ctx, ctx->Global(), argv.size(), argv.data())
                    .ToLocal(&ret));
    EXPECT_FALSE(try_catch.HasCaught());
    ASSERT_TRUE(ret->IsPromise());
    v8::Local<v8::Promise> promise = ret.As<v8::Promise>();
    EXPECT_EQ(promise->State(), v8::Promise::kRejected);
    v8::String::Utf8Value reason_str(isolate, promise->Result());
    EXPECT_EQ(std::string_view(*reason_str, reason_str.length()),
              "TypeError: Invalid execution context.");
  }

  EXPECT_EQ(fake_service_.bind_count(), 0);
  EXPECT_EQ(fake_service_.save_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordTest,
       DropsPendingSaveReplyAfterNavigation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);

  fake_service_.set_hold_save_callback(true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ExecuteJavaScriptForTests(
      "chrome.saveAgentPassword({gaiaId: 'gaia', domain: 'example.com',"
      " username: 'alice', password: 'secret', saveToGpm: true});");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_service_.save_count(), 1);
  EXPECT_EQ(fake_service_.disconnect_count(), 0);

  LoadHTMLWithUrlOverride("<html><body>navigated</body></html>", kAllowedUrl);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(fake_service_.disconnect_count(), 1);

  fake_service_.CompletePendingSaveCallback(
      chrome::mojom::SaveAgentPasswordResult::kSuccess);
  base::RunLoop().RunUntilIdle();
}

class RemoteActorCredentialSharingExtensionSavePasswordRelaxActivationTest
    : public RemoteActorCredentialSharingExtensionSavePasswordTest {
 protected:
  RemoteActorCredentialSharingExtensionSavePasswordRelaxActivationTest()
      : RemoteActorCredentialSharingExtensionSavePasswordTest(
            /*require_user_activation=*/false) {}
};

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordRelaxActivationTest,
       AllowsSaveAgentPasswordWithoutUserGesture) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  // When `kRemoteActorCredentialSharingRequireUserActivation` is disabled,
  // `saveAgentPassword` proceeds without transient user activation.
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia', domain: 'example.com', username: 'alice',"
                " password: 'secret123', saveToGpm: true}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 1);

  // Subsequent gestureless calls continue to reach Mojo.
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia_2', domain: 'example.com', username: 'bob',"
                " password: 'secret456'}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 2);
}

class RemoteActorCredentialSharingExtensionSavePasswordActivationTrialTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  static constexpr char kTrialName[] =
      "RequireUserActivationSavePasswordRendererTestTrial";

  RemoteActorCredentialSharingExtensionSavePasswordActivationTrialTest() {
    scoped_refptr<base::FieldTrial> trial =
        base::FieldTrialList::CreateFieldTrial(kTrialName, "Disabled");
    CHECK(trial);

    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        base::StrCat(
            {password_manager::features::kRemoteActorCredentialSharing.name,
             ",",
             password_manager::features::
                 kRemoteActorCredentialSharingSaveNewCredential.name}),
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

TEST_F(RemoteActorCredentialSharingExtensionSavePasswordActivationTrialTest,
       ActivatesFieldTrialOnlyOnFallback) {
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 1. A user-activated `saveAgentPassword()` call consumes transient
  //    activation and reaches Mojo without querying
  //    `kRemoteActorCredentialSharingRequireUserActivation` or activating the
  //    field trial.
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsSaveApiExposedInMainWorld(), true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia_1', domain: 'example.com', username: 'alice',"
                " password: 'secret123'}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 1);
  EXPECT_FALSE(GetMainFrame()->HasTransientUserActivation());
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  // 2. A subsequent gestureless call falls back to querying the feature,
  //    activating the field trial and allowing the request to reach Mojo.
  EXPECT_EQ(CallSaveAgentPasswordJs(
                "{gaiaId: 'gaia_2', domain: 'example.com', username: 'bob',"
                " password: 'secret456'}"),
            "OK:true:NONE");
  EXPECT_EQ(fake_service_.save_count(), 2);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ManualAuthenticationApiNotExposedWhenFeatureDisabled) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);
}

class RemoteActorCredentialSharingExtensionManualAuthenticationTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  explicit RemoteActorCredentialSharingExtensionManualAuthenticationTest(
      bool require_manual_auth_activation = true)
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/true,
            /*require_user_activation=*/false,
            /*enable_save_new_credential=*/false) {
    // `kRemoteActorCredentialSharingRequireUserActivation` is intentionally
    // disabled in the base fixture while
    // `kRemoteActorManualAuthenticationRequireUserActivation` is enabled by
    // default, verifying that manual authentication enforces its own flag.
    std::vector<base::test::FeatureRef> disabled_features;
    if (!require_manual_auth_activation) {
      disabled_features.push_back(
          password_manager::features::
              kRemoteActorManualAuthenticationRequireUserActivation);
    }
    manual_auth_features_.InitWithFeatures(
        /*enabled_features=*/
        {password_manager::features::kRemoteActorManualAuthentication,
         password_manager::features::kRemoteActorManualAuthenticationSearch,
         password_manager::features::kRemoteActorCredentialSharingSearch},
        disabled_features);
  }

 private:
  base::test::ScopedFeatureList manual_auth_features_;
};

class RemoteActorCredentialSharingExtensionManualAuthNoActivationTest
    : public RemoteActorCredentialSharingExtensionManualAuthenticationTest {
 protected:
  RemoteActorCredentialSharingExtensionManualAuthNoActivationTest()
      : RemoteActorCredentialSharingExtensionManualAuthenticationTest(
            /*require_manual_auth_activation=*/false) {}
};

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       ExposedOnGeminiAndSearchOriginsOnly) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  LoadHTMLWithUrlOverride("<html><body></body></html>",
                          "https://search.google.com/search");
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  LoadHTMLWithUrlOverride("<html><body></body></html>", "https://example.com/");
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       RejectsStaleContextWithoutCallingMojo) {
  LoadHTMLWithUrlOverride("<html><body>doc 1</body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  v8::Isolate* isolate = Isolate();
  v8::Global<v8::Context> old_context;
  v8::Global<v8::Function> stale_fn;
  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = GetMainFrame()->MainWorldScriptContext();
    ASSERT_FALSE(ctx.IsEmpty());
    old_context.Reset(isolate, ctx);

    v8::Local<v8::Value> fn_val = GetMainFrame()->ExecuteScriptAndReturnValue(
        blink::WebScriptSource("chrome.requestAgentManualAuthentication"));
    ASSERT_FALSE(fn_val.IsEmpty());
    ASSERT_TRUE(fn_val->IsFunction());
    stale_fn.Reset(isolate, fn_val.As<v8::Function>());
  }

  LoadHTMLWithUrlOverride("<html><body>doc 2</body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> ctx = old_context.Get(isolate);
    v8::Context::Scope context_scope(ctx);
    v8::Local<v8::Object> options = v8::Object::New(isolate);
    ASSERT_TRUE(options
                    ->Set(ctx,
                          v8::String::NewFromUtf8Literal(isolate, "gaiaId"),
                          v8::String::NewFromUtf8Literal(isolate, "gaia_1"))
                    .FromMaybe(false));
    ASSERT_TRUE(
        options
            ->Set(ctx, v8::String::NewFromUtf8Literal(isolate, "domain"),
                  v8::String::NewFromUtf8Literal(isolate, "example.com"))
            .FromMaybe(false));
    ASSERT_TRUE(options
                    ->Set(ctx,
                          v8::String::NewFromUtf8Literal(isolate, "taskId"),
                          v8::String::NewFromUtf8Literal(isolate, "task_1"))
                    .FromMaybe(false));
    std::array<v8::Local<v8::Value>, 1> argv = {options};

    v8::TryCatch try_catch(isolate);
    v8::Local<v8::Value> ret;
    ASSERT_TRUE(stale_fn.Get(isolate)
                    ->Call(ctx, ctx->Global(), argv.size(), argv.data())
                    .ToLocal(&ret));
    EXPECT_FALSE(try_catch.HasCaught());
    ASSERT_TRUE(ret->IsPromise());
    v8::Local<v8::Promise> promise = ret.As<v8::Promise>();
    EXPECT_EQ(promise->State(), v8::Promise::kRejected);
    v8::String::Utf8Value reason_str(isolate, promise->Result());
    EXPECT_EQ(std::string_view(*reason_str, reason_str.length()),
              "TypeError: Invalid execution context.");
  }
  EXPECT_EQ(fake_service_.manual_auth_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       RejectsInvalidArgumentsWithoutConsumingActivation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);

  EXPECT_EQ(CallManualAuthenticationJs(""),
            "REJECT:TypeError:Invalid number of arguments.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'g', domain: 'example.com', taskId: 't'}, {}"),
            "REJECT:TypeError:Invalid number of arguments.");
  EXPECT_EQ(CallManualAuthenticationJs("null"),
            "REJECT:TypeError:options must be an object.");
  EXPECT_EQ(CallManualAuthenticationJs("[]"),
            "REJECT:TypeError:options must be an object.");
  EXPECT_EQ(CallManualAuthenticationJs("() => {}"),
            "REJECT:TypeError:options must be an object.");
  EXPECT_EQ(CallManualAuthenticationJs("{gaiaId: 'g', domain: 'd'}"),
            "REJECT:TypeError:gaiaId, domain, and taskId must be strings.");
  EXPECT_EQ(
      CallManualAuthenticationJs("{gaiaId: 'g', domain: 'd', taskId: 't', "
                                 "defaultSaveToGpm: 'true'}"),
      "REJECT:TypeError:options.defaultSaveToGpm must be a boolean.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: '', domain: 'example.com', taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'g'.repeat(256), domain: 'example.com', "
                "taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia', domain: 'example.com', taskId: '   '}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia', domain: '   ', taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia', domain: ' example.com', taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia', domain: '127.0.0.1', taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia', domain: 'localhost', taskId: 'task_1'}"),
            "REJECT:TypeError:Invalid argument value.");
  EXPECT_EQ(CallManualAuthenticationJs(
                "{get gaiaId() { throw new RangeError('getter boom'); }}"),
            "REJECT:RangeError:getter boom");
  EXPECT_EQ(fake_service_.manual_auth_count(), 0);
  EXPECT_TRUE(GetMainFrame()->HasTransientUserActivation());
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       FailsClosedWithoutTransientUserActivation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  EXPECT_EQ(CallManualAuthenticationJs("{gaiaId: 'gaia_1', domain: "
                                       "'example.com', taskId: 'task_1'}"),
            "OK:FAILED:NONE");
  EXPECT_EQ(fake_service_.manual_auth_count(), 0);
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthNoActivationTest,
       AllowsGesturelessCallWhenActivationRequirementDisabled) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);
  ASSERT_FALSE(GetMainFrame()->HasTransientUserActivation());

  fake_service_.set_next_manual_auth_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  EXPECT_EQ(CallManualAuthenticationJs("{gaiaId: 'gaia_1', domain: "
                                       "'example.com', taskId: 'task_1'}"),
            "OK:SUCCESS:NONE");
  EXPECT_EQ(fake_service_.manual_auth_count(), 1);
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       ResolvesMappedOutcomesAndForwardsOptions) {
  using Result = chrome::mojom::RequestAgentAuthenticationResult;

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  // Poison `Object.prototype.status` and `Object.prototype.reason` with
  // throwing setters; `CreateDataProperty` must bypass them cleanly.
  ExecuteJavaScriptForTests(
      "Object.defineProperty(Object.prototype, 'status', {"
      "  configurable: true,"
      "  set() { throw new Error('status setter hijacked'); }"
      "});"
      "Object.defineProperty(Object.prototype, 'reason', {"
      "  configurable: true,"
      "  set() { throw new Error('reason setter hijacked'); }"
      "});");

  struct OutcomeCase {
    Result result;
    std::string_view expected_js;
  };
  static constexpr std::array<OutcomeCase, 5> kOutcomes = {{
      {Result::kSuccess, "OK:SUCCESS:NONE"},
      {Result::kCancelled, "OK:CANCELLED:NONE"},
      {Result::kFailed, "OK:FAILED:NONE"},
      {Result::kAccountMismatch, "OK:FAILED:ACCOUNT_MISMATCH"},
      {Result::kUploadFailed, "OK:FAILED:UPLOAD_FAILED"},
  }};

  int expected_calls = 0;
  for (const OutcomeCase& c : kOutcomes) {
    SCOPED_TRACE(c.expected_js);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    fake_service_.set_next_manual_auth_result(c.result);
    EXPECT_EQ(
        CallManualAuthenticationJs("{gaiaId: 'gaia_1', domain: 'example.com', "
                                   "taskId: 'task_1'}"),
        c.expected_js);
    ++expected_calls;
    EXPECT_EQ(fake_service_.manual_auth_count(), expected_calls);
    EXPECT_FALSE(GetMainFrame()->HasTransientUserActivation());
    ASSERT_NE(fake_service_.last_manual_auth_options(), nullptr);
    EXPECT_EQ(fake_service_.last_manual_auth_options()->gaia_id, "gaia_1");
    EXPECT_EQ(fake_service_.last_manual_auth_options()->domain, "example.com");
    EXPECT_EQ(fake_service_.last_manual_auth_options()->task_id, "task_1");
    EXPECT_FALSE(fake_service_.last_manual_auth_options()->default_save_to_gpm);
  }

  fake_service_.set_next_manual_auth_result(Result::kSuccess);
  for (bool default_save : {true, false}) {
    SCOPED_TRACE(default_save);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    EXPECT_EQ(
        CallManualAuthenticationJs(base::StrCat(
            {"{gaiaId: 'gaia_2', domain: 'example.com', taskId: 'task_2', "
             "defaultSaveToGpm: ",
             default_save ? "true" : "false", "}"})),
        "OK:SUCCESS:NONE");
    ASSERT_NE(fake_service_.last_manual_auth_options(), nullptr);
    EXPECT_EQ(fake_service_.last_manual_auth_options()->default_save_to_gpm,
              default_save);
  }
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthenticationTest,
       DropsPendingManualAuthReplyAfterNavigation) {
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsManualAuthApiExposedInMainWorld(), true);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);

  fake_service_.set_hold_manual_auth_callback(true);
  base::RunLoop request_loop;
  fake_service_.set_on_manual_auth_request(request_loop.QuitClosure());
  v8::Isolate* isolate = Isolate();
  v8::Global<v8::Promise> old_promise;
  {
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> promise_val =
        GetMainFrame()->ExecuteScriptAndReturnValue(blink::WebScriptSource(
            "chrome.requestAgentManualAuthentication("
            "    {gaiaId: 'gaia_1', domain: 'example.com', taskId: "
            "'task_1'});"));
    ASSERT_FALSE(promise_val.IsEmpty());
    ASSERT_TRUE(promise_val->IsPromise());
    old_promise.Reset(isolate, promise_val.As<v8::Promise>());
  }
  request_loop.Run();
  ASSERT_EQ(fake_service_.manual_auth_count(), 1);

  base::RunLoop disconnect_loop;
  fake_service_.set_on_disconnect(disconnect_loop.QuitClosure());
  LoadHTMLWithUrlOverride("<html><body>navigated</body></html>", kAllowedUrl);
  disconnect_loop.Run();
  EXPECT_EQ(fake_service_.disconnect_count(), 1);

  // Completing the orphaned callback after navigation must not crash or settle
  // the previous document's promise. Flush the main-thread task queue so any
  // queued Mojo reply or microtask would run before checking `kPending`.
  fake_service_.CompletePendingManualAuthCallback(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  base::RunLoop flush_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  v8::HandleScope handle_scope(isolate);
  EXPECT_EQ(old_promise.Get(isolate)->State(), v8::Promise::kPending);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ManualAuthenticationGeminiOnlyDoesNotExposeOnSearch) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/
      {password_manager::features::kRemoteActorManualAuthentication,
       password_manager::features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{
          password_manager::features::kRemoteActorManualAuthenticationSearch});

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  LoadHTMLWithUrlOverride("<html><body></body></html>",
                          "https://search.google.com/search");
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);

  LoadHTMLWithUrlOverride("<html><body></body></html>", "https://example.com/");
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ManualAuthenticationSearchOnlyDoesNotExposeOnGemini) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/
      {password_manager::features::kRemoteActorManualAuthenticationSearch,
       password_manager::features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{
          password_manager::features::kRemoteActorManualAuthentication});

  LoadHTMLWithUrlOverride("<html><body></body></html>",
                          "https://search.google.com/search");
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), true);

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);

  LoadHTMLWithUrlOverride("<html><body></body></html>", "https://example.com/");
  EXPECT_EQ(IsManualAuthApiExposedInMainWorld(), false);
}

class RemoteActorCredentialSharingExtensionManualAuthTrialTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  static constexpr char kGeminiTrialName[] = "ManualAuthGeminiRendererTrial";
  static constexpr char kSearchTrialName[] = "ManualAuthSearchRendererTrial";

  RemoteActorCredentialSharingExtensionManualAuthTrialTest() {
    scoped_refptr<base::FieldTrial> gemini_trial =
        base::FieldTrialList::CreateFieldTrial(kGeminiTrialName, "Enabled");
    scoped_refptr<base::FieldTrial> search_trial =
        base::FieldTrialList::CreateFieldTrial(kSearchTrialName, "Enabled");
    CHECK(gemini_trial);
    CHECK(search_trial);

    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        base::StrCat(
            {password_manager::features::kRemoteActorCredentialSharing.name,
             ",",
             password_manager::features::kRemoteActorCredentialSharingSearch
                 .name}),
        /*disable_features=*/"");
    feature_list->RegisterFieldTrialOverride(
        password_manager::features::kRemoteActorManualAuthentication.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, gemini_trial.get());
    feature_list->RegisterFieldTrialOverride(
        password_manager::features::kRemoteActorManualAuthenticationSearch.name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, search_trial.get());
    trial_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

 private:
  base::test::ScopedFeatureList trial_feature_list_;
};

TEST_F(RemoteActorCredentialSharingExtensionManualAuthTrialTest,
       DoesNotActivateManualAuthTrialsOnUnrelatedOrigins) {
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kSearchTrialName));

  LoadHTMLWithUrlOverride("<html><body></body></html>", "https://example.com/");
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kSearchTrialName));

  LoadHTMLWithUrlOverride("<html><body></body></html>",
                          "https://search.google.com/search");
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kSearchTrialName));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));

  // Invoking the API on Search must not activate the Gemini trial either.
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  fake_service_.set_next_manual_auth_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia_1', domain: 'example.com', taskId: 'task_1'}"),
            "OK:SUCCESS:NONE");
  EXPECT_EQ(fake_service_.manual_auth_count(), 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));
}

TEST_F(RemoteActorCredentialSharingExtensionManualAuthTrialTest,
       GeminiCallDoesNotActivateSearchTrial) {
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kSearchTrialName));

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kGeminiTrialName));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kSearchTrialName));

  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  fake_service_.set_next_manual_auth_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  EXPECT_EQ(CallManualAuthenticationJs(
                "{gaiaId: 'gaia_1', domain: 'example.com', taskId: 'task_1'}"),
            "OK:SUCCESS:NONE");
  EXPECT_EQ(fake_service_.manual_auth_count(), 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kSearchTrialName));
}

class RemoteActorCredentialSharingExtensionSearchIframeTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  RemoteActorCredentialSharingExtensionSearchIframeTest()
      : RemoteActorCredentialSharingExtensionTest(
            /*enable_already_consented=*/true,
            /*require_user_activation=*/false,
            /*enable_save_new_credential=*/true) {
    search_iframe_features_.InitWithFeatures(
        /*enabled_features=*/
        {password_manager::features::kRemoteActorCredentialSharingSearch,
         password_manager::features::kRemoteActorCredentialSharingSearchIframe,
         password_manager::features::
             kRemoteActorCredentialSharingOriginIsolation,
         password_manager::features::kRemoteActorManualAuthenticationSearch},
        /*disabled_features=*/
        {password_manager::features::
             kRemoteActorManualAuthenticationRequireUserActivation});
  }

  blink::WebLocalFrame* LoadChildFrame(blink::WebLocalFrame* parent,
                                       std::string_view html,
                                       std::string_view url) {
    blink::WebFrame* child = parent->FirstChild();
    if (!child || !child->IsWebLocalFrame()) {
      return nullptr;
    }
    blink::WebLocalFrame* child_local = child->ToWebLocalFrame();
    content::RenderFrame* child_render_frame =
        content::RenderFrame::FromWebFrame(child_local);
    if (!child_render_frame) {
      return nullptr;
    }
    child_render_frame->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(
            chrome::mojom::RemoteActorCredentialSharing::Name_,
            base::BindRepeating(&FakeRemoteActorCredentialSharing::Bind,
                                base::Unretained(&fake_service_)));
    content::FrameLoadWaiter waiter(child_render_frame);
    child_render_frame->LoadHTMLStringForTesting(
        html, GURL(url), "UTF-8", GURL(),
        /*replace_current_item=*/false);
    waiter.Wait();
    return child_local;
  }

  std::optional<bool> EvalBoolInFrame(blink::WebLocalFrame* frame,
                                      std::string_view script) {
    v8::Isolate* isolate = Isolate();
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> val = frame->ExecuteScriptAndReturnValue(
        blink::WebScriptSource(blink::WebString::FromUtf8(script)));
    if (val.IsEmpty() || !val->IsBoolean()) {
      return std::nullopt;
    }
    return val->BooleanValue(isolate);
  }

 private:
  base::test::ScopedFeatureList search_iframe_features_;
};

TEST_F(RemoteActorCredentialSharingExtensionSearchIframeTest,
       SearchIframeExposesAuthAndManualAuthConsumesActivation) {
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>",
      "https://www.google.com/search?q=test");
  EXPECT_EQ(IsApiExposedInMainWorld(), false);

  blink::WebLocalFrame* child =
      LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                     "https://search.google.com/button");
  ASSERT_NE(child, nullptr);

  // `chrome.requestAgentAuthentication` and
  // `chrome.requestAgentManualAuthentication` are exposed in the subframe,
  // while `chrome.saveAgentPassword` stays main-frame only.
  EXPECT_EQ(EvalBoolInFrame(
                child,
                "typeof chrome !== 'undefined' && "
                "typeof chrome.requestAgentAuthentication === 'function'"),
            true);
  EXPECT_EQ(
      EvalBoolInFrame(
          child,
          "typeof chrome !== 'undefined' && "
          "typeof chrome.requestAgentManualAuthentication === 'function'"),
      true);
  EXPECT_EQ(EvalBoolInFrame(child,
                            "typeof chrome !== 'undefined' && "
                            "typeof chrome.saveAgentPassword !== 'undefined'"),
            false);

  // Even though `kRemoteActorCredentialSharingRequireUserActivation` is
  // disabled, subframe calls without activation fail without calling Mojo.
  ASSERT_FALSE(child->HasTransientUserActivation());
  EXPECT_EQ(EvalBoolInFrame(child,
                            "(() => {"
                            "  window.subRes = -1;"
                            "  chrome.requestAgentAuthentication("
                            "      'g1', 'example.com', 't1', (ok) => { "
                            "window.subRes = ok ? 1 : 0; });"
                            "  return window.subRes === 0;"
                            "})()"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 0);

  // `requestAgentManualAuthentication` also requires transient user activation
  // in subframes even though
  // `kRemoteActorManualAuthenticationRequireUserActivation` is disabled.
  ASSERT_FALSE(child->HasTransientUserActivation());
  RunScriptAndWaitForDone(
      child,
      "window.manualRes = '';"
      "chrome.requestAgentManualAuthentication("
      "    {gaiaId: 'g1', domain: 'example.com', taskId: 'm1',"
      "     defaultSaveToGpm: true})"
      "    .then((r) => { window.manualRes = r.status; window.__testDone(); "
      "});");
  EXPECT_EQ(EvalBoolInFrame(child, "window.manualRes === 'FAILED'"), true);
  EXPECT_EQ(fake_service_.manual_auth_count(), 0);

  // Invalid `userHasAlreadyConsented` type still throws TypeError without
  // consuming transient user activation.
  child->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  ASSERT_TRUE(child->HasTransientUserActivation());
  EXPECT_EQ(EvalBoolInFrame(
                child,
                "(() => {"
                "  try {"
                "    chrome.requestAgentAuthentication("
                "        'g1', 'example.com', 't1', {userHasAlreadyConsented: "
                "'bad'},"
                "        () => {});"
                "    return false;"
                "  } catch (e) {"
                "    return e instanceof TypeError;"
                "  }"
                "})()"),
            true);
  EXPECT_TRUE(child->HasTransientUserActivation());
  EXPECT_EQ(fake_service_.request_count(), 0);

  // Valid `requestAgentAuthentication` call with `{userHasAlreadyConsented:
  // true}` succeeds, checks transient activation without consuming it, and
  // forwards `user_has_already_consented` as true.
  fake_service_.set_next_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  RunScriptAndWaitForDone(
      child,
      "window.subRes = -1;"
      "chrome.requestAgentAuthentication("
      "    'g1', 'example.com', 't1', {userHasAlreadyConsented: true},"
      "    (ok) => { window.subRes = ok ? 1 : 0; window.__testDone(); });");
  EXPECT_EQ(EvalBoolInFrame(child, "window.subRes === 1"), true);
  EXPECT_TRUE(child->HasTransientUserActivation());
  EXPECT_EQ(fake_service_.request_count(), 1);
  EXPECT_TRUE(fake_service_.last_user_has_already_consented());

  // Chaining `requestAgentManualAuthentication` on the same unconsumed click
  // succeeds, consumes transient activation, and forwards `defaultSaveToGpm`.
  fake_service_.set_next_manual_auth_result(
      chrome::mojom::RequestAgentAuthenticationResult::kSuccess);
  RunScriptAndWaitForDone(
      child,
      "window.manualRes = '';"
      "chrome.requestAgentManualAuthentication("
      "    {gaiaId: 'g1', domain: 'example.com', taskId: 'm2',"
      "     defaultSaveToGpm: true})"
      "    .then((r) => { window.manualRes = r.status; window.__testDone(); "
      "});");
  EXPECT_EQ(EvalBoolInFrame(child, "window.manualRes === 'SUCCESS'"), true);
  EXPECT_FALSE(child->HasTransientUserActivation());
  EXPECT_EQ(fake_service_.manual_auth_count(), 1);
  ASSERT_TRUE(fake_service_.last_manual_auth_options());
  EXPECT_TRUE(fake_service_.last_manual_auth_options()->default_save_to_gpm);

  // Once activation is consumed, subsequent calls to either API without a fresh
  // click fail without reaching Mojo.
  EXPECT_EQ(EvalBoolInFrame(child,
                            "(() => {"
                            "  window.subRes = -1;"
                            "  chrome.requestAgentAuthentication("
                            "      'g1', 'example.com', 't2', (ok) => { "
                            "window.subRes = ok ? 1 : 0; });"
                            "  return window.subRes === 0;"
                            "})()"),
            true);
  EXPECT_EQ(fake_service_.request_count(), 1);

  RunScriptAndWaitForDone(
      child,
      "window.manualRes = '';"
      "chrome.requestAgentManualAuthentication("
      "    {gaiaId: 'g1', domain: 'example.com', taskId: 'm3'})"
      "    .then((r) => { window.manualRes = r.status; window.__testDone(); "
      "});");
  EXPECT_EQ(EvalBoolInFrame(child, "window.manualRes === 'FAILED'"), true);
  EXPECT_EQ(fake_service_.manual_auth_count(), 1);
}

TEST_F(RemoteActorCredentialSharingExtensionSearchIframeTest,
       SearchIframeNotExposedInDisallowedContexts) {
  constexpr char kCheckExposed[] =
      "typeof chrome !== 'undefined' && "
      "typeof chrome.requestAgentAuthentication === 'function'";

  // 1. Wrong embedder origin (`https://evil.example/`).
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>",
      "https://evil.example/");
  blink::WebLocalFrame* child =
      LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                     "https://search.google.com/button");
  ASSERT_NE(child, nullptr);
  EXPECT_EQ(EvalBoolInFrame(child, kCheckExposed), false);

  // 2. Nested grandchild iframe (`www.google.com -> www.google.com ->
  //    search.google.com`).
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='middle'></iframe></body></html>",
      "https://www.google.com/");
  blink::WebLocalFrame* middle = LoadChildFrame(
      GetMainFrame(),
      "<html><body><iframe id='grandchild'></iframe></body></html>",
      "https://www.google.com/inner");
  ASSERT_NE(middle, nullptr);
  blink::WebLocalFrame* grandchild = LoadChildFrame(
      middle, "<html><body></body></html>", "https://search.google.com/button");
  ASSERT_NE(grandchild, nullptr);
  EXPECT_EQ(EvalBoolInFrame(grandchild, kCheckExposed), false);

  // 3. Gemini iframe inside `www.google.com`.
  LoadHTMLWithUrlOverride(
      "<html><body><iframe id='child'></iframe></body></html>",
      "https://www.google.com/");
  blink::WebLocalFrame* gemini_child =
      LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                     "https://gemini.google.com/app");
  ASSERT_NE(gemini_child, nullptr);
  EXPECT_EQ(EvalBoolInFrame(gemini_child, kCheckExposed), false);

  // 4. Renderer process not locked to site.
  {
    auto unlocked =
        RemoteActorCredentialSharingExtension::SetIsLockedToSiteForTesting(
            false);
    LoadHTMLWithUrlOverride(
        "<html><body><iframe id='child'></iframe></body></html>",
        "https://www.google.com/");
    blink::WebLocalFrame* unlocked_child =
        LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                       "https://search.google.com/button");
    ASSERT_NE(unlocked_child, nullptr);
    EXPECT_EQ(EvalBoolInFrame(unlocked_child, kCheckExposed), false);
  }

  // 5. Kill switches disabled (`SearchIframe`, `OriginIsolation`).
  for (const base::Feature* disabled_feature : {
           &password_manager::features::
               kRemoteActorCredentialSharingSearchIframe,
           &password_manager::features::
               kRemoteActorCredentialSharingOriginIsolation,
       }) {
    SCOPED_TRACE(disabled_feature->name);
    base::test::ScopedFeatureList disable_list;
    disable_list.InitAndDisableFeature(*disabled_feature);
    LoadHTMLWithUrlOverride(
        "<html><body><iframe id='child'></iframe></body></html>",
        "https://www.google.com/");
    blink::WebLocalFrame* disabled_child =
        LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                       "https://search.google.com/button");
    ASSERT_NE(disabled_child, nullptr);
    EXPECT_EQ(EvalBoolInFrame(disabled_child, kCheckExposed), false);
    EXPECT_EQ(
        EvalBoolInFrame(
            disabled_child,
            "typeof chrome !== 'undefined' && "
            "typeof chrome.requestAgentManualAuthentication !== 'undefined'"),
        false);
  }

  // 6. Search manual-auth flag disabled (even when Gemini manual-auth flag is
  //    enabled) hides `requestAgentManualAuthentication` while keeping
  //    `requestAgentAuthentication` exposed.
  {
    base::test::ScopedFeatureList manual_flag_list;
    manual_flag_list.InitWithFeatures(
        {password_manager::features::kRemoteActorManualAuthentication},
        {password_manager::features::kRemoteActorManualAuthenticationSearch});
    LoadHTMLWithUrlOverride(
        "<html><body><iframe id='child'></iframe></body></html>",
        "https://www.google.com/");
    blink::WebLocalFrame* no_manual_child =
        LoadChildFrame(GetMainFrame(), "<html><body></body></html>",
                       "https://search.google.com/button");
    ASSERT_NE(no_manual_child, nullptr);
    EXPECT_EQ(EvalBoolInFrame(no_manual_child, kCheckExposed), true);
    EXPECT_EQ(
        EvalBoolInFrame(
            no_manual_child,
            "typeof chrome !== 'undefined' && "
            "typeof chrome.requestAgentManualAuthentication !== 'undefined'"),
        false);
  }
}

class RemoteActorCredentialSharingExtensionErrorDetailsTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  RemoteActorCredentialSharingExtensionErrorDetailsTest() {
    error_details_features_.InitAndEnableFeature(
        password_manager::features::kRemoteActorCredentialSharingErrorDetails);
  }

 private:
  base::test::ScopedFeatureList error_details_features_;
};

TEST_F(RemoteActorCredentialSharingExtensionErrorDetailsTest,
       MapsAllMojoResultsAndPreservesBackwardsCompatibility) {
  using Result = chrome::mojom::RequestAgentAuthenticationResult;
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);

  struct TestCase {
    Result mojo_result;
    const char* expected_outcome;
  };
  constexpr std::array<TestCase, 6> kCases = {{
      {Result::kSuccess, "2:true:SUCCESS:NONE"},
      {Result::kCancelled, "2:false:CANCELLED:NONE"},
      {Result::kFailed, "2:false:FAILED:NONE"},
      {Result::kNoPassword, "2:false:FAILED:NO_PASSWORD"},
      {Result::kAccountMismatch, "2:false:FAILED:ACCOUNT_MISMATCH"},
      {Result::kUploadFailed, "2:false:FAILED:UPLOAD_FAILED"},
  }};

  for (const TestCase& test_case : kCases) {
    fake_service_.set_next_result(test_case.mojo_result);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(),
              test_case.expected_outcome);
  }

  // Legacy 1-argument callers continue receiving only the boolean result.
  fake_service_.set_next_result(Result::kSuccess);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_1", "example.com", "task_1"),
            true);

  fake_service_.set_next_result(Result::kAccountMismatch);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthentication("gaia_1", "example.com", "task_1"),
            false);

  // Renderer-side missing user activation produces opaque FAILED without IPC.
  const int requests_before = fake_service_.request_count();
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(), "2:false:FAILED:NONE");
  EXPECT_EQ(fake_service_.request_count(), requests_before);

  // Object.prototype setter poisoning must not intercept `status` or `reason`,
  // and reason-less outcomes must still omit an own `reason` property.
  ExecuteJavaScriptForTests(
      "window.poisonCalls = 0;"
      "Object.defineProperty(Object.prototype, 'status', {"
      "  configurable: true,"
      "  set() { window.poisonCalls++; },"
      "});"
      "Object.defineProperty(Object.prototype, 'reason', {"
      "  configurable: true,"
      "  set() { window.poisonCalls++; },"
      "});");
  fake_service_.set_next_result(Result::kNoPassword);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(),
            "2:false:FAILED:NO_PASSWORD");
  fake_service_.set_next_result(Result::kFailed);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(), "2:false:FAILED:NONE");
  int poison_calls = -1;
  ASSERT_TRUE(ExecuteJavaScriptAndReturnIntValue(u"window.poisonCalls;",
                                                 &poison_calls));
  EXPECT_EQ(poison_calls, 0);
}

TEST_F(RemoteActorCredentialSharingExtensionTest,
       ErrorDetailsFlagDisabledPassesOnlySingleBooleanArgument) {
  using Result = chrome::mojom::RequestAgentAuthenticationResult;
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);

  for (Result result :
       {Result::kSuccess, Result::kCancelled, Result::kFailed,
        Result::kNoPassword, Result::kAccountMismatch, Result::kUploadFailed}) {
    fake_service_.set_next_result(result);
    GetMainFrame()->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kTest);
    EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(),
              result == Result::kSuccess ? "1:true" : "1:false");
  }

  // Renderer-side missing user activation also passes only 1 argument.
  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(), "1:false");
}

class RemoteActorCredentialSharingExtensionErrorDetailsTrialTest
    : public RemoteActorCredentialSharingExtensionTest {
 protected:
  static constexpr char kTrialName[] = "AuthErrorDetailsRendererTrial";

  RemoteActorCredentialSharingExtensionErrorDetailsTrialTest() {
    scoped_refptr<base::FieldTrial> trial =
        base::FieldTrialList::CreateFieldTrial(kTrialName, "Enabled");
    CHECK(trial);
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(
        password_manager::features::kRemoteActorCredentialSharing.name,
        /*disable_features=*/"");
    feature_list->RegisterFieldTrialOverride(
        password_manager::features::kRemoteActorCredentialSharingErrorDetails
            .name,
        base::FeatureList::OVERRIDE_ENABLE_FEATURE, trial.get());
    trial_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

 private:
  base::test::ScopedFeatureList trial_feature_list_;
};

TEST_F(RemoteActorCredentialSharingExtensionErrorDetailsTrialTest,
       InstallDoesNotActivateErrorDetailsTrialUntilResultReturned) {
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  LoadHTMLWithUrlOverride("<html><body></body></html>", kAllowedUrl);
  ASSERT_EQ(IsApiExposedInMainWorld(), true);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kTrialName));

  fake_service_.set_next_result(
      chrome::mojom::RequestAgentAuthenticationResult::kNoPassword);
  GetMainFrame()->NotifyUserActivation(
      blink::mojom::UserActivationNotificationType::kTest);
  EXPECT_EQ(CallRequestAgentAuthenticationWithDetails(),
            "2:false:FAILED:NO_PASSWORD");
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kTrialName));
}
}  // namespace
