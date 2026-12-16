// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fetch/fetch_manager.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "components/ukm/test_ukm_recorder.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/integrity_metadata.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/integrity_algorithm.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/mojom/loader/fetch_later.mojom.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/url_conversion.h"
#include "third_party/blink/public/platform/web_url_error.h"
#include "third_party/blink/public/platform/web_url_request.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/to_v8_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_request_duplex.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_request_init.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_request_redirect.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_response.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/fetch/fetch_later_result.h"
#include "third_party/blink/renderer/core/fetch/fetch_later_test_util.h"
#include "third_party/blink/renderer/core/fetch/fetch_request_data.h"
#include "third_party/blink/renderer/core/fetch/request.h"
#include "third_party/blink/renderer/core/fetch/response.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_parameters.h"
#include "third_party/blink/renderer/platform/loader/fetch/loader_freeze_mode.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_load_priority.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_receiver.h"
#include "third_party/blink/renderer/platform/scheduler/public/page_scheduler.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_loader_mock_factory.h"
#include "third_party/blink/renderer/platform/testing/url_loader_test_delegate.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

using ::testing::_;
using ::testing::Eq;
using ::testing::IsNull;
using ::testing::Not;

MATCHER_P2(HasException,
           error_name,
           expected_message,
           base::StrCat({"has ", negation ? "no " : "", error_name, "('",
                         expected_message, "')"})) {
  const DummyExceptionStateForTesting& exception_state = arg;
  if (!exception_state.HadException()) {
    *result_listener << "no exception";
    return false;
  }

  bool type_matches = false;
  const std::string_view err(error_name);
  if (err == "RangeError") {
    type_matches =
        exception_state.CodeAs<ESErrorType>() == ESErrorType::kRangeError;
  } else if (err == "AbortError") {
    type_matches = exception_state.CodeAs<DOMExceptionCode>() ==
                   DOMExceptionCode::kAbortError;
  } else if (err == "TypeError") {
    type_matches =
        exception_state.CodeAs<ESErrorType>() == ESErrorType::kTypeError;
  } else if (err == "SecurityError") {
    type_matches = exception_state.CodeAs<DOMExceptionCode>() ==
                   DOMExceptionCode::kSecurityError;
  } else {
    *result_listener << "unsupported error name in matcher: " << error_name;
    return false;
  }

  if (!type_matches) {
    *result_listener << "exception is not " << error_name;
    return false;
  }

  if (exception_state.Message() != expected_message) {
    *result_listener << "unexpected message from " << error_name << ": "
                     << exception_state.Message();
    return false;
  }
  return true;
}

}  // namespace

class FetchLaterTestBase : public testing::Test {
 public:
  FetchLaterTestBase()
      : task_runner_(base::MakeRefCounted<base::TestMockTimeTaskRunner>()) {
    feature_list_.InitAndEnableFeature(blink::features::kFetchLaterAPI);
  }

  // FetchLater only supports secure context.
  static const String GetSourcePageURL() {
    return AtomicString("https://example.com");
  }

 protected:
  void SetUp() override {
    frame_client_ = MakeGarbageCollected<FakeLocalFrameClient>();
    frame_client_->GetLoaderFactoryBundle()->SetFetchLaterLoaderFactory(
        factory_.BindNewEndpointAndPassDedicatedRemote());
  }
  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

  Request* CreateFetchLaterRequest(V8TestingScope& scope,
                                   const String& url,
                                   AbortSignal* signal) const {
    auto* request_init = RequestInit::Create();
    request_init->setMethod("GET");
    request_init->setSignal(signal);
    auto* request = Request::Create(scope.GetScriptState(), url, request_init,
                                    scope.GetExceptionState());

    return request;
  }

  Request* CreateRequestWithStreamBody(V8TestingScope& scope,
                                       const String& url) const {
    auto* stream = ReadableStream::Create(scope.GetScriptState(),
                                          scope.GetExceptionState());
    auto* request_init = RequestInit::Create();
    request_init->setMethod("POST");
    request_init->setBody(ScriptValue(
        scope.GetIsolate(),
        ToV8Traits<ReadableStream>::ToV8(scope.GetScriptState(), stream)));
    request_init->setDuplex(V8RequestDuplex::Enum::kHalf);
    return Request::Create(scope.GetScriptState(), url, request_init,
                           scope.GetExceptionState());
  }

  scoped_refptr<base::TestMockTimeTaskRunner> TaskRunner() {
    return task_runner_;
  }

  FakeLocalFrameClient* FrameClient() { return frame_client_; }

  MockFetchLaterLoaderFactory& Factory() { return factory_; }

  const base::HistogramTester& Histogram() const { return histogram_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  test::TaskEnvironment task_environment;
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner_;
  Persistent<FakeLocalFrameClient> frame_client_;
  MockFetchLaterLoaderFactory factory_;
  base::HistogramTester histogram_;
};

class FetchLaterTest : public FetchLaterTestBase {};

// A FetchLater request where its URL has same-origin as its execution context.
TEST_F(FetchLaterTest, CreateSameOriginFetchLaterRequest) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());

  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), std::nullopt, exception_state);
  Factory().FlushForTesting();

  EXPECT_EQ(Factory().NumberOfCreateLoaderCalls(), 1);

  const network::ResourceRequest& resource_request =
      Factory().GetCreateLoaderResourceRequest();
  EXPECT_EQ(resource_request.url,
            GURL(KURL(StrCat({GetSourcePageURL(), target_url}))));
  EXPECT_EQ(resource_request.request_initiator,
            SecurityOrigin::Create(KURL(GetSourcePageURL()))->ToUrlOrigin());
  EXPECT_EQ(resource_request.referrer, WebStringToGURL(GetSourcePageURL()));
  EXPECT_EQ(resource_request.referrer_policy,
            network::ReferrerPolicyForUrlRequest(
                network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
  EXPECT_EQ(resource_request.priority, WebURLRequest::ConvertToNetPriority(
                                           WebURLRequest::Priority::kHigh));
  EXPECT_EQ(resource_request.priority_incremental,
            net::kDefaultPriorityIncremental);
  EXPECT_EQ(resource_request.cors_preflight_policy,
            network::mojom::CorsPreflightPolicy::kConsiderPreflight);
  EXPECT_EQ(resource_request.mode, network::mojom::RequestMode::kCors);
  EXPECT_EQ(resource_request.destination,
            network::mojom::RequestDestination::kEmpty);
  EXPECT_EQ(resource_request.credentials_mode,
            network::mojom::CredentialsMode::kSameOrigin);
  EXPECT_EQ(resource_request.redirect_mode,
            network::mojom::RedirectMode::kFollow);
  EXPECT_EQ(resource_request.fetch_integrity, "");
  EXPECT_FALSE(resource_request.web_bundle_token_params.has_value());
  EXPECT_EQ(resource_request.is_fetch_like_api, true);
  EXPECT_EQ(resource_request.is_fetch_later_api, true);
  EXPECT_EQ(resource_request.keepalive, true);
  EXPECT_EQ(resource_request.fetch_window_id, std::nullopt);
  EXPECT_EQ(resource_request.is_favicon, false);

  EXPECT_THAT(result, Not(IsNull()));
  EXPECT_FALSE(result->activated());
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 1u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 1);
}

TEST_F(FetchLaterTest, NegativeActivateAfterThrowRangeError) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());

  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after=*/std::make_optional(-1),
      exception_state);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(exception_state,
              HasException("RangeError",
                           "fetchLater's activateAfter cannot be negative."));
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 0);
}

// Test to cover when a FetchLaterManager::FetchLater() call is provided with an
// AbortSignal that has been aborted.
TEST_F(FetchLaterTest, AbortBeforeFetchLater) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());
  // Simulates FetchLater aborted by abort signal first.
  controller->abort(scope.GetScriptState());
  // Sets up a FetchLater request.
  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after_ms=*/std::nullopt, exception_state);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(
      exception_state,
      HasException("AbortError", "The user aborted a fetchLater request."));
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 0);
}

// Test to cover when a FetchLaterManager::FetchLater() is aborted after being
// called.
TEST_F(FetchLaterTest, AbortAfterFetchLater) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());

  // Sets up a FetchLater request.
  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after_ms=*/std::nullopt, exception_state);
  EXPECT_THAT(result, Not(IsNull()));

  // Simulates FetchLater aborted by abort signal.
  controller->abort(scope.GetScriptState());

  // Even aborted, the FetchLaterResult held by user should still exist.
  EXPECT_THAT(result, Not(IsNull()));
  EXPECT_FALSE(result->activated());
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 1);
  Histogram().ExpectUniqueSample("FetchLater.Renderer.Metrics",
                                 0 /*kAbortedByUser*/, 1);
}

// Test to cover a FetchLaterManager::FetchLater() with custom activateAfter.
TEST_F(FetchLaterTest, ActivateAfter) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  DOMHighResTimeStamp activate_after_ms = 3000;
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());
  // Sets up a FetchLater request.
  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), std::make_optional(activate_after_ms),
      exception_state);
  EXPECT_THAT(result, Not(IsNull()));
  fetch_later_manager->RecreateTimerForTesting(
      TaskRunner(), TaskRunner()->GetMockTickClock());

  // Triggers timer's callback by fast forwarding.
  TaskRunner()->FastForwardBy(base::Milliseconds(activate_after_ms * 2));

  EXPECT_FALSE(exception_state.HadException());
  // The FetchLaterResult held by user should still exist.
  EXPECT_THAT(result, Not(IsNull()));
  // The loader should have been activated and removed.
  EXPECT_TRUE(result->activated());
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 1);
  Histogram().ExpectUniqueSample("FetchLater.Renderer.Metrics",
                                 2 /*kActivatedByTimeout*/, 1);
}

// Test to cover when a FetchLaterManager::FetchLater()'s execution context is
// destroyed.
TEST_F(FetchLaterTest, ContextDestroyed) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());
  // Sets up a FetchLater request.
  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(),
      /*activate_after_ms=*/std::nullopt, exception_state);

  // Simulates destroying execution context.
  fetch_later_manager->ContextDestroyed();

  // The FetchLaterResult held by user should still exist.
  EXPECT_THAT(result, Not(IsNull()));
  // The loader should have been activated and removed.
  EXPECT_TRUE(result->activated());
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 1);
  Histogram().ExpectUniqueSample("FetchLater.Renderer.Metrics",
                                 1 /*kContextDestroyed*/, 1);
}

// Test to cover when a FetchLaterManager::DeferredLoader triggers its Process()
// method when its context enters BackForwardCache with BackgroundSync
// permission off.
TEST_F(FetchLaterTest, ForcedSendingWithBackgroundSyncOff) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto target_url = AtomicString("/");
  url_test_helpers::RegisterMockedURLLoad(
      KURL(StrCat({GetSourcePageURL(), target_url})),
      test::CoreTestDataPath("foo.html"), "text/html");
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* request =
      CreateFetchLaterRequest(scope, target_url, controller->signal());
  // Sets up a FetchLater request.
  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after=*/std::nullopt, exception_state);
  EXPECT_THAT(result, Not(IsNull()));

  // Simluates the context enters BackForwardCache.
  // The default BackgroundSync is DENIED, so the following call should trigger
  // immediate sending.
  fetch_later_manager->ContextEnteredBackForwardCache();

  // The FetchLaterResult held by user should still exist.
  EXPECT_THAT(result, Not(IsNull()));
  // The FetchLater sending is triggered, so its state should be updated.
  EXPECT_TRUE(result->activated());
  EXPECT_FALSE(exception_state.HadException());
  Histogram().ExpectTotalCount("FetchLater.Renderer.Total", 1);
  Histogram().ExpectUniqueSample("FetchLater.Renderer.Metrics",
                                 3 /*kActivatedOnEnteredBackForwardCache*/, 1);
}

// A request whose body is a ReadableStream has an unknown body length, so
// fetchLater() must reject it.
TEST_F(FetchLaterTest, StreamBodyThrowsTypeError) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* request = CreateRequestWithStreamBody(scope, AtomicString("/"));
  ASSERT_THAT(request, Not(IsNull()));

  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after_ms=*/std::nullopt, exception_state);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(exception_state,
              HasException("TypeError",
                           "fetchLater doesn't support body with unknown "
                           "length."));
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
}

// fetchLater(request) runs the Request constructor on `request`, which gives
// the new request a proxy of the input's stream body. That body's length is
// still unknown, so it must be rejected as well.
TEST_F(FetchLaterTest, StreamBodyFromRequestThrowsTypeError) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());
  auto& exception_state = scope.GetExceptionState();
  auto* fetch_later_manager =
      MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
  auto* input = CreateRequestWithStreamBody(scope, AtomicString("/"));
  ASSERT_THAT(input, Not(IsNull()));
  auto* request =
      Request::Create(scope.GetScriptState(), input, exception_state);
  ASSERT_THAT(request, Not(IsNull()));

  auto* result = fetch_later_manager->FetchLater(
      scope.GetScriptState(),
      request->PassRequestData(scope.GetScriptState(), exception_state),
      request->signal(), /*activate_after_ms=*/std::nullopt, exception_state);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(exception_state,
              HasException("TypeError",
                           "fetchLater doesn't support body with unknown "
                           "length."));
  EXPECT_EQ(fetch_later_manager->NumLoadersForTesting(), 0u);
}

// Base class for fetchLater() URL validation tests.
class FetchLaterUrlTestBase : public FetchLaterTestBase {
 protected:
  std::pair<Persistent<FetchLaterManager>, Persistent<FetchLaterResult>>
  CallFetchLater(V8TestingScope& scope, const std::string& url) {
    auto* manager =
        MakeGarbageCollected<FetchLaterManager>(scope.GetExecutionContext());
    auto* controller = AbortController::Create(scope.GetScriptState());
    auto& exception_state = scope.GetExceptionState();
    auto* request = CreateFetchLaterRequest(scope, String::FromUtf8(url),
                                            controller->signal());
    auto* result = manager->FetchLater(
        scope.GetScriptState(),
        request->PassRequestData(scope.GetScriptState(), exception_state),
        controller->signal(), /*activate_after=*/std::nullopt, exception_state);
    return {manager, result};
  }
};

struct UrlTestParam {
  const std::string test_name;
  const std::string url;
};

// This test verifies that fetchLater() only accepts URLs with HTTP or HTTPS
// schemes. It covers various valid and invalid URL schemes, including http(s),
// localhost, IP addresses, and non-http schemes like data:, file:, etc.
class FetchLaterWithValidUrlTest
    : public FetchLaterUrlTestBase,
      public testing::WithParamInterface<UrlTestParam> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FetchLaterWithValidUrlTest,
                         testing::ValuesIn(std::vector<UrlTestParam>{
                             {"https_example", "https://example.com/"},
                             {"http_localhost", "http://localhost/"},
                             {"https_localhost", "https://localhost/"},
                             {"http_127_0_0_1", "http://127.0.0.1/"},
                             {"https_127_0_0_1", "https://127.0.0.1/"},
                             {"http_ipv6_localhost", "http://[::1]/"},
                             {"https_ipv6_localhost", "https://[::1]/"},
                         }),
                         [](const testing::TestParamInfo<UrlTestParam>& info) {
                           return info.param.test_name;
                         });

// Verifies that fetchLater() succeeds with valid URLs, including HTTPS URLs and
// potentially trustworthy HTTP URLs like localhost.
TEST_P(FetchLaterWithValidUrlTest, Succeeds) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());

  auto [manager, result] = CallFetchLater(scope, GetParam().url);

  EXPECT_THAT(result, Not(IsNull()));
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  EXPECT_EQ(manager->NumLoadersForTesting(), 1u);
}

class FetchLaterWithInsecureUrlTest
    : public FetchLaterUrlTestBase,
      public testing::WithParamInterface<UrlTestParam> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FetchLaterWithInsecureUrlTest,
                         testing::ValuesIn(std::vector<UrlTestParam>{
                             {"http_example", "http://example.com/"},
                         }),
                         [](const testing::TestParamInfo<UrlTestParam>& info) {
                           return info.param.test_name;
                         });

// Verifies that fetchLater() throws a SecurityError for insecure URLs, such as
// an HTTP URL that is not localhost.
TEST_P(FetchLaterWithInsecureUrlTest, FailsWithSecurityError) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());

  auto [manager, result] = CallFetchLater(scope, GetParam().url);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(
      scope.GetExceptionState(),
      HasException("SecurityError", "fetchLater was passed an insecure URL."));
  EXPECT_EQ(manager->NumLoadersForTesting(), 0u);
}

class FetchLaterWithInvalidSchemeUrlTest
    : public FetchLaterUrlTestBase,
      public testing::WithParamInterface<UrlTestParam> {};

INSTANTIATE_TEST_SUITE_P(All,
                         FetchLaterWithInvalidSchemeUrlTest,
                         testing::ValuesIn(std::vector<UrlTestParam>{
                             {"data", "data:text/plain,Hello"},
                             {"file", "file:///etc/passwd"},
                             {"ftp", "ftp://example.com/"},
                             {"javascript", "javascript:alert(1)"},
                             {"blob", "blob:https://example.com/some-uuid"},
                         }),
                         [](const testing::TestParamInfo<UrlTestParam>& info) {
                           return info.param.test_name;
                         });

// Verifies that fetchLater() throws a TypeError for URLs with schemes other
// than HTTP or HTTPS.
TEST_P(FetchLaterWithInvalidSchemeUrlTest, FailsWithTypeError) {
  FetchLaterTestingScope scope(FrameClient(), GetSourcePageURL());

  auto [manager, result] = CallFetchLater(scope, GetParam().url);

  EXPECT_THAT(result, IsNull());
  EXPECT_THAT(
      scope.GetExceptionState(),
      HasException("TypeError", "fetchLater is only supported over HTTP(S)."));
  EXPECT_EQ(manager->NumLoadersForTesting(), 0u);
}

// Covers the UMA recorded when a plain fetch() request reaches a terminal
// state.
class FetchManagerTest : public testing::Test {
 protected:
  // Supplies a valid response body data pipe to `DidReceiveResponse()` and
  // advances past `BufferingBytesConsumer`'s 50ms delay before
  // `DidFinishLoading()` signals completion, so the body pipe closes
  // synchronously without posting to `URLLoaderMock`'s unrun `FakeTaskRunner`.
  class EmptyBodyLoaderTestDelegate : public URLLoaderTestDelegate {
   public:
    explicit EmptyBodyLoaderTestDelegate(
        test::TaskEnvironment& task_environment)
        : task_environment_(task_environment) {}

    void DidReceiveResponse(URLLoaderClient* original_client,
                            const WebURLResponse& response) override {
      mojo::ScopedDataPipeProducerHandle producer;
      mojo::ScopedDataPipeConsumerHandle consumer;
      ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer),
                MOJO_RESULT_OK);
      producer.reset();
      original_client->DidReceiveResponse(response, std::move(consumer),
                                          /*cached_metadata=*/std::nullopt);
    }

    void DidFinishLoading(URLLoaderClient* original_client,
                          base::TimeTicks finish_time,
                          int64_t total_encoded_data_length,
                          int64_t total_encoded_body_length,
                          int64_t total_decoded_body_length) override {
      task_environment_->FastForwardBy(base::Milliseconds(50));
      URLLoaderTestDelegate::DidFinishLoading(
          original_client, finish_time, total_encoded_data_length,
          total_encoded_body_length, total_decoded_body_length);
    }

   private:
    base::raw_ref<test::TaskEnvironment> task_environment_;
  };

  // Turns the response into a 302 with an empty Location header. The mock
  // loader would follow a registered 3xx itself, whereas //net delivers this
  // response as a final one.
  class EmptyLocationRedirectLoaderTestDelegate
      : public EmptyBodyLoaderTestDelegate {
   public:
    // `fetch_fails` is true when fetch() is expected to reject in
    // DidReceiveResponse(), which cancels the load. The response gets
    // `location_headers` empty Location headers.
    EmptyLocationRedirectLoaderTestDelegate(
        test::TaskEnvironment& task_environment,
        bool fetch_fails,
        int location_headers = 1)
        : EmptyBodyLoaderTestDelegate(task_environment),
          fetch_fails_(fetch_fails),
          location_headers_(location_headers) {}

    void DidReceiveResponse(URLLoaderClient* original_client,
                            const WebURLResponse& response) override {
      WebURLResponse redirect_response(response);
      redirect_response.SetHttpStatusCode(302);
      for (int i = 0; i < location_headers_; ++i) {
        redirect_response.AddHttpHeaderField("Location", "");
      }
      EmptyBodyLoaderTestDelegate::DidReceiveResponse(original_client,
                                                      redirect_response);
    }

    void DidFinishLoading(URLLoaderClient* original_client,
                          base::TimeTicks finish_time,
                          int64_t total_encoded_data_length,
                          int64_t total_encoded_body_length,
                          int64_t total_decoded_body_length) override {
      // A cancelled load gets no DidFinishLoading() from the network, but the
      // mock would still deliver it to the already cancelled ResourceLoader.
      if (fetch_fails_) {
        return;
      }
      EmptyBodyLoaderTestDelegate::DidFinishLoading(
          original_client, finish_time, total_encoded_data_length,
          total_encoded_body_length, total_decoded_body_length);
    }

   private:
    const bool fetch_fails_;
    const int location_headers_;
  };

  void TearDown() override {
    URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(nullptr);
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
  }

  // Registers `url` so that the mocked loader fails the request with
  // `net_error` once it is served.
  static void RegisterMockedNetworkError(const KURL& url, int net_error) {
    WebURLResponse response(url);
    response.SetMimeType("text/html");
    response.SetHttpStatusCode(200);
    URLLoaderMockFactory::GetSingletonInstance()->RegisterErrorURL(
        url, response, WebURLError(net_error, url));
  }

  // Starts a fetch() for `url`. `signal` may be null, in which case the
  // Request creates its own signal.
  static void StartFetch(
      V8TestingScope& scope,
      const KURL& url,
      AbortSignal* signal,
      std::optional<V8RequestRedirect::Enum> redirect = std::nullopt) {
    auto* request_init = RequestInit::Create();
    request_init->setMethod("GET");
    if (signal) {
      request_init->setSignal(signal);
    }
    if (redirect) {
      request_init->setRedirect(*redirect);
    }
    auto& exception_state = scope.GetExceptionState();
    auto* request = Request::Create(scope.GetScriptState(), url.GetString(),
                                    request_init, exception_state);
    ASSERT_FALSE(exception_state.HadException());

    auto* fetch_manager =
        MakeGarbageCollected<FetchManager>(scope.GetExecutionContext());
    fetch_manager->Fetch(
        scope.GetScriptState(),
        request->PassRequestData(scope.GetScriptState(), exception_state),
        request->signal(), exception_state);
    ASSERT_FALSE(exception_state.HadException());
  }

  const base::HistogramTester& Histogram() const { return histogram_; }
  test::TaskEnvironment& task_environment() { return task_environment_; }

 private:
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_;
};

TEST_F(FetchManagerTest, RecordsNetErrorBeforeResponseHeaders) {
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/net-error");
  RegisterMockedNetworkError(target, net::ERR_CONNECTION_RESET);

  StartFetch(scope, target, /*signal=*/nullptr);
  url_test_helpers::ServeAsynchronousRequests();

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_CONNECTION_RESET, 1);
  Histogram().ExpectUniqueSample(
      FetchManager::kErrorCodesBeforeResponseHeadersHistogramName,
      -net::ERR_CONNECTION_RESET, 1);
  Histogram().ExpectTotalCount(
      FetchManager::kErrorCodesAfterResponseHeadersHistogramName, 0);
  // Only ERR_ABORTED needs disambiguating.
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerTest, RecordsAbortSignalAsAbortReason) {
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/aborted");
  url_test_helpers::RegisterMockedURLLoad(
      target, test::CoreTestDataPath("foo.html"), "text/html");

  auto* controller = AbortController::Create(scope.GetScriptState());
  StartFetch(scope, target, controller->signal());
  controller->abort(scope.GetScriptState());

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kAbortSignal, 1);
}

TEST_F(FetchManagerTest, RecordsPageTeardownAsAbortReason) {
  const KURL target("https://example.com/in-flight");
  {
    V8TestingScope scope(KURL("https://example.com/"));
    url_test_helpers::RegisterMockedURLLoad(
        target, test::CoreTestDataPath("foo.html"), "text/html");

    // The request is deliberately left in flight so that tearing the page down
    // cancels it, which is what a tab close looks like to the loader.
    StartFetch(scope, target, /*signal=*/nullptr);
  }

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  // Frame::Detach() stops all loaders before Document::Shutdown() runs, so at
  // this point the document and the execution context still look alive and
  // only the frame lifecycle identifies the teardown.
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kFrameDetaching, 1);
}

TEST_F(FetchManagerTest, RecordsOkForManualRedirect) {
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/redirect");

  WebURLResponse redirect_response(target);
  redirect_response.SetHttpStatusCode(301);
  redirect_response.SetHttpHeaderField("Location",
                                       "https://example.com/destination");
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      target, test::CoreTestDataPath("foo.html"), redirect_response);

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kManual);
  url_test_helpers::ServeAsynchronousRequests();

  // A manual redirect resolves the fetch() promise with an opaque-redirect
  // response; the subsequent loader cancellation inside Dispose() must not
  // record a spurious net::ERR_ABORTED.
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
  Histogram().ExpectUniqueSample(
      FetchManager::kErrorCodesAfterResponseHeadersHistogramName, -net::OK, 1);
  Histogram().ExpectTotalCount(
      FetchManager::kErrorCodesBeforeResponseHeadersHistogramName, 0);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerTest, EmptyLocationRedirectFailsInFollowMode) {
  EmptyLocationRedirectLoaderTestDelegate delegate(task_environment(),
                                                   /*fetch_fails=*/true);
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/empty-location");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kFollow);
  url_test_helpers::ServeAsynchronousRequests();

  // The loader cancellation inside Dispose() must not also record
  // net::ERR_ABORTED.
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_INVALID_REDIRECT, 1);
  Histogram().ExpectUniqueSample(
      FetchManager::kErrorCodesAfterResponseHeadersHistogramName,
      -net::ERR_INVALID_REDIRECT, 1);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerTest, EmptyLocationRedirectFailsInErrorMode) {
  EmptyLocationRedirectLoaderTestDelegate delegate(task_environment(),
                                                   /*fetch_fails=*/true);
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/empty-location");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kError);
  url_test_helpers::ServeAsynchronousRequests();

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_INVALID_REDIRECT, 1);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerTest, EmptyLocationRedirectSucceedsInManualMode) {
  EmptyLocationRedirectLoaderTestDelegate delegate(task_environment(),
                                                   /*fetch_fails=*/false);
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/empty-location");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kManual);
  url_test_helpers::ServeAsynchronousRequests();

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

// Two empty Location headers reach DidReceiveResponse() joined as ", ". The
// check looks for the Location header, so fetch() still rejects.
TEST_F(FetchManagerTest, TwoEmptyLocationHeadersRedirectFailsInFollowMode) {
  EmptyLocationRedirectLoaderTestDelegate delegate(
      task_environment(), /*fetch_fails=*/true, /*location_headers=*/2);
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/empty-location");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kFollow);
  url_test_helpers::ServeAsynchronousRequests();

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_INVALID_REDIRECT, 1);
}

// Covers redirect responses that reach fetch() as the final response, in
// "follow" and "error" modes. //net delivers a redirect response that way when
// its Location values are all empty. It reports one with a non-empty Location
// as a redirect, which WillFollowRedirect() follows or fails.
class FetchManagerFinalRedirectResponseTest
    : public FetchManagerTest,
      public testing::WithParamInterface<V8RequestRedirect::Enum> {
 protected:
  // Fetches a URL in the redirect mode under test, and `delegate` turns its
  // response into the redirect response. The URL is registered with a 200
  // because the mock loader would follow a registered 3xx itself.
  void FetchRedirectAsFinalResponse(URLLoaderTestDelegate& delegate) {
    URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

    V8TestingScope scope(KURL("https://example.com/"));
    const KURL target("https://example.com/redirect");
    WebURLResponse response(target);
    response.SetHttpStatusCode(200);
    URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
        target, response, /*file_path=*/WebString());

    StartFetch(scope, target, /*signal=*/nullptr, GetParam());
    url_test_helpers::ServeAsynchronousRequests();
  }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    FetchManagerFinalRedirectResponseTest,
    testing::Values(V8RequestRedirect::Enum::kFollow,
                    V8RequestRedirect::Enum::kError),
    [](const testing::TestParamInfo<V8RequestRedirect::Enum>& info) {
      return info.param == V8RequestRedirect::Enum::kFollow ? "Follow"
                                                            : "Error";
    });

// With the empty-Location check disabled, fetch() resolves with the redirect
// response. The response also exercises the DCHECK on non-empty Location
// values in DidReceiveResponse(), which must not fire.
TEST_P(FetchManagerFinalRedirectResponseTest, EmptyLocationResolves) {
  ScopedFetchEmptyLocationRedirectIsNetworkErrorForTest feature(false);
  EmptyLocationRedirectLoaderTestDelegate delegate(task_environment(),
                                                   /*fetch_fails=*/false);
  FetchRedirectAsFinalResponse(delegate);

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

// The two empty Location headers reach DidReceiveResponse() joined as ", ",
// which the DCHECK on non-empty Location values must still treat as empty.
TEST_P(FetchManagerFinalRedirectResponseTest, TwoEmptyLocationHeadersResolve) {
  ScopedFetchEmptyLocationRedirectIsNetworkErrorForTest feature(false);
  EmptyLocationRedirectLoaderTestDelegate delegate(
      task_environment(), /*fetch_fails=*/false, /*location_headers=*/2);
  FetchRedirectAsFinalResponse(delegate);

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

TEST_F(FetchManagerTest, RecordsCategoryUkmWhenParamMatches) {
  using UkmEntry = ukm::builders::FetchRequest_WithCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/net-error?category=test-42");
  RegisterMockedNetworkError(target, net::ERR_CONNECTION_RESET);

  StartFetch(scope, target, /*signal=*/nullptr);
  url_test_helpers::ServeAsynchronousRequests();

  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kCategoryName, 42);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kNetErrorName,
                                 -net::ERR_CONNECTION_RESET);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kResponseReceivedName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsAbortSignalledName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsContextDetachedName,
                                 0);
}

TEST_F(FetchManagerTest, RecordsCategoryUkmOnSuccess) {
  using UkmEntry = ukm::builders::FetchRequest_WithCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  EmptyBodyLoaderTestDelegate delegate(task_environment());
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/ok?category=test-7");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr);
  url_test_helpers::ServeAsynchronousRequests();

  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kCategoryName, 7);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kNetErrorName, -net::OK);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kHttpStatusCodeName,
                                 200);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kResponseReceivedName,
                                 1);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsAbortSignalledName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsContextDetachedName,
                                 0);
}

// The empty-Location check fails the fetch after the response headers arrive,
// so the entry has the redirect response's status code.
TEST_F(FetchManagerTest, RecordsCategoryUkmOnEmptyLocationRedirect) {
  using UkmEntry = ukm::builders::FetchRequest_WithCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  EmptyLocationRedirectLoaderTestDelegate delegate(task_environment(),
                                                   /*fetch_fails=*/true);
  URLLoaderMockFactory::GetSingletonInstance()->SetLoaderDelegate(&delegate);

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/empty-location?category=test-3");
  WebURLResponse response(target);
  response.SetHttpStatusCode(200);
  URLLoaderMockFactory::GetSingletonInstance()->RegisterURL(
      target, response, /*file_path=*/WebString());

  StartFetch(scope, target, /*signal=*/nullptr,
             V8RequestRedirect::Enum::kFollow);
  url_test_helpers::ServeAsynchronousRequests();

  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kCategoryName, 3);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kNetErrorName,
                                 -net::ERR_INVALID_REDIRECT);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kHttpStatusCodeName,
                                 302);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kResponseReceivedName,
                                 1);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsAbortSignalledName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsContextDetachedName,
                                 0);
}

TEST_F(FetchManagerTest, DoesNotRecordCategoryUkmWhenPrefixMismatch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/net-error?category=other-42");
  RegisterMockedNetworkError(target, net::ERR_CONNECTION_RESET);

  StartFetch(scope, target, /*signal=*/nullptr);
  url_test_helpers::ServeAsynchronousRequests();

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::FetchRequest_WithCategory::kEntryName);
  EXPECT_TRUE(entries.empty());
}

TEST_F(FetchManagerTest, DoesNotRecordCategoryUkmWhenPrefixEmptyByDefault) {
  // The feature is enabled by default, but category_prefix defaults to empty.
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/net-error?category=test-42");
  RegisterMockedNetworkError(target, net::ERR_CONNECTION_RESET);

  StartFetch(scope, target, /*signal=*/nullptr);
  url_test_helpers::ServeAsynchronousRequests();

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::FetchRequest_WithCategory::kEntryName);
  EXPECT_TRUE(entries.empty());
}

TEST_F(FetchManagerTest, RecordsCategoryUkmOnAbortSignal) {
  using UkmEntry = ukm::builders::FetchRequest_WithCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  V8TestingScope scope(KURL("https://example.com/"));
  const KURL target("https://example.com/aborted?category=test-99");
  url_test_helpers::RegisterMockedURLLoad(
      target, test::CoreTestDataPath("foo.html"), "text/html");

  auto* controller = AbortController::Create(scope.GetScriptState());
  StartFetch(scope, target, controller->signal());
  controller->abort(scope.GetScriptState());

  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kCategoryName, 99);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kNetErrorName,
                                 -net::ERR_ABORTED);
  ukm_recorder.ExpectEntryMetric(
      entries[0], UkmEntry::kFetchAbortedReasonName,
      static_cast<int64_t>(FetchAbortedReason::kAbortSignal));
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsAbortSignalledName,
                                 1);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsContextDetachedName,
                                 0);
}

TEST_F(FetchManagerTest, RecordsCategoryUkmOnContextDetached) {
  using UkmEntry = ukm::builders::FetchRequest_WithCategory;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kFetchErrorCategoryLogging,
      {{"category_param_name", "category"}, {"category_prefix", "test-"}});

  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const KURL target("https://example.com/in-flight?category=test-55");
  {
    V8TestingScope scope(KURL("https://example.com/"));
    url_test_helpers::RegisterMockedURLLoad(
        target, test::CoreTestDataPath("foo.html"), "text/html");
    StartFetch(scope, target, /*signal=*/nullptr);
  }

  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kCategoryName, 55);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kNetErrorName,
                                 -net::ERR_ABORTED);
  ukm_recorder.ExpectEntryMetric(
      entries[0], UkmEntry::kFetchAbortedReasonName,
      static_cast<int64_t>(FetchAbortedReason::kFrameDetaching));
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kResponseReceivedName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsAbortSignalledName,
                                 0);
  ukm_recorder.ExpectEntryMetric(entries[0], UkmEntry::kIsContextDetachedName,
                                 1);
}

// Tests that FetchManager::Loader::IntegrityVerifier defers verification and
// promise settlement until the execution context resumes from a frozen state
// (e.g. back/forward cache, where body loading continues on an unfreezable
// task runner).
class FetchManagerIntegrityTest : public testing::Test {
 protected:
  static constexpr char kSourcePageUrl[] = "https://example.com/";
  static constexpr char kTargetUrl[] = "https://example.com/resource";
  static constexpr char kRedirectUrl[] = "https://example.com/destination";
  static constexpr std::string_view kResponseBody = "hello";
  static constexpr char kEmptyBodySha256Base64[] =
      "47DEQpj8HBSa+/TImW+5JCeuQeRkm5NMpJWZG3hSuFU=";
  static constexpr char kMatchingSha256Base64[] =
      "LPJNul+wow4m6DsqxbninhsWHlwfp0JecwQzYpOLmCQ=";
  static constexpr char kMatchingIntegrity[] =
      "sha256-LPJNul+wow4m6DsqxbninhsWHlwfp0JecwQzYpOLmCQ=";
  static constexpr char kMismatchingSha256Base64[] =
      "iBCtWB5Z8rw5KLJhcHpxMI9+E56wSCA2bcTVwY2YAiU=";
  static constexpr char kMismatchingIntegrity[] =
      "sha256-iBCtWB5Z8rw5KLJhcHpxMI9+E56wSCA2bcTVwY2YAiU=";

  // Drives response headers, body chunks, and completion directly on an
  // unfreezable body-loader task runner, matching in-flight loading in
  // back/forward cache.
  class ControlledURLLoader final : public URLLoader {
   public:
    ControlledURLLoader() = default;
    ~ControlledURLLoader() override = default;

    void LoadSynchronously(
        std::unique_ptr<network::ResourceRequest>,
        scoped_refptr<const SecurityOrigin>,
        bool,
        bool,
        base::TimeDelta,
        URLLoaderClient*,
        WebURLResponse&,
        std::optional<WebURLError>&,
        scoped_refptr<SharedBuffer>&,
        int64_t&,
        uint64_t&,
        scoped_refptr<BlobDataHandle>&,
        std::unique_ptr<ResourceLoadInfoNotifierWrapper>) override {
      NOTREACHED();
    }

    void LoadAsynchronously(std::unique_ptr<network::ResourceRequest> request,
                            scoped_refptr<const SecurityOrigin>,
                            bool,
                            std::unique_ptr<ResourceLoadInfoNotifierWrapper>,
                            CodeCacheHost*,
                            bool,
                            URLLoaderClient* client) override {
      site_for_cookies_ = request->site_for_cookies;
      client_ = client;
    }

    void Freeze(LoaderFreezeMode) override {}
    void DidChangePriority(WebURLRequest::Priority, int) override {}

    scoped_refptr<base::SingleThreadTaskRunner> GetTaskRunnerForBodyLoader()
        override {
      return base::SingleThreadTaskRunner::GetCurrentDefault();
    }

    void SendResponse(const WebURLResponse& response) {
      ASSERT_TRUE(client_);
      const MojoCreateDataPipeOptions options{
          .struct_size = sizeof(MojoCreateDataPipeOptions),
          .flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE,
          .element_num_bytes = 1,
          .capacity_num_bytes = static_cast<uint32_t>(kResponseBody.size()),
      };
      mojo::ScopedDataPipeConsumerHandle consumer;
      ASSERT_EQ(mojo::CreateDataPipe(&options, producer_, consumer),
                MOJO_RESULT_OK);
      client_->DidReceiveResponse(response, std::move(consumer),
                                  /*cached_metadata=*/std::nullopt);
      // Signal network completion before freezing so DataPipeBytesConsumer
      // reaches kDone once the body pipe closes while frozen (ResourceLoader
      // defers DidFinishLoading until ResponseBodyLoader reports body EOF).
      client_->DidFinishLoading(base::TimeTicks::Now(), kResponseBody.size(),
                                kResponseBody.size(), kResponseBody.size());
    }

    void WriteAndCloseBody(std::string_view data) {
      ASSERT_TRUE(producer_.is_valid());
      size_t written = 0;
      ASSERT_EQ(producer_->WriteData(base::as_byte_span(data),
                                     MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, written),
                MOJO_RESULT_OK);
      ASSERT_EQ(written, data.size());
      // Wait until the consumer drains the full-capacity pipe, confirming the
      // unfreezable body-loader task ran while frozen.
      ASSERT_TRUE(base::test::RunUntil(
          [&] { return producer_->QuerySignalsState().writable(); }));
      producer_.reset();
    }

    bool SendRedirect(const WebURL& new_url,
                      const WebURLResponse& redirect_response) {
      CHECK(client_);
      bool report_raw_headers = false;
      std::vector<std::string> removed_headers;
      net::HttpRequestHeaders modified_headers;
      return client_->WillFollowRedirect(
          new_url, site_for_cookies_, WebString(),
          network::mojom::ReferrerPolicy::kDefault, WebString("GET"),
          redirect_response, report_raw_headers, &removed_headers,
          modified_headers, /*insecure_scheme_was_upgraded=*/false);
    }

    base::WeakPtr<ControlledURLLoader> GetWeakPtr() {
      return weak_factory_.GetWeakPtr();
    }

   private:
    net::SiteForCookies site_for_cookies_;
    raw_ptr<URLLoaderClient> client_ = nullptr;
    mojo::ScopedDataPipeProducerHandle producer_;
    base::WeakPtrFactory<ControlledURLLoader> weak_factory_{this};
  };

  class ControlledLocalFrameClient final : public EmptyLocalFrameClient {
   public:
    std::unique_ptr<URLLoader> CreateURLLoaderForTesting() override {
      auto loader = std::make_unique<ControlledURLLoader>();
      last_loader_ = loader->GetWeakPtr();
      return loader;
    }

    ControlledURLLoader* last_loader() const { return last_loader_.get(); }

   private:
    base::WeakPtr<ControlledURLLoader> last_loader_;
  };

  FetchManagerIntegrityTest() {
    feature_list_.InitWithFeatures(
        {features::kLoadingTasksUnfreezable,
         features::kAllowDatapipeDrainedAsBytesConsumerInBFCache},
        {});
  }

  std::unique_ptr<DummyPageHolder> CreatePageHolder(
      ControlledLocalFrameClient* frame_client) {
    return DummyPageHolder::CreateAndCommitNavigation(
        KURL(kSourcePageUrl), /*initial_view_size=*/gfx::Size(),
        /*chrome_client=*/nullptr, frame_client);
  }

  static ScriptPromise<Response> StartIntegrityFetch(
      V8TestingScope& scope,
      const String& integrity,
      AbortSignal* signal = nullptr,
      V8RequestRedirect::Enum redirect = V8RequestRedirect::Enum::kFollow,
      bool keepalive = false) {
    auto* request_init = RequestInit::Create();
    request_init->setMethod("GET");
    request_init->setRedirect(redirect);
    if (!integrity.IsNull()) {
      request_init->setIntegrity(integrity);
    }
    if (signal) {
      request_init->setSignal(signal);
    }
    if (keepalive) {
      request_init->setKeepalive(true);
    }
    auto& exception_state = scope.GetExceptionState();
    auto* request = Request::Create(scope.GetScriptState(), kTargetUrl,
                                    request_init, exception_state);
    EXPECT_FALSE(exception_state.HadException());

    auto* fetch_manager =
        MakeGarbageCollected<FetchManager>(scope.GetExecutionContext());
    auto promise = fetch_manager->Fetch(
        scope.GetScriptState(),
        request->PassRequestData(scope.GetScriptState(), exception_state),
        request->signal(), exception_state);
    EXPECT_FALSE(exception_state.HadException());
    return promise;
  }

  static WebURLResponse CreateRedirectResponse(
      std::optional<std::string_view> unencoded_digest_base64 = std::nullopt) {
    WebURLResponse response{KURL(kTargetUrl)};
    response.SetHttpStatusCode(302);
    response.SetHttpHeaderField("Location", kRedirectUrl);
    if (unencoded_digest_base64) {
      auto digest = network::IntegrityMetadata::CreateFromBase64(
          network::mojom::IntegrityAlgorithm::kSha256,
          *unencoded_digest_base64);
      CHECK(digest.has_value());
      response.SetUnencodedDigests({*digest});
    }
    return response;
  }

  static WebURLResponse CreateOkResponse(
      std::optional<std::string_view> unencoded_digest_base64 = std::nullopt) {
    WebURLResponse response{KURL(kTargetUrl)};
    response.SetHttpStatusCode(200);
    response.SetMimeType("text/plain");
    if (unencoded_digest_base64) {
      auto digest = network::IntegrityMetadata::CreateFromBase64(
          network::mojom::IntegrityAlgorithm::kSha256,
          *unencoded_digest_base64);
      CHECK(digest.has_value());
      response.SetUnencodedDigests({*digest});
    }
    return response;
  }

  static void FreezeForBackForwardCache(V8TestingScope& scope) {
    scope.GetPage().GetPageScheduler()->SetPageVisible(false);
    scope.GetPage().GetPageScheduler()->SetPageBackForwardCached(true);
    scope.GetPage().GetPageScheduler()->SetPageFrozen(true);
  }

  static void ResumeFromBackForwardCache(V8TestingScope& scope) {
    scope.GetPage().GetPageScheduler()->SetPageFrozen(false);
    scope.GetPage().GetPageScheduler()->SetPageVisible(true);
    scope.GetPage().GetPageScheduler()->SetPageBackForwardCached(false);
  }

  // Delivers `kResponseBody` and closes the data pipe, then flushes unfrozen
  // tasks so EOF reaches IntegrityVerifier while frozen.
  static void DeliverBodyWhileFrozen(ControlledURLLoader* loader,
                                     V8TestingScope& scope) {
    loader->WriteAndCloseBody(kResponseBody);
    // Flush pending unfrozen tasks so EOF reaches IntegrityVerifier; no
    // specific event fires because settlement is deferred while frozen.
    test::RunPendingTasks();
    scope.PerformMicrotaskCheckpoint();
  }

  // Drains queued tasks on the freezable networking task runner (e.g. to
  // verify a cancelled deferred task does not touch a settled loader).
  static void FlushNetworkingTasks(V8TestingScope& scope) {
    base::RunLoop flush_networking;
    scope.GetExecutionContext()
        ->GetTaskRunner(TaskType::kNetworking)
        ->PostTask(FROM_HERE, flush_networking.QuitClosure());
    flush_networking.Run();
  }

  const base::HistogramTester& Histogram() const { return histogram_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  ScopedBackForwardCacheForTest bfcache_enabled_{true};
  test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_;
};

TEST_F(FetchManagerIntegrityTest, ResolvesAfterUnfreezeWithMatchingIntegrity) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity);
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  ASSERT_TRUE(tester.IsFulfilled());
  Response* response =
      V8Response::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(response);
  ScriptPromiseTester text_tester(
      scope.GetScriptState(),
      response->text(scope.GetScriptState(), scope.GetExceptionState()));
  text_tester.WaitUntilSettled();
  ASSERT_TRUE(text_tester.IsFulfilled());
  EXPECT_EQ(text_tester.ValueAsString(), String(kResponseBody));
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

TEST_F(FetchManagerIntegrityTest,
       RejectsAfterUnfreezeWithMismatchingIntegrity) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMismatchingIntegrity);
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(FetchManagerIntegrityTest,
       ResolvesAfterUnfreezeWithMatchingUnencodedDigest) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise = StartIntegrityFetch(scope, String());
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(
      CreateOkResponse(kMatchingSha256Base64));
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
}

TEST_F(FetchManagerIntegrityTest,
       RejectsAfterUnfreezeWithMismatchingUnencodedDigest) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise = StartIntegrityFetch(scope, String());
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(
      CreateOkResponse(kMismatchingSha256Base64));
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());

  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
}

TEST_F(FetchManagerIntegrityTest,
       ResolvesAfterUnfreezeWhenDidFinishLoadingRunsFirst) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity);
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  // Resume the ResourceFetcher before unfreezing TaskType::kNetworking so
  // ResponseBodyLoader::Resume() delivers DidFinishLoading() on the
  // unfreezable runner before the deferred IntegrityVerifier task runs.
  // DidFinishLoading() holds completion without an observable event while the
  // deferred task is pending, so flush pending unfrozen tasks.
  scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
  test::RunPendingTasks();
  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

TEST_F(FetchManagerIntegrityTest,
       RejectsAfterUnfreezeWhenDidFinishLoadingRunsFirst) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMismatchingIntegrity);
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  // DidFinishLoading() holds completion without an observable event while the
  // deferred task is pending, so flush pending unfrozen tasks.
  scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
  test::RunPendingTasks();
  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  Histogram().ExpectTotalCount(FetchManager::kErrorCodesHistogramName, 0);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerIntegrityTest, AbortBeforeDeferredFinishRejectsWithAbort) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  auto* controller = AbortController::Create(scope.GetScriptState());
  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity, controller->signal());
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  ResumeFromBackForwardCache(scope);
  controller->abort(scope.GetScriptState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  FlushNetworkingTasks(scope);

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(tester.ValueAsString(),
            "AbortError: signal is aborted without reason");
}

TEST_F(FetchManagerIntegrityTest,
       AbortAfterDidFinishLoadingBeforeDeferredFinishRejectsWithAbort) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  auto* controller = AbortController::Create(scope.GetScriptState());
  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity, controller->signal());
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  // DidFinishLoading() holds completion without an observable event while the
  // deferred task is pending, so flush pending unfrozen tasks.
  scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
  test::RunPendingTasks();
  ResumeFromBackForwardCache(scope);
  controller->abort(scope.GetScriptState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  FlushNetworkingTasks(scope);

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(tester.ValueAsString(),
            "AbortError: signal is aborted without reason");
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kAbortSignal, 1);
}

TEST_F(
    FetchManagerIntegrityTest,
    ContextDestroyedAfterDidFinishLoadingBeforeDeferredFinishRecordsAborted) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  {
    V8TestingScope scope(CreatePageHolder(frame_client));

    StartIntegrityFetch(scope, kMatchingIntegrity);
    ASSERT_TRUE(frame_client->last_loader());
    frame_client->last_loader()->SendResponse(CreateOkResponse());
    FreezeForBackForwardCache(scope);
    DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

    // DidFinishLoading() holds completion without an observable event while the
    // deferred task is pending, so flush pending unfrozen tasks before tearing
    // down the page.
    scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
    test::RunPendingTasks();
    ResumeFromBackForwardCache(scope);
  }

  // Drain any queued tasks so we verify the cancelled deferred task does not
  // fire after teardown; no specific event occurs after cancellation.
  test::RunPendingTasks();

  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kFrameDetaching, 1);
}

TEST_F(FetchManagerIntegrityTest,
       AbortedDuringDeferredFinishResolutionRecordsAborted) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  auto* controller = AbortController::Create(scope.GetScriptState());
  ASSERT_TRUE(scope.GetContext()
                  ->Global()
                  ->Set(scope.GetContext(),
                        v8::String::NewFromUtf8Literal(scope.GetIsolate(),
                                                       "testAbortController"),
                        ToV8Traits<AbortController>::ToV8(
                            scope.GetScriptState(), controller))
                  .FromMaybe(false));
  v8::Local<v8::Script> script;
  ASSERT_TRUE(v8::Script::Compile(
                  scope.GetContext(),
                  v8::String::NewFromUtf8Literal(
                      scope.GetIsolate(),
                      "Object.defineProperty(Response.prototype, 'then', "
                      "{ configurable: true, get() { "
                      "testAbortController.abort(); } });"))
                  .ToLocal(&script));
  ASSERT_FALSE(script->Run(scope.GetContext()).IsEmpty());

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity, controller->signal());
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  // DidFinishLoading() holds completion without an observable event while the
  // deferred task is pending, so flush pending unfrozen tasks.
  scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
  test::RunPendingTasks();
  ResumeFromBackForwardCache(scope);
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  FlushNetworkingTasks(scope);

  EXPECT_TRUE(controller->signal()->aborted());
  EXPECT_TRUE(tester.IsFulfilled());
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kAbortSignal, 1);
}

TEST_F(FetchManagerIntegrityTest,
       KeepaliveContextDestroyedAfterDidFinishLoadingDoesNotRecordAborted) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  {
    V8TestingScope scope(CreatePageHolder(frame_client));

    StartIntegrityFetch(scope, kMatchingIntegrity, /*signal=*/nullptr,
                        V8RequestRedirect::Enum::kFollow, /*keepalive=*/true);
    ASSERT_TRUE(frame_client->last_loader());
    frame_client->last_loader()->SendResponse(CreateOkResponse());
    FreezeForBackForwardCache(scope);
    DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

    // DidFinishLoading() holds completion without an observable event while the
    // deferred task is pending, so flush pending unfrozen tasks before tearing
    // down the page.
    scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
    test::RunPendingTasks();
    ResumeFromBackForwardCache(scope);
  }

  // Drain any queued tasks so we verify the cancelled deferred task does not
  // fire after teardown; no specific event occurs after cancellation.
  test::RunPendingTasks();

  Histogram().ExpectTotalCount(FetchManager::kErrorCodesHistogramName, 0);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerIntegrityTest,
       KeepaliveAbortedAfterDidFinishLoadingRecordsAborted) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  auto* controller = AbortController::Create(scope.GetScriptState());
  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity, controller->signal(),
                          V8RequestRedirect::Enum::kFollow, /*keepalive=*/true);
  ASSERT_TRUE(frame_client->last_loader());
  frame_client->last_loader()->SendResponse(CreateOkResponse());
  FreezeForBackForwardCache(scope);
  DeliverBodyWhileFrozen(frame_client->last_loader(), scope);

  // DidFinishLoading() holds completion without an observable event while the
  // deferred task is pending, so flush pending unfrozen tasks.
  scope.GetDocument().Fetcher()->SetDefersLoading(LoaderFreezeMode::kNone);
  test::RunPendingTasks();
  ResumeFromBackForwardCache(scope);
  controller->abort(scope.GetScriptState());
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  FlushNetworkingTasks(scope);

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(tester.ValueAsString(),
            "AbortError: signal is aborted without reason");
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kAbortSignal, 1);
}

TEST_F(FetchManagerIntegrityTest,
       ManualRedirectWithUnencodedDigestWhilePausedResolvesAfterResume) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise = StartIntegrityFetch(
      scope, String(), /*signal=*/nullptr, V8RequestRedirect::Enum::kManual);
  ASSERT_TRUE(frame_client->last_loader());
  std::optional<ScopedPagePauser> pauser(std::in_place, scope.GetIsolate());
  EXPECT_FALSE(frame_client->last_loader()->SendRedirect(
      KURL(kRedirectUrl), CreateRedirectResponse(kEmptyBodySha256Base64)));
  // Flush pending unfrozen tasks so any eager settlement would have run; no
  // specific event fires because settlement is deferred while paused.
  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();
  EXPECT_EQ(v8::Promise::kPending, promise.V8Promise()->State());
  Histogram().ExpectTotalCount(FetchManager::kErrorCodesHistogramName, 0);

  pauser.reset();
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsFulfilled());
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::OK, 1);
}

TEST_F(FetchManagerIntegrityTest,
       ManualRedirectWithIntegrityWhilePausedRejectsAfterResume) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  ScriptPromise<Response> promise =
      StartIntegrityFetch(scope, kMatchingIntegrity, /*signal=*/nullptr,
                          V8RequestRedirect::Enum::kManual);
  ASSERT_TRUE(frame_client->last_loader());
  std::optional<ScopedPagePauser> pauser(std::in_place, scope.GetIsolate());
  EXPECT_FALSE(frame_client->last_loader()->SendRedirect(
      KURL(kRedirectUrl), CreateRedirectResponse()));

  pauser.reset();
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  EXPECT_TRUE(tester.IsRejected());
  Histogram().ExpectTotalCount(FetchManager::kErrorCodesHistogramName, 0);
  Histogram().ExpectTotalCount(FetchManager::kAbortedReasonHistogramName, 0);
}

TEST_F(FetchManagerIntegrityTest,
       ManualRedirectWithUnencodedDigestAbortedWhilePausedRecordsAborted) {
  auto* frame_client = MakeGarbageCollected<ControlledLocalFrameClient>();
  V8TestingScope scope(CreatePageHolder(frame_client));

  auto* controller = AbortController::Create(scope.GetScriptState());
  ScriptPromise<Response> promise = StartIntegrityFetch(
      scope, String(), controller->signal(), V8RequestRedirect::Enum::kManual);
  ASSERT_TRUE(frame_client->last_loader());
  std::optional<ScopedPagePauser> pauser(std::in_place, scope.GetIsolate());
  EXPECT_FALSE(frame_client->last_loader()->SendRedirect(
      KURL(kRedirectUrl), CreateRedirectResponse(kEmptyBodySha256Base64)));

  controller->abort(scope.GetScriptState());
  pauser.reset();
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  FlushNetworkingTasks(scope);

  EXPECT_TRUE(tester.IsRejected());
  EXPECT_EQ(tester.ValueAsString(),
            "AbortError: signal is aborted without reason");
  Histogram().ExpectUniqueSample(FetchManager::kErrorCodesHistogramName,
                                 -net::ERR_ABORTED, 1);
  Histogram().ExpectUniqueSample(FetchManager::kAbortedReasonHistogramName,
                                 FetchAbortedReason::kAbortSignal, 1);
}

}  // namespace blink
