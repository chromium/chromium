// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/service_worker/service_worker_container.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/messaging/delegated_capability.mojom-blink.h"
#include "third_party/blink/public/mojom/script/script_type.mojom-blink.h"
#include "third_party/blink/public/platform/modules/service_worker/web_service_worker_provider.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/renderer/bindings/core/v8/dictionary.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_gc_controller.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/events/message_event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/modules/service_worker/navigator_service_worker.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

// Promise-related test support.

class StubScriptFunction : public ThenCallable<IDLAny, StubScriptFunction> {
 public:
  void React(ScriptState*, ScriptValue result) { result_ = result; }
  ScriptValue Result() const {
    CHECK(!result_.IsEmpty());
    return result_;
  }

  void Trace(Visitor* visitor) const override {
    ThenCallable<IDLAny, StubScriptFunction>::Trace(visitor);
    visitor->Trace(result_);
  }

 private:
  ScriptValue result_;
};

class ScriptValueTest {
 public:
  virtual ~ScriptValueTest() = default;
  virtual void operator()(ScriptState*, ScriptValue) const = 0;
};

// Runs microtasks and expects |promise| to be rejected. Calls
// |valueTest| with the value passed to |reject|, if any.
void ExpectRejected(ScriptState* script_state,
                    ScriptPromise<ServiceWorkerRegistration>& promise,
                    const ScriptValueTest& value_test) {
  StubScriptFunction* rejected = MakeGarbageCollected<StubScriptFunction>();
  promise.Catch(script_state, rejected);
  script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
      script_state->GetIsolate());
  value_test(script_state, rejected->Result());
}

// DOM-related test support.

// Matches a ScriptValue and a DOMException with a specific name and message.
class ExpectDOMException : public ScriptValueTest {
 public:
  ExpectDOMException(const String& expected_name,
                     const String& expected_message)
      : expected_name_(expected_name), expected_message_(expected_message) {}

  ~ExpectDOMException() override = default;

  void operator()(ScriptState* script_state, ScriptValue value) const override {
    DOMException* exception = V8DOMException::ToWrappable(
        script_state->GetIsolate(), value.V8Value());
    EXPECT_TRUE(exception) << "the value should be a DOMException";
    if (!exception)
      return;
    EXPECT_EQ(expected_name_, exception->name());
    EXPECT_EQ(expected_message_, exception->message());
  }

 private:
  String expected_name_;
  String expected_message_;
};

// Matches a ScriptValue and a TypeError with a message.
class ExpectTypeError : public ScriptValueTest {
 public:
  ExpectTypeError(const String& expected_message)
      : expected_message_(expected_message) {}

  ~ExpectTypeError() override = default;

  void operator()(ScriptState* script_state, ScriptValue value) const override {
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::Local<v8::Context> context = script_state->GetContext();
    v8::Local<v8::Object> error_object =
        value.V8Value()->ToObject(context).ToLocalChecked();
    v8::Local<v8::Value> name =
        error_object->Get(context, V8String(isolate, "name")).ToLocalChecked();
    v8::Local<v8::Value> message =
        error_object->Get(context, V8String(isolate, "message"))
            .ToLocalChecked();

    EXPECT_EQ("TypeError",
              ToCoreString(isolate, name->ToString(context).ToLocalChecked()));
    EXPECT_EQ(
        expected_message_,
        ToCoreString(isolate, message->ToString(context).ToLocalChecked()));
  }

 private:
  String expected_message_;
};

// Service Worker-specific tests.

class NotReachedWebServiceWorkerProvider : public WebServiceWorkerProvider {
 public:
  ~NotReachedWebServiceWorkerProvider() override = default;

  void RegisterServiceWorker(
      const WebURL& scope,
      const WebURL& script_url,
      blink::mojom::blink::ScriptType script_type,
      mojom::ServiceWorkerUpdateViaCache update_via_cache,
      const WebFetchClientSettingsObject& fetch_client_settings_object,
      std::unique_ptr<WebServiceWorkerRegistrationCallbacks> callbacks)
      override {
    ADD_FAILURE()
        << "the provider should not be called to register a Service Worker";
  }

  bool ValidateScopeAndScriptURL(const WebURL& scope,
                                 const WebURL& script_url,
                                 WebString* error_message) override {
    return true;
  }
};

class ServiceWorkerContainerTest : public PageTestBase {
 protected:
  void SetUp() override { PageTestBase::SetUp(gfx::Size()); }

  ~ServiceWorkerContainerTest() override {
    ThreadState::Current()->CollectAllGarbageForTesting();
  }

  ScriptState* GetScriptState() {
    return ToScriptStateForMainWorld(GetDocument().GetFrame());
  }

  void SetPageURL(const String& url) { NavigateTo(KURL(NullUrl(), url)); }

  void TestRegisterRejected(const String& script_url,
                            const String& scope,
                            const ScriptValueTest& value_test) {
    // When the registration is rejected, a register call must not reach
    // the provider.
    ServiceWorkerContainer* container =
        ServiceWorkerContainer::CreateForTesting(
            *GetFrame().DomWindow(),
            std::make_unique<NotReachedWebServiceWorkerProvider>());
    ScriptState::Scope script_scope(GetScriptState());
    RegistrationOptions* options = RegistrationOptions::Create();
    options->setScope(scope);
    ScriptPromise<ServiceWorkerRegistration> promise =
        container->registerServiceWorkerWithoutTrustedTypes(
            GetScriptState(), script_url, options);
    ExpectRejected(GetScriptState(), promise, value_test);
  }

  void TestGetRegistrationRejected(const String& document_url,
                                   const ScriptValueTest& value_test) {
    ServiceWorkerContainer* container =
        ServiceWorkerContainer::CreateForTesting(
            *GetFrame().DomWindow(),
            std::make_unique<NotReachedWebServiceWorkerProvider>());
    ScriptState::Scope script_scope(GetScriptState());
    ScriptPromise<ServiceWorkerRegistration> promise =
        container->getRegistration(GetScriptState(), document_url);
    ExpectRejected(GetScriptState(), promise, value_test);
  }
};

TEST_F(ServiceWorkerContainerTest, Register_CrossOriginScriptIsRejected) {
  SetPageURL("https://www.example.com");
  TestRegisterRejected(
      "https://www.example.com:8080/",  // Differs by port
      "https://www.example.com/",
      ExpectDOMException("SecurityError",
                         "Failed to register a ServiceWorker: The origin of "
                         "the provided scriptURL "
                         "('https://www.example.com:8080') does not match the "
                         "current origin ('https://www.example.com')."));
}

TEST_F(ServiceWorkerContainerTest, Register_UnsupportedSchemeIsRejected) {
  SetPageURL("https://www.example.com");
  TestRegisterRejected(
      "https://www.example.com",
      "wss://www.example.com/",  // Only support http and https
      ExpectTypeError(
          "Failed to register a ServiceWorker: The URL protocol "
          "of the scope ('wss://www.example.com/') is not supported."));
}

TEST_F(ServiceWorkerContainerTest, Register_CrossOriginScopeIsRejected) {
  SetPageURL("https://www.example.com");
  TestRegisterRejected(
      "https://www.example.com",
      "http://www.example.com/",  // Differs by protocol
      ExpectDOMException("SecurityError",
                         "Failed to register a ServiceWorker: The origin of "
                         "the provided scope ('http://www.example.com') does "
                         "not match the current origin "
                         "('https://www.example.com')."));
}

TEST_F(ServiceWorkerContainerTest, GetRegistration_CrossOriginURLIsRejected) {
  SetPageURL("https://www.example.com/");
  TestGetRegistrationRejected(
      "https://foo.example.com/",  // Differs by host
      ExpectDOMException("SecurityError",
                         "Failed to get a ServiceWorkerRegistration: The "
                         "origin of the provided documentURL "
                         "('https://foo.example.com') does not match the "
                         "current origin ('https://www.example.com')."));
}

class StubWebServiceWorkerProvider {
  DISALLOW_NEW();

 public:
  StubWebServiceWorkerProvider()
      : register_call_count_(0),
        get_registration_call_count_(0),
        script_type_(mojom::blink::ScriptType::kClassic),
        update_via_cache_(mojom::ServiceWorkerUpdateViaCache::kImports) {}

  // Creates a WebServiceWorkerProvider. This can outlive the
  // StubWebServiceWorkerProvider, but |registerServiceWorker| and
  // other methods must not be called after the
  // StubWebServiceWorkerProvider dies.
  std::unique_ptr<WebServiceWorkerProvider> Provider() {
    return std::make_unique<WebServiceWorkerProviderImpl>(*this);
  }

  size_t RegisterCallCount() { return register_call_count_; }
  const WebURL& RegisterScope() { return register_scope_; }
  const WebURL& RegisterScriptURL() { return register_script_url_; }
  size_t GetRegistrationCallCount() { return get_registration_call_count_; }
  const WebURL& GetRegistrationURL() { return get_registration_url_; }
  mojom::blink::ScriptType ScriptType() const { return script_type_; }
  mojom::ServiceWorkerUpdateViaCache UpdateViaCache() const {
    return update_via_cache_;
  }

 private:
  class WebServiceWorkerProviderImpl : public WebServiceWorkerProvider {
   public:
    WebServiceWorkerProviderImpl(StubWebServiceWorkerProvider& owner)
        : owner_(owner) {}

    ~WebServiceWorkerProviderImpl() override = default;

    void RegisterServiceWorker(
        const WebURL& scope,
        const WebURL& script_url,
        blink::mojom::blink::ScriptType script_type,
        mojom::ServiceWorkerUpdateViaCache update_via_cache,
        const WebFetchClientSettingsObject& fetch_client_settings_object,
        std::unique_ptr<WebServiceWorkerRegistrationCallbacks> callbacks)
        override {
      owner_->register_call_count_++;
      owner_->register_scope_ = scope;
      owner_->register_script_url_ = script_url;
      owner_->script_type_ = script_type;
      owner_->update_via_cache_ = update_via_cache;
      registration_callbacks_to_delete_.push_back(std::move(callbacks));
    }

    void GetRegistration(
        const WebURL& document_url,
        std::unique_ptr<WebServiceWorkerGetRegistrationCallbacks> callbacks)
        override {
      owner_->get_registration_call_count_++;
      owner_->get_registration_url_ = document_url;
      get_registration_callbacks_to_delete_.push_back(std::move(callbacks));
    }

    bool ValidateScopeAndScriptURL(const WebURL& scope,
                                   const WebURL& script_url,
                                   WebString* error_message) override {
      return true;
    }

   private:
    const raw_ref<StubWebServiceWorkerProvider> owner_;
    Vector<std::unique_ptr<WebServiceWorkerRegistrationCallbacks>>
        registration_callbacks_to_delete_;
    Vector<std::unique_ptr<WebServiceWorkerGetRegistrationCallbacks>>
        get_registration_callbacks_to_delete_;
  };

 private:
  size_t register_call_count_;
  WebURL register_scope_;
  WebURL register_script_url_;
  size_t get_registration_call_count_;
  WebURL get_registration_url_;
  mojom::blink::ScriptType script_type_;
  mojom::ServiceWorkerUpdateViaCache update_via_cache_;
};

TEST_F(ServiceWorkerContainerTest,
       RegisterUnregister_NonHttpsSecureOriginDelegatesToProvider) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  // register
  {
    ScriptState::Scope script_scope(GetScriptState());
    RegistrationOptions* options = RegistrationOptions::Create();
    options->setScope("y/");
    container->registerServiceWorkerWithoutTrustedTypes(
        GetScriptState(), "/x/y/worker.js", options);

    EXPECT_EQ(1ul, stub_provider.RegisterCallCount());
    EXPECT_EQ(WebURL(KURL("http://localhost/x/y/")),
              stub_provider.RegisterScope());
    EXPECT_EQ(WebURL(KURL("http://localhost/x/y/worker.js")),
              stub_provider.RegisterScriptURL());
    EXPECT_EQ(mojom::blink::ScriptType::kClassic, stub_provider.ScriptType());
    EXPECT_EQ(mojom::ServiceWorkerUpdateViaCache::kImports,
              stub_provider.UpdateViaCache());
  }
}

TEST_F(ServiceWorkerContainerTest,
       GetRegistration_OmittedDocumentURLDefaultsToPageURL) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  {
    ScriptState::Scope script_scope(GetScriptState());
    container->getRegistration(GetScriptState(), "");
    EXPECT_EQ(1ul, stub_provider.GetRegistrationCallCount());
    EXPECT_EQ(WebURL(KURL("http://localhost/x/index.html")),
              stub_provider.GetRegistrationURL());
    EXPECT_EQ(mojom::blink::ScriptType::kClassic, stub_provider.ScriptType());
    EXPECT_EQ(mojom::ServiceWorkerUpdateViaCache::kImports,
              stub_provider.UpdateViaCache());
  }
}

TEST_F(ServiceWorkerContainerTest,
       RegisterUnregister_UpdateViaCacheOptionDelegatesToProvider) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  // register
  {
    ScriptState::Scope script_scope(GetScriptState());
    RegistrationOptions* options = RegistrationOptions::Create();
    options->setUpdateViaCache(V8ServiceWorkerUpdateViaCache::Enum::kNone);
    container->registerServiceWorkerWithoutTrustedTypes(
        GetScriptState(), "/x/y/worker.js", options);

    EXPECT_EQ(1ul, stub_provider.RegisterCallCount());
    EXPECT_EQ(WebURL(KURL(KURL(), "http://localhost/x/y/")),
              stub_provider.RegisterScope());
    EXPECT_EQ(WebURL(KURL(KURL(), "http://localhost/x/y/worker.js")),
              stub_provider.RegisterScriptURL());
    EXPECT_EQ(mojom::blink::ScriptType::kClassic, stub_provider.ScriptType());
    EXPECT_EQ(mojom::ServiceWorkerUpdateViaCache::kNone,
              stub_provider.UpdateViaCache());
  }
}

TEST_F(ServiceWorkerContainerTest, Register_TypeOptionDelegatesToProvider) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  // register
  {
    ScriptState::Scope script_scope(GetScriptState());
    RegistrationOptions* options = RegistrationOptions::Create();
    options->setType(V8WorkerType::Enum::kModule);
    container->registerServiceWorkerWithoutTrustedTypes(
        GetScriptState(), "/x/y/worker.js", options);

    EXPECT_EQ(1ul, stub_provider.RegisterCallCount());
    EXPECT_EQ(WebURL(KURL(KURL(), "http://localhost/x/y/")),
              stub_provider.RegisterScope());
    EXPECT_EQ(WebURL(KURL(KURL(), "http://localhost/x/y/worker.js")),
              stub_provider.RegisterScriptURL());
    EXPECT_EQ(mojom::blink::ScriptType::kModule, stub_provider.ScriptType());
    EXPECT_EQ(mojom::ServiceWorkerUpdateViaCache::kImports,
              stub_provider.UpdateViaCache());
  }
}

WebServiceWorkerObjectInfo MakeServiceWorkerObjectInfo() {
  return {1,
          mojom::blink::ServiceWorkerState::kActivated,
          WebURL(KURL(KURL(), "http://localhost/x/y/worker.js")),
          {},
          {}};
}

TransferableMessage MakeTransferableMessage() {
  TransferableMessage message;
  message.owned_encoded_message = {0xff, 0x09, '0'};
  message.encoded_message = message.owned_encoded_message;
  message.sender_agent_cluster_id = base::UnguessableToken::Create();
  return message;
}

TEST_F(ServiceWorkerContainerTest, ReceiveMessage) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(),
                            MakeTransferableMessage());
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  EXPECT_EQ(event->type(), event_type_names::kMessage);
}

TEST_F(ServiceWorkerContainerTest, ReceiveMessageLockedToAgentCluster) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *GetFrame().DomWindow(), stub_provider.Provider());

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  auto message = MakeTransferableMessage();
  message.locked_to_sender_agent_cluster = true;
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(), std::move(message));
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  EXPECT_EQ(event->type(), event_type_names::kMessageerror);
}

TEST_F(ServiceWorkerContainerTest, ReceiveMessageWhichCannotDeserialize) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  LocalDOMWindow* window = GetFrame().DomWindow();
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *window, stub_provider.Provider());

  SerializedScriptValue::ScopedOverrideCanDeserializeInForTesting
      override_can_deserialize_in(base::BindLambdaForTesting(
          [&](const SerializedScriptValue& value,
              ExecutionContext* execution_context, bool can_deserialize) {
            EXPECT_EQ(execution_context, window);
            EXPECT_TRUE(can_deserialize);
            return false;
          }));

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(),
                            MakeTransferableMessage());
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  EXPECT_EQ(event->type(), event_type_names::kMessageerror);
}

TEST_F(ServiceWorkerContainerTest,
       ReceiveMessageWithDelegatedCapabilityActivatesToken) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  LocalDOMWindow* window = GetFrame().DomWindow();
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *window, stub_provider.Provider());
  ASSERT_FALSE(window->IsPaymentRequestTokenActive());

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  auto message = MakeTransferableMessage();
  message.delegated_capability =
      mojom::blink::DelegatedCapability::kPaymentRequest;
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(), std::move(message));
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  ASSERT_EQ(event->type(), event_type_names::kMessage);
  EXPECT_TRUE(event->isTrusted());
  EXPECT_EQ(To<MessageEvent>(event)->delegatedCapability(),
            mojom::blink::DelegatedCapability::kPaymentRequest);
  EXPECT_TRUE(window->IsPaymentRequestTokenActive());
}

// A page that once legitimately received a delegated message must not be able
// to re-arm the capability token by re-dispatching that (now untrusted) event
// via navigator.serviceWorker.dispatchEvent().
TEST_F(ServiceWorkerContainerTest,
       RedispatchedUntrustedMessageDoesNotActivateToken) {
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  LocalDOMWindow* window = GetFrame().DomWindow();
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *window, stub_provider.Provider());

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  auto message = MakeTransferableMessage();
  message.delegated_capability =
      mojom::blink::DelegatedCapability::kPaymentRequest;
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(), std::move(message));
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  ASSERT_EQ(event->type(), event_type_names::kMessage);
  ASSERT_TRUE(window->IsPaymentRequestTokenActive());

  // Consume the legitimately granted token.
  EXPECT_TRUE(window->ConsumePaymentRequestToken());
  ASSERT_FALSE(window->IsPaymentRequestTokenActive());

  // Re-dispatch the same event the way script would via `dispatchEvent()`.
  // The event still carries the delegated capability, but is now untrusted.
  DummyExceptionStateForTesting exception_state;
  container->dispatchEventForBindings(event, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_FALSE(event->isTrusted());
  EXPECT_EQ(To<MessageEvent>(event)->delegatedCapability(),
            mojom::blink::DelegatedCapability::kPaymentRequest);
  EXPECT_FALSE(window->IsPaymentRequestTokenActive());
}

TEST_F(ServiceWorkerContainerTest,
       ReceiveMessageWithPopupDelegationRecordsUseCounter) {
  ScopedCapabilityDelegationPopupForTest enable_popup_delegation(true);
  SetPageURL("http://localhost/x/index.html");

  StubWebServiceWorkerProvider stub_provider;
  LocalDOMWindow* window = GetFrame().DomWindow();
  ServiceWorkerContainer* container = ServiceWorkerContainer::CreateForTesting(
      *window, stub_provider.Provider());
  ASSERT_FALSE(window->document()->IsUseCounted(
      WebFeature::kCapabilityDelegationOfPopup));

  base::RunLoop run_loop;
  auto* wait = MakeGarbageCollected<WaitForEvent>();
  wait->AddEventListener(container, event_type_names::kMessage);
  wait->AddEventListener(container, event_type_names::kMessageerror);
  wait->AddCompletionClosure(run_loop.QuitClosure());
  auto message = MakeTransferableMessage();
  message.delegated_capability = mojom::blink::DelegatedCapability::kPopup;
  container->ReceiveMessage(MakeServiceWorkerObjectInfo(), std::move(message));
  run_loop.Run();

  auto* event = wait->GetLastEvent();
  ASSERT_EQ(event->type(), event_type_names::kMessage);
  EXPECT_TRUE(event->isTrusted());
  EXPECT_EQ(To<MessageEvent>(event)->delegatedCapability(),
            mojom::blink::DelegatedCapability::kPopup);
  EXPECT_TRUE(window->document()->IsUseCounted(
      WebFeature::kCapabilityDelegationOfPopup));
}

}  // namespace
}  // namespace blink
