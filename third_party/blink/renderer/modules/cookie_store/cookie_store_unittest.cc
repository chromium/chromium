// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/cookie_store/cookie_store.h"

#include <cstdlib>

#include "base/memory/scoped_refptr.h"
#include "base/task/task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/canonical_cookie_test_helpers.h"
#include "net/cookies/cookie_monster.h"
#include "services/network/cookie_settings.h"
#include "services/network/restricted_cookie_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/platform/cross_variant_mojo_util.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_cookie_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_cookie_list_item.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_cookie_store_delete_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "url/origin.h"

namespace blink {

namespace {

using testing::AllOf;
using testing::ElementsAre;
using testing::IsEmpty;
using testing::Property;

constexpr char kDefaultUrl[] = "https://example.com/";
constexpr char kDataUrl[] = "data:text/html,";

class CookieStoreTest : public testing::Test {
 protected:
  CookieStoreTest() : CookieStoreTest(url::Origin::Create(GURL(kDefaultUrl))) {}

  void TearDown() override {
    EXPECT_EQ(std::string(), bad_message_);
  }

  CookieStore* CreateCookieStore(const V8TestingScope& scope) {
    return MakeGarbageCollected<CookieStore>(
        scope.GetExecutionContext(), CreateRemoteAndInstallReceiver(scope));
  }

  void SetCookie(const std::string& cookie_line) {
    GURL url(kDefaultUrl);
    base::test::TestFuture<net::CookieAccessResult> future;
    std::unique_ptr<net::CanonicalCookie> cookie =
        net::CanonicalCookie::CreateForTesting(
            url, cookie_line, base::Time::Now(), net::CookieSourceType::kOther);
    cookie_monster_.SetCanonicalCookieAsync(
        std::move(cookie), url, net::CookieOptions::MakeAllInclusive(),
        future.GetCallback(), /*cookie_access_result=*/std::nullopt);
    net::CookieAccessResult result = future.Take();
    EXPECT_TRUE(result.status.IsInclude());
  }

  net::CookieList GetAllCookies() {
    base::test::TestFuture<const net::CookieList&> future;
    cookie_monster_.GetAllCookiesAsync(future.GetCallback());
    return future.Take();
  }

 protected:
  explicit CookieStoreTest(url::Origin origin)
      : origin_(std::move(origin)),
        isolation_info_(net::IsolationInfo::CreateForInternalRequest(origin_)),
        cookie_monster_(/*store=*/nullptr, /*net_log=*/nullptr),
        backend_(std::make_unique<network::RestrictedCookieManager>(
            network::mojom::RestrictedCookieManagerRole::SCRIPT,
            &cookie_monster_,
            cookie_settings_,
            origin_,
            isolation_info_,
            /*cookies_setting_overrides=*/net::CookieSettingOverrides(),
            /*devtools_cookies_setting_overrides=*/
            net::CookieSettingOverrides(),
            /*prefer_bound_cookie_context=*/false,
            /*is_storage_access_potentially_allowed=*/true,
            /*cookie_observer=*/mojo::NullRemote())) {}

  HeapMojoRemote<network::mojom::blink::RestrictedCookieManager>
  CreateRemoteAndInstallReceiver(const V8TestingScope& scope) {
    HeapMojoRemote<network::mojom::blink::RestrictedCookieManager> remote(
        scope.GetExecutionContext());
    scoped_refptr<base::SequencedTaskRunner> task_runner =
        task_environment_.GetMainThreadTaskRunner();
    mojo::PendingReceiver<network::mojom::blink::RestrictedCookieManager>
        receiver = remote.BindNewPipeAndPassReceiver(task_runner);
    backend_->InstallReceiver(
        blink::ToCrossVariantMojoType(std::move(receiver)), base::DoNothing());
    EXPECT_TRUE(base::test::RunUntil([&]() { return remote.is_bound(); }));
    return remote;
  }

  void OnBadMessage(const std::string& bad_message) {
    EXPECT_TRUE(bad_message_.empty()) << bad_message;
    bad_message_ = bad_message;
  }

  test::TaskEnvironment task_environment_;
  url::Origin origin_;
  net::IsolationInfo isolation_info_;
  net::CookieMonster cookie_monster_;
  network::CookieSettings cookie_settings_;
  std::unique_ptr<network::RestrictedCookieManager> backend_;
  std::string bad_message_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindRepeating(&CookieStoreTest::OnBadMessage,
                          base::Unretained(this))};
};

class CookieEventListener : public NativeEventListener {
 public:
  void Invoke(ExecutionContext*, Event* event) override { NOTREACHED(); }
};

TEST_F(CookieStoreTest, GetByName) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  // CookieStore.get should return a Promise that resolves null when there are
  // no cookies.
  ScriptPromise<IDLNullable<CookieListItem>> promise =
      cookie_store->get(script_state, "cookie-name", exception_state);
  ScriptPromiseTester tester_expecting_no_cookies(script_state, promise);
  tester_expecting_no_cookies.WaitUntilSettled();  // Runs a nested event loop.
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(tester_expecting_no_cookies.IsFulfilled());
  EXPECT_TRUE(tester_expecting_no_cookies.Value().IsNull());

  // CookieStore.get should return a Promise that resolves this cookie.
  SetCookie("cookie-name=cookie-value");
  promise = cookie_store->get(script_state, "cookie-name", exception_state);
  ScriptPromiseTester tester_expecting_cookie(script_state, promise);
  tester_expecting_cookie.WaitUntilSettled();  // Runs a nested event loop.
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(tester_expecting_cookie.IsFulfilled());
  EXPECT_TRUE(tester_expecting_cookie.Value().IsObject());
  CookieListItem* got = CookieListItem::Create(
      v8_testing_scope.GetIsolate(), tester_expecting_cookie.Value().V8Value(),
      exception_state);
  ASSERT_TRUE(got);  // CookieListItem::Create is auto-generated.
  EXPECT_EQ("cookie-name", got->name());
  EXPECT_EQ("cookie-value", got->value());
}

TEST_F(CookieStoreTest, SetByName) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  ScriptPromise<IDLUndefined> promise = cookie_store->set(
      script_state, "cookie-name", "cookie-value", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(GetAllCookies(), ElementsAre(net::MatchesCookieNameValue(
                                   "cookie-name", "cookie-value")));
}

TEST_F(CookieStoreTest, GetByNameWithWhitespace) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  SetCookie("cookie-name=cookie-value");
  ScriptPromise<IDLNullable<CookieListItem>> promise =
      cookie_store->get(script_state, " \tcookie-name\t ", exception_state);
  ScriptPromiseTester tester_expecting_cookie(script_state, promise);
  tester_expecting_cookie.WaitUntilSettled();  // Runs a nested event loop.
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(tester_expecting_cookie.IsFulfilled());
  EXPECT_TRUE(tester_expecting_cookie.Value().IsObject());
  CookieListItem* got = CookieListItem::Create(
      v8_testing_scope.GetIsolate(), tester_expecting_cookie.Value().V8Value(),
      exception_state);
  ASSERT_TRUE(got);  // CookieListItem::Create is auto-generated.
  EXPECT_EQ("cookie-name", got->name());
  EXPECT_EQ("cookie-value", got->value());
}

TEST_F(CookieStoreTest, SetByNameWithWhitespace) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  ScriptPromise<IDLUndefined> promise = cookie_store->set(
      script_state, " \tcookie-name\t ", " \tcookie-value\t ", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(GetAllCookies(), ElementsAre(net::MatchesCookieNameValue(
                                   "cookie-name", "cookie-value")));
}

TEST_F(CookieStoreTest, SetWithComprehensiveWhitespace) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  struct TestCase {
    const char* input_name;
    const char* input_value;
    const char* expected_name;
    const char* expected_value;
  } tests[] = {
      {"a b", "x y", "a b", "x y"},   {"a ", "x", "a", "x"},
      {"a\t", "x", "a", "x"},         {"  a", "x", "a", "x"},
      {" \t a", "x", "a", "x"},       {" \t a  \t\t", "x", "a", "x"},
      {"a", "x ", "a", "x"},          {"a", "x\t", "a", "x"},
      {"a", " x", "a", "x"},          {"a", " \t x", "a", "x"},
      {"a", " \t x  \t\t", "a", "x"},
  };

  for (const auto& t : tests) {
    EXPECT_THAT(GetAllCookies(), IsEmpty());

    ScriptPromise<IDLUndefined> promise = cookie_store->set(
        script_state, t.input_name, t.input_value, exception_state);
    ScriptPromiseTester promise_tester(script_state, promise);
    promise_tester.WaitUntilSettled();
    EXPECT_FALSE(exception_state.HadException());
    EXPECT_TRUE(promise_tester.IsFulfilled());

    EXPECT_THAT(GetAllCookies(), ElementsAre(net::MatchesCookieNameValue(
                                     t.expected_name, t.expected_value)));

    // Clean up for next test case.
    ScriptPromise<IDLUndefined> delete_promise =
        cookie_store->Delete(script_state, t.expected_name, exception_state);
    ScriptPromiseTester delete_tester(script_state, delete_promise);
    delete_tester.WaitUntilSettled();
    EXPECT_FALSE(exception_state.HadException());
    EXPECT_THAT(GetAllCookies(), IsEmpty());
  }
}

TEST_F(CookieStoreTest, DeleteByNameWithWhitespace) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  SetCookie("cookie-name=cookie-value");
  EXPECT_THAT(GetAllCookies(), ElementsAre(net::MatchesCookieNameValue(
                                   "cookie-name", "cookie-value")));

  ScriptPromise<IDLUndefined> promise =
      cookie_store->Delete(script_state, " \tcookie-name\t ", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, SetByName_DisallowEqualsInName) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  ScriptPromise<IDLUndefined> promise = cookie_store->set(
      script_state, "cookie=name", "cookie-value", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Cookie name cannot contain '='", exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());

  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, SetWithMixedCaseDomain) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setDomain("ExAmPlE.CoM");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Domain", &net::CanonicalCookie::Domain, ".example.com"))));
}

TEST_F(CookieStoreTest, SetWithPublicSuffixDomain) {
  V8TestingScope v8_testing_scope((KURL("https://foo.example.test/page.html")));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setDomain("test");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Cookie domain must domain-match current host",
            exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, SetWithHttpPrefix) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("__HtTp-name");
  set_options->setValue("cookie-value");
  set_options->setDomain("ExAmPlE.CoM");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(
      "Cookies with \"__Http-\" prefix cannot be set using the CookieStore "
      "API.",
      exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, SetWithHostHttpPrefix) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("__HoSt-HtTp-name");
  set_options->setValue("cookie-value");
  set_options->setDomain("ExAmPlE.CoM");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(
      "Cookies with \"__Host-Http-\" prefix cannot be set using the "
      "CookieStore "
      "API.",
      exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, SetWithHostPrefixAndDomain) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("__HosT-name");
  set_options->setValue("cookie-value");
  set_options->setDomain("ExAmPlE.CoM");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Cookies with \"__Host-\" prefix cannot have a domain",
            exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, EmptyPathUseCounter_EmptyPath) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);
  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setPath("");
  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  EXPECT_TRUE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreEmptyPath));
}

TEST_F(CookieStoreTest, EmptyPathUseCounter_NoPath) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);
  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  EXPECT_FALSE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreEmptyPath));
}

TEST_F(CookieStoreTest, EmptyPathUseCounter_NonEmptyPath) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);
  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setPath("/cookie-path");
  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  EXPECT_FALSE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreEmptyPath));
}

TEST_F(CookieStoreTest, SetWithPathWithoutTrailingSlash) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setPath("/dashboard");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Path", &net::CanonicalCookie::Path, "/dashboard"))));
}

TEST_F(CookieStoreTest, SetWithPathWithoutTrailingSlash_FeatureDisabled) {
  ScopedCookieStoreAPINoTrailingSlashInPathForTest feature_disabled(false);
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setPath("/dashboard");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Path", &net::CanonicalCookie::Path, "/dashboard/"))));
}

TEST_F(CookieStoreTest, DeleteWithPathWithoutTrailingSlash) {
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  SetCookie("cookie-name=cookie-value; Path=/dashboard");
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Path", &net::CanonicalCookie::Path, "/dashboard"))));

  CookieStoreDeleteOptions* delete_options = CookieStoreDeleteOptions::Create();
  delete_options->setName("cookie-name");
  delete_options->setPath("/dashboard");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->Delete(script_state, delete_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
}

TEST_F(CookieStoreTest, DeleteWithPathWithoutTrailingSlash_FeatureDisabled) {
  ScopedCookieStoreAPINoTrailingSlashInPathForTest feature_disabled(false);
  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  ExceptionState exception_state(v8_testing_scope.GetIsolate());

  SetCookie("cookie-name=cookie-value; Path=/dashboard");
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Path", &net::CanonicalCookie::Path, "/dashboard"))));

  CookieStoreDeleteOptions* delete_options = CookieStoreDeleteOptions::Create();
  delete_options->setName("cookie-name");
  delete_options->setPath("/dashboard");

  ScriptPromise<IDLUndefined> promise =
      cookie_store->Delete(script_state, delete_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(
      GetAllCookies(),
      ElementsAre(AllOf(
          net::MatchesCookieNameValue("cookie-name", "cookie-value"),
          Property("Path", &net::CanonicalCookie::Path, "/dashboard"))));
}

TEST_F(CookieStoreTest, MaxAgeFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kCookieStoreAPIMaxAge);

  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setMaxAge(300);

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  const std::vector<net::CanonicalCookie> cookie_list = GetAllCookies();
  EXPECT_EQ(1, cookie_list.size());
  const net::CanonicalCookie cookie = cookie_list.front();
  EXPECT_EQ("cookie-name", cookie.Name());
  EXPECT_EQ("cookie-value", cookie.Value());
  EXPECT_FALSE(cookie.IsPersistent());
  EXPECT_FALSE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreMaxAge));
}

TEST_F(CookieStoreTest, MaxAgeSupported) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kCookieStoreAPIMaxAge);

  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setMaxAge(300);

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());

  const std::vector<net::CanonicalCookie> cookie_list = GetAllCookies();
  EXPECT_EQ(1, cookie_list.size());
  const net::CanonicalCookie cookie = cookie_list.front();
  EXPECT_EQ("cookie-name", cookie.Name());
  EXPECT_EQ("cookie-value", cookie.Value());
  EXPECT_TRUE(cookie.IsPersistent());
  EXPECT_LT((cookie.ExpiryDate() - cookie.CreationDate() - base::Seconds(300))
                .magnitude(),
            base::Seconds(1));
  EXPECT_TRUE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreMaxAge));
}

TEST_F(CookieStoreTest, MaxAgeNegativeValue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kCookieStoreAPIMaxAge);

  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setMaxAge(-100);

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  // Cookie is immediately expired but promise resolves.
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
  EXPECT_TRUE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreMaxAge));
}

TEST_F(CookieStoreTest, MaxAgeZero) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kCookieStoreAPIMaxAge);

  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setMaxAge(0);

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  // Cookie is immediately expired but promise resolves.
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(promise_tester.IsFulfilled());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
  EXPECT_TRUE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreMaxAge));
}

TEST_F(CookieStoreTest, MaxAgeAndExpiry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kCookieStoreAPIMaxAge);

  V8TestingScope v8_testing_scope((KURL(kDefaultUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  EXPECT_THAT(GetAllCookies(), IsEmpty());

  CookieInit* set_options = CookieInit::Create();
  set_options->setName("cookie-name");
  set_options->setValue("cookie-value");
  set_options->setMaxAge(100);
  set_options->setExpires(
      base::Time().Now().ToDeltaSinceWindowsEpoch().InMilliseconds() + 60000);

  ScriptPromise<IDLUndefined> promise =
      cookie_store->set(script_state, set_options, exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  // Cookie is immediately expired but promise resolves.
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_FALSE(promise_tester.IsFulfilled());
  EXPECT_EQ("Cookie expires and maxAge cannot both be specified",
            exception_state.Message());
  EXPECT_THAT(GetAllCookies(), IsEmpty());
  EXPECT_TRUE(v8_testing_scope.GetDocument().IsUseCounted(
      WebFeature::kCookieStoreMaxAge));
}

class CookieStoreOpaqueOriginTest : public CookieStoreTest {
 public:
  CookieStoreOpaqueOriginTest()
      : CookieStoreTest(url::Origin::Create(GURL(kDataUrl))) {}
};

// Contexts that don't permit cookies (e.g. data: URLs) throw an exception on
// trying to set a cookie.
TEST_F(CookieStoreOpaqueOriginTest, Set) {
  V8TestingScope v8_testing_scope((KURL(kDataUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  ScriptPromise<IDLUndefined> promise = cookie_store->set(
      script_state, "cookie-name", "cookie-value", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Access to the CookieStore API is denied in this context.",
            exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
}

// Contexts that don't permit cookies (e.g. data: URLs) throw an exception on
// trying to get cookies.
TEST_F(CookieStoreOpaqueOriginTest, Get) {
  V8TestingScope v8_testing_scope((KURL(kDataUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  ScriptState* script_state = v8_testing_scope.GetScriptState();
  ASSERT_TRUE(script_state);
  DummyExceptionStateForTesting exception_state;

  ScriptPromise<IDLNullable<CookieListItem>> promise =
      cookie_store->get(script_state, "cookie-name", exception_state);
  ScriptPromiseTester promise_tester(script_state, promise, &exception_state);
  promise_tester.WaitUntilSettled();
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ("Access to the CookieStore API is denied in this context.",
            exception_state.Message());
  EXPECT_TRUE(promise_tester.IsRejected());
}

// Setting a listener in a context that doesn't permit cookies is quietly
// ignored (rather than crashing, see https://crbug.com/479228133)
TEST_F(CookieStoreOpaqueOriginTest, SetListener) {
  V8TestingScope v8_testing_scope((KURL(kDataUrl)));
  CookieStore* cookie_store = CreateCookieStore(v8_testing_scope);

  cookie_store->setOnchange(MakeGarbageCollected<CookieEventListener>());
  task_environment_.RunUntilIdle();
}

}  // namespace
}  // namespace blink
