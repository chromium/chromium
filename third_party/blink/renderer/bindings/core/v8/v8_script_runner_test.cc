// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/v8_script_runner.h"

#include "base/location.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/tracing/trace_event_analyzer.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/v8_compile_hints_histograms.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/mojom/v8_cache_options.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/referrer_script_info.h"
#include "third_party/blink/renderer/bindings/core/v8/script_cache_consumer_client.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_code_cache.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_local_compile_hints_producer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/loader/resource/script_resource.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/loader/fetch/cached_metadata.h"
#include "third_party/blink/renderer/platform/loader/fetch/script_cached_metadata_handler.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/cached_metadata_handler.h"
#include "third_party/blink/renderer/platform/loader/fetch/webui_bundled_cached_metadata_handler.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/scheme_registry.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/string_utf8_adaptor.h"
#include "third_party/blink/renderer/platform/wtf/text/text_encoding.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

class V8ScriptRunnerTest : public testing::Test {
 public:
  V8ScriptRunnerTest() = default;
  ~V8ScriptRunnerTest() override = default;

 protected:
  explicit V8ScriptRunnerTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source) {}

 public:
  void SetUp() override {
    // To trick various layers of caching, increment a counter for each
    // test and use it in Code() and Url().
    counter_++;
  }

  String Code() const {
    // Simple function for testing. Note:
    // - Add counter to trick V8 code cache.
    // - Pad counter to 1000 digits, to trick minimal cacheability threshold.
    return Format("a = function() {{ 1 + 1; }} // {:01000d}\n", counter_);
  }
  String DifferentCode() const {
    return Format("a = function() {{ 1 + 12; }} // {:01000d}\n", counter_);
  }
  static ScriptEvaluationResult RunClassicScript(
      ScriptState* script_state,
      ClassicScript* classic_script) {
    // Explicitly enable code caching because size-optimized Fuchsia builds map
    // kDefault to kNone in V8CodeCache::GetCompileOptions.
    if (auto* window =
            DynamicTo<LocalDOMWindow>(ExecutionContext::From(script_state));
        window && window->GetFrame()) {
      window->GetFrame()->GetSettings()->SetV8CacheOptions(
          mojom::blink::V8CacheOptions::kCode);
    }
    return V8ScriptRunner::CompileAndRunScript(
        script_state, classic_script,
        ExecuteScriptPolicy::kExecuteScriptWhenScriptsDisabled,
        V8ScriptRunner::RethrowErrorsOption::DoNotRethrow());
  }
  static void RunIdleTasks() {
    ThreadScheduler::Current()
        ->ToMainThreadScheduler()
        ->StartIdlePeriodForTesting();
    test::RunPendingTasks();
  }
  KURL Url() const { return KURL(StrCat({url_, String::Number(counter_)})); }
  unsigned TagForCodeCache(CachedMetadataHandler* cache_handler) const {
    return V8CodeCache::TagForCodeCache(cache_handler);
  }
  unsigned TagForTimeStamp(CachedMetadataHandler* cache_handler) const {
    return V8CodeCache::TagForTimeStamp(cache_handler);
  }
  void SetCacheTimeStamp(CodeCacheHost* code_cache_host,
                         CachedMetadataHandler* cache_handler) {
    V8CodeCache::SetCacheTimeStamp(code_cache_host, cache_handler);
  }

  bool CompileScript(v8::Isolate* isolate,
                     ScriptState* script_state,
                     const ClassicScript& classic_script,
                     mojom::blink::V8CacheOptions cache_options) {
    ExecutionContext* execution_context = ExecutionContext::From(script_state);
    if (classic_script.CacheHandler()) {
      classic_script.CacheHandler()->Check(
          ExecutionContext::GetCodeCacheHostFromContext(execution_context),
          classic_script.SourceText());
    }
    v8::ScriptCompiler::CompileOptions compile_options;
    V8CodeCache::ProduceCacheOptions produce_cache_options;
    v8::ScriptCompiler::NoCacheReason no_cache_reason;
    std::tie(compile_options, produce_cache_options, no_cache_reason) =
        V8CodeCache::GetCompileOptions(cache_options, classic_script);
    v8::MaybeLocal<v8::Script> compiled_script = V8ScriptRunner::CompileScript(
        script_state, classic_script,
        classic_script.CreateScriptOrigin(isolate), compile_options,
        no_cache_reason);
    if (compiled_script.IsEmpty()) {
      return false;
    }
    V8CodeCache::ProduceCache(
        isolate,
        ExecutionContext::GetCodeCacheHostFromContext(execution_context),
        compiled_script.ToLocalChecked(), classic_script.CacheHandler(),
        classic_script.SourceText().length(), classic_script.SourceUrl(),
        classic_script.StartPosition(), produce_cache_options);
    return true;
  }

  bool CompileScript(v8::Isolate* isolate,
                     ScriptState* script_state,
                     const ClassicScript& classic_script,
                     v8::ScriptCompiler::CompileOptions compile_options,
                     v8::ScriptCompiler::NoCacheReason no_cache_reason,
                     V8CodeCache::ProduceCacheOptions produce_cache_options) {
    ExecutionContext* execution_context = ExecutionContext::From(script_state);
    if (classic_script.CacheHandler()) {
      classic_script.CacheHandler()->Check(
          ExecutionContext::GetCodeCacheHostFromContext(execution_context),
          classic_script.SourceText());
    }
    v8::MaybeLocal<v8::Script> compiled_script = V8ScriptRunner::CompileScript(
        script_state, classic_script,
        classic_script.CreateScriptOrigin(isolate), compile_options,
        no_cache_reason);
    if (compiled_script.IsEmpty()) {
      return false;
    }
    V8CodeCache::ProduceCache(
        isolate,
        ExecutionContext::GetCodeCacheHostFromContext(execution_context),
        compiled_script.ToLocalChecked(), classic_script.CacheHandler(),
        classic_script.SourceText().length(), classic_script.SourceUrl(),
        classic_script.StartPosition(), produce_cache_options);
    return true;
  }

  ScriptResource* CreateEmptyResource(v8::Isolate* isolate) {
    ScriptResource* resource =
        ScriptResource::CreateForTest(isolate, NullUrl(), Utf8Encoding());
    return resource;
  }

  ScriptResource* CreateResource(v8::Isolate* isolate,
                                 const TextEncoding& encoding,
                                 Vector<uint8_t> serialized_metadata,
                                 std::optional<String> code = {}) {
    return CreateResource(isolate, encoding, base::span(serialized_metadata),
                          code);
  }

  ScriptResource* CreateResource(
      v8::Isolate* isolate,
      const TextEncoding& encoding,
      base::span<const uint8_t> serialized_metadata = {},
      std::optional<String> code = {}) {
    ScriptResource* resource =
        ScriptResource::CreateForTest(isolate, Url(), encoding);
    if (!code)
      code = Code();
    ResourceResponse response(Url());
    response.SetHttpStatusCode(200);
    resource->ResponseReceived(response);
    if (serialized_metadata.size() != 0) {
      resource->SetSerializedCachedMetadata(serialized_metadata);
    }
    StringUtf8Adaptor code_utf8(code.value());
    resource->AppendData(code_utf8);
    resource->FinishForTest();

    return resource;
  }

  ClassicScript* CreateScript(ScriptResource* resource) {
    return ClassicScript::CreateFromResource(resource, ScriptFetchOptions());
  }

  Vector<uint8_t> CreateCachedData() {
    V8TestingScope scope;
    ClassicScript* classic_script =
        CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
    // Set timestamp to simulate a warm run.
    CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
    ExecutionContext* execution_context =
        ExecutionContext::From(scope.GetScriptState());
    SetCacheTimeStamp(
        ExecutionContext::GetCodeCacheHostFromContext(execution_context),
        cache_handler);

    // Warm run - should produce code cache.
    EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                              *classic_script,
                              mojom::blink::V8CacheOptions::kCode));

    // Check the produced cache is for code cache.
    scoped_refptr<CachedMetadata> cached_metadata =
        cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler));

    // Copy the serialized data to return it at an independent vector.
    base::span<const uint8_t> serialized_data_view =
        cached_metadata->SerializedData();
    return Vector<uint8_t>(serialized_data_view);
  }

  // TODO(leszeks): Change this from needing an explicit quit callback to
  // manually flushing the thread pool.
  void RunLoopUntilQuit(base::Location location = base::Location::Current()) {
    run_loop_.Run(location);
  }

 protected:
  static int counter_;
  String url_ = "http://bla.com/bla";
  base::test::ScopedFeatureList feature_list_;
  test::TaskEnvironment task_environment_;
  base::RunLoop run_loop_;
};

int V8ScriptRunnerTest::counter_ = 0;

TEST_F(V8ScriptRunnerTest, resourcelessShouldPass) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      ClassicScript::Create(Code(), Url(), Url(), ScriptFetchOptions(),
                            ScriptSourceLocationType::kInternal);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kNone));
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
}

TEST_F(V8ScriptRunnerTest, emptyResourceDoesNotHaveCacheHandler) {
  V8TestingScope scope;
  ScriptResource* resource = CreateEmptyResource(scope.GetIsolate());
  EXPECT_FALSE(resource->CacheHandler());
}

TEST_F(V8ScriptRunnerTest, codeOption) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  ExecutionContext* execution_context =
      ExecutionContext::From(scope.GetScriptState());
  SetCacheTimeStamp(
      ExecutionContext::GetCodeCacheHostFromContext(execution_context),
      cache_handler);

  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));

  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
  // The cached data is associated with the encoding.
  ScriptResource* another_resource =
      CreateResource(scope.GetIsolate(), Utf16LittleEndianEncoding());
  EXPECT_FALSE(cache_handler->GetCachedMetadata(
      TagForCodeCache(another_resource->CacheHandler())));
}

TEST_F(V8ScriptRunnerTest, consumeCodeOption) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  // Set timestamp to simulate a warm run.
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  ExecutionContext* execution_context =
      ExecutionContext::From(scope.GetScriptState());
  SetCacheTimeStamp(
      ExecutionContext::GetCodeCacheHostFromContext(execution_context),
      cache_handler);

  // Warm run - should produce code cache.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));

  // Check the produced cache is for code cache.
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));

  // Hot run - should consume code cache.
  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                     *classic_script);
  EXPECT_EQ(produce_cache_options,
            V8CodeCache::ProduceCacheOptions::kNoProduceCache);
  EXPECT_EQ(compile_options,
            v8::ScriptCompiler::CompileOptions::kConsumeCodeCache);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
}

TEST_F(V8ScriptRunnerTest, produceAndConsumeCodeOption) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  // Cold run - should set the timestamp.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForTimeStamp(cache_handler)));
  EXPECT_FALSE(
      cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));

  // Warm run - should produce code cache.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));

  // Hot run - should consume code cache.
  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                     *classic_script);
  EXPECT_EQ(produce_cache_options,
            V8CodeCache::ProduceCacheOptions::kNoProduceCache);
  EXPECT_EQ(compile_options,
            v8::ScriptCompiler::CompileOptions::kConsumeCodeCache);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
}

TEST_F(V8ScriptRunnerTest, cacheDataTypeMismatch) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  EXPECT_FALSE(
      cache_handler->GetCachedMetadata(TagForTimeStamp(cache_handler)));
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForTimeStamp(cache_handler)));
  EXPECT_FALSE(
      cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
}

TEST_F(V8ScriptRunnerTest, successfulCodeCacheWithHashing) {
  V8TestingScope scope;
  SchemeRegistry::RegisterURLSchemeAsCodeCacheWithHashing(
      "codecachewithhashing");
  url_ = "codecachewithhashing://bla.com/bla";
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  EXPECT_TRUE(cache_handler->HashRequired());

  // Cold run - should set the timestamp.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForTimeStamp(cache_handler)));
  EXPECT_FALSE(
      cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));

  // Warm run - should produce code cache.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));

  // Hot run - should consume code cache.
  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                     *classic_script);
  EXPECT_EQ(produce_cache_options,
            V8CodeCache::ProduceCacheOptions::kNoProduceCache);
  EXPECT_EQ(compile_options,
            v8::ScriptCompiler::CompileOptions::kConsumeCodeCache);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
}

TEST_F(V8ScriptRunnerTest, codeCacheWithFailedHashCheck) {
  V8TestingScope scope;
  SchemeRegistry::RegisterURLSchemeAsCodeCacheWithHashing(
      "codecachewithhashing");
  url_ = "codecachewithhashing://bla.com/bla";

  ClassicScript* classic_script_1 =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  ScriptCachedMetadataHandlerWithHashing* cache_handler_1 =
      static_cast<ScriptCachedMetadataHandlerWithHashing*>(
          classic_script_1->CacheHandler());
  EXPECT_TRUE(cache_handler_1->HashRequired());

  // Cold run - should set the timestamp.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script_1,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler_1->GetCachedMetadata(
      TagForTimeStamp(cache_handler_1),
      CachedMetadataHandler::kCrashIfUnchecked));
  EXPECT_FALSE(cache_handler_1->GetCachedMetadata(
      TagForCodeCache(cache_handler_1),
      CachedMetadataHandler::kCrashIfUnchecked));

  // A second script with matching script text, using the state of
  // the ScriptCachedMetadataHandler from the first script.
  ClassicScript* classic_script_2 = CreateScript(
      CreateResource(scope.GetIsolate(), Utf8Encoding(),
                     cache_handler_1->GetSerializedCachedMetadata()));
  ScriptCachedMetadataHandlerWithHashing* cache_handler_2 =
      static_cast<ScriptCachedMetadataHandlerWithHashing*>(
          classic_script_2->CacheHandler());
  EXPECT_TRUE(cache_handler_2->HashRequired());

  // Warm run - should produce code cache.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script_2,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler_2->GetCachedMetadata(
      TagForCodeCache(cache_handler_2),
      CachedMetadataHandler::kCrashIfUnchecked));

  // A third script with different script text, using the state of
  // the ScriptCachedMetadataHandler from the second script.
  ClassicScript* classic_script_3 = CreateScript(CreateResource(
      scope.GetIsolate(), Utf8Encoding(),
      cache_handler_2->GetSerializedCachedMetadata(), DifferentCode()));
  ScriptCachedMetadataHandlerWithHashing* cache_handler_3 =
      static_cast<ScriptCachedMetadataHandlerWithHashing*>(
          classic_script_3->CacheHandler());
  EXPECT_TRUE(cache_handler_3->HashRequired());

  // Since the third script's text doesn't match the first two, the hash check
  // should reject the existing code cache data and the cache entry should
  // be updated back to a timestamp like it would during a cold run.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script_3,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler_3->GetCachedMetadata(
      TagForTimeStamp(cache_handler_3),
      CachedMetadataHandler::kCrashIfUnchecked));
  EXPECT_FALSE(cache_handler_3->GetCachedMetadata(
      TagForCodeCache(cache_handler_3),
      CachedMetadataHandler::kCrashIfUnchecked));

  // A fourth script with matching script text, using the state of
  // the ScriptCachedMetadataHandler from the third script.
  ClassicScript* classic_script_4 = CreateScript(
      CreateResource(scope.GetIsolate(), Utf8Encoding(),
                     cache_handler_3->GetSerializedCachedMetadata()));
  ScriptCachedMetadataHandlerWithHashing* cache_handler_4 =
      static_cast<ScriptCachedMetadataHandlerWithHashing*>(
          classic_script_4->CacheHandler());
  EXPECT_TRUE(cache_handler_4->HashRequired());

  // Running the original script again once again sets the timestamp since the
  // content has changed again.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script_4,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(cache_handler_4->GetCachedMetadata(
      TagForTimeStamp(cache_handler_4),
      CachedMetadataHandler::kCrashIfUnchecked));
  EXPECT_FALSE(cache_handler_4->GetCachedMetadata(
      TagForCodeCache(cache_handler_4),
      CachedMetadataHandler::kCrashIfUnchecked));
}

namespace {

class StubScriptCacheConsumerClient final
    : public GarbageCollected<StubScriptCacheConsumerClient>,
      public ScriptCacheConsumerClient {
 public:
  explicit StubScriptCacheConsumerClient(base::OnceClosure finish_closure)
      : finish_closure_(std::move(finish_closure)) {}

  void NotifyCacheConsumeFinished() override {
    cache_consume_finished_ = true;
    std::move(finish_closure_).Run();
  }

  bool cache_consume_finished() { return cache_consume_finished_; }

 private:
  base::OnceClosure finish_closure_;
  bool cache_consume_finished_ = false;
};

}  // namespace

TEST_F(V8ScriptRunnerTest, successfulOffThreadCodeCache) {
  feature_list_.InitAndEnableFeature(
      blink::features::kConsumeCodeCacheOffThread);

  Vector<uint8_t> cached_data = CreateCachedData();
  EXPECT_GT(cached_data.size(), 0u);

  V8TestingScope scope;

  // Hot run - should start an off-thread code cache consumption.
  ScriptResource* resource =
      CreateResource(scope.GetIsolate(), Utf8Encoding(), cached_data);
  EXPECT_TRUE(V8CodeCache::HasCodeCache(resource->CacheHandler()));
  ClassicScript* classic_script = CreateScript(resource);
  EXPECT_NE(classic_script->CacheConsumer(), nullptr);
  auto* consumer_client = MakeGarbageCollected<StubScriptCacheConsumerClient>(
      run_loop_.QuitClosure());
  classic_script->CacheConsumer()->NotifyClientWaiting(
      consumer_client, classic_script->CacheHandler(),
      V8String(scope.GetIsolate(), classic_script->SourceText()),
      classic_script->CreateScriptOrigin(scope.GetIsolate()),
      scheduler::GetSingleThreadTaskRunnerForTesting());

  // Wait until the ScriptCacheConsumer completes. ScriptCacheConsumer will
  // post a task for the client to signal that it has completed, which will
  // post a QuitClosure to this RunLoop.
  RunLoopUntilQuit();

  EXPECT_TRUE(consumer_client->cache_consume_finished());

  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kDefault,
                                     *classic_script);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
}

class TestingPlatformForWebUIBundledCodeCache : public TestingPlatformSupport {
 public:
  // TestingPlatformSupport:
  std::optional<int> GetWebUIBundledCodeCacheResourceId(
      const GURL& resource_url) override {
    // Flag all chrome resources as having code cache metadata
    // available in the resource bundle.
    return 1;
  }
};

// Fixture to test the webui bundled code cache feature.
class WebUIBundledCodeCacheV8ScriptRunnerTest : public V8ScriptRunnerTest {
 public:
  // V8ScriptRunnerTest:
  void SetUp() override {
    V8ScriptRunnerTest::SetUp();
    SchemeRegistry::RegisterURLSchemeAsWebUIBundledBytecode("chrome");

    // Update `url_` so generated resources are created with the appropriate
    // webui bundled code caching scheme.
    url_ = "chrome://example/script.js";
  }

  void TearDown() override {
    SchemeRegistry::RemoveURLSchemeAsWebUIBundledBytecodeForTest("chrome");
    V8ScriptRunnerTest::TearDown();
  }

  // Produces CachedMetadata for the `classic_script`.
  scoped_refptr<blink::CachedMetadata> ProduceCachedMetadata(
      v8::Isolate* isolate,
      ScriptState* script_state,
      const ClassicScript& classic_script) {
    v8::ScriptCompiler::CompileOptions compile_options;
    V8CodeCache::ProduceCacheOptions produce_cache_options;
    v8::ScriptCompiler::NoCacheReason no_cache_reason;
    std::tie(compile_options, produce_cache_options, no_cache_reason) =
        V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                       classic_script);
    v8::MaybeLocal<v8::Script> compiled_script = V8ScriptRunner::CompileScript(
        script_state, classic_script,
        classic_script.CreateScriptOrigin(isolate), compile_options,
        no_cache_reason);

    EXPECT_FALSE(compiled_script.IsEmpty());

    std::unique_ptr<v8::ScriptCompiler::CachedData> cache_data(
        v8::ScriptCompiler::CreateCodeCache(
            compiled_script.ToLocalChecked()->GetUnboundScript()));
    return blink::CachedMetadata::Create(
        blink::V8CodeCache::TagForCodeCache(classic_script.CacheHandler()),
        ToSpan(*cache_data));
  }

 private:
  ScopedTestingPlatformSupport<TestingPlatformForWebUIBundledCodeCache>
      platform_;
};

// Asserts that resources leveraging the webui bundled code cache do not attempt
// to produce code cache when compiled with an empty handler.
TEST_F(WebUIBundledCodeCacheV8ScriptRunnerTest, DoesNotProduceCache) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  EXPECT_EQ(CachedMetadataHandler::ServingSource::kWebUIBundledCache,
            cache_handler->GetServingSource());

  // Compile the script, no code cache should be set on the handler.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_FALSE(
      cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
  EXPECT_FALSE(static_cast<WebUIBundledCachedMetadataHandler*>(cache_handler)
                   ->did_use_code_cache_for_testing());
}

// Asserts that resources leveraging the webui bundled code cache will consume
// the code cache when available.
TEST_F(WebUIBundledCodeCacheV8ScriptRunnerTest, ConsumesAvailableCodeCache) {
  base::HistogramTester histogram_tester;
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  EXPECT_EQ(CachedMetadataHandler::ServingSource::kWebUIBundledCache,
            cache_handler->GetServingSource());

  // Compile the script and explicitly extract the cached metadata, no code
  // cache should be set on the handler.
  scoped_refptr<blink::CachedMetadata> cached_metadata = ProduceCachedMetadata(
      scope.GetIsolate(), scope.GetScriptState(), *classic_script);

  // Set the cached metadata on the handler.
  cache_handler->SetSerializedCachedMetadata(
      mojo_base::BigBuffer(cached_metadata->SerializedData()));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
  EXPECT_FALSE(static_cast<WebUIBundledCachedMetadataHandler*>(cache_handler)
                   ->did_use_code_cache_for_testing());

  // Assert that the code cache was used and accepted when the script was
  // compiled.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(static_cast<WebUIBundledCachedMetadataHandler*>(cache_handler)
                  ->did_use_code_cache_for_testing());
  histogram_tester.ExpectUniqueSample(
      "Blink.ResourceRequest.WebUIBundledCachedMetadataHandler.ConsumeCache",
      true, 1);
}

// Asserts that webui code cache deemed invalid by V8 is appropriately rejected.
TEST_F(WebUIBundledCodeCacheV8ScriptRunnerTest, RejectsInvalidCodeCache) {
  base::HistogramTester histogram_tester;
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  EXPECT_EQ(CachedMetadataHandler::ServingSource::kWebUIBundledCache,
            cache_handler->GetServingSource());

  // Create and compile a different script to generate cached metadata
  // invalid for use with with `classic_script`.
  ClassicScript* different_classic_script = CreateScript(CreateResource(
      scope.GetIsolate(), Utf8Encoding(), Vector<uint8_t>(), DifferentCode()));
  scoped_refptr<blink::CachedMetadata> different_cached_metadata =
      ProduceCachedMetadata(scope.GetIsolate(), scope.GetScriptState(),
                            *different_classic_script);

  // Set the invalid cached metadata on `classic_script`'s handler.
  cache_handler->SetSerializedCachedMetadata(
      mojo_base::BigBuffer(different_cached_metadata->SerializedData()));
  EXPECT_TRUE(cache_handler->GetCachedMetadata(TagForCodeCache(cache_handler)));
  EXPECT_FALSE(static_cast<WebUIBundledCachedMetadataHandler*>(cache_handler)
                   ->did_use_code_cache_for_testing());

  // Assert that the code cache was used but rejected when the script was
  // compiled.
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script,
                            mojom::blink::V8CacheOptions::kCode));
  EXPECT_TRUE(static_cast<WebUIBundledCachedMetadataHandler*>(cache_handler)
                  ->did_use_code_cache_for_testing());
  histogram_tester.ExpectUniqueSample(
      "Blink.ResourceRequest.WebUIBundledCachedMetadataHandler.ConsumeCache",
      false, 1);
}

TEST_F(V8ScriptRunnerTest, discardOffThreadCodeCacheWithDifferentSource) {
  feature_list_.InitAndEnableFeature(
      blink::features::kConsumeCodeCacheOffThread);

  Vector<uint8_t> cached_data = CreateCachedData();
  EXPECT_GT(cached_data.size(), 0u);

  V8TestingScope scope;

  // Hot run - should start an off-thread code cache consumption.
  ScriptResource* resource = CreateResource(scope.GetIsolate(), Utf8Encoding(),
                                            cached_data, DifferentCode());
  ClassicScript* classic_script = CreateScript(resource);
  EXPECT_NE(classic_script->CacheConsumer(), nullptr);
  auto* consumer_client = MakeGarbageCollected<StubScriptCacheConsumerClient>(
      run_loop_.QuitClosure());
  classic_script->CacheConsumer()->NotifyClientWaiting(
      consumer_client, classic_script->CacheHandler(),
      V8String(scope.GetIsolate(), classic_script->SourceText()),
      classic_script->CreateScriptOrigin(scope.GetIsolate()),
      scheduler::GetSingleThreadTaskRunnerForTesting());

  // Wait until the ScriptCacheConsumer completes. ScriptCacheConsumer will
  // post a task for the client to signal that it has completed, which will
  // post a QuitClosure to this RunLoop.
  RunLoopUntilQuit();

  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                     *classic_script);
  EXPECT_EQ(produce_cache_options,
            V8CodeCache::ProduceCacheOptions::kNoProduceCache);
  EXPECT_EQ(compile_options,
            v8::ScriptCompiler::CompileOptions::kConsumeCodeCache);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
  // Code cache should have been cleared after being rejected.
  EXPECT_FALSE(V8CodeCache::HasCodeCache(resource->CacheHandler()));
}

TEST_F(V8ScriptRunnerTest, discardOffThreadCodeCacheWithBitCorruption) {
  feature_list_.InitAndEnableFeature(
      blink::features::kConsumeCodeCacheOffThread);

  Vector<uint8_t> cached_data = CreateCachedData();
  EXPECT_GT(cached_data.size(), 0u);

  V8TestingScope scope;

  // Corrupt the cached data.
  Vector<uint8_t> corrupted_data = cached_data;
  corrupted_data[sizeof(CachedMetadataHeader) + 2] ^= 0x1;

  // Hot run - should start an off-thread code cache consumption.
  ScriptResource* resource =
      CreateResource(scope.GetIsolate(), Utf8Encoding(), corrupted_data);
  ClassicScript* classic_script = CreateScript(resource);
  EXPECT_NE(classic_script->CacheConsumer(), nullptr);
  auto* consumer_client = MakeGarbageCollected<StubScriptCacheConsumerClient>(
      run_loop_.QuitClosure());
  classic_script->CacheConsumer()->NotifyClientWaiting(
      consumer_client, classic_script->CacheHandler(),
      V8String(scope.GetIsolate(), classic_script->SourceText()),
      classic_script->CreateScriptOrigin(scope.GetIsolate()),
      scheduler::GetSingleThreadTaskRunnerForTesting());

  // Wait until the ScriptCacheConsumer completes. ScriptCacheConsumer will
  // post a task for the client to signal that it has completed, which will
  // post a QuitClosure to this RunLoop.
  RunLoopUntilQuit();

  v8::ScriptCompiler::CompileOptions compile_options;
  V8CodeCache::ProduceCacheOptions produce_cache_options;
  v8::ScriptCompiler::NoCacheReason no_cache_reason;
  std::tie(compile_options, produce_cache_options, no_cache_reason) =
      V8CodeCache::GetCompileOptions(mojom::blink::V8CacheOptions::kCode,
                                     *classic_script);
  EXPECT_EQ(produce_cache_options,
            V8CodeCache::ProduceCacheOptions::kNoProduceCache);
  EXPECT_EQ(compile_options,
            v8::ScriptCompiler::CompileOptions::kConsumeCodeCache);
  EXPECT_TRUE(CompileScript(scope.GetIsolate(), scope.GetScriptState(),
                            *classic_script, compile_options, no_cache_reason,
                            produce_cache_options));
  // Code cache should have been cleared after being rejected.
  EXPECT_FALSE(V8CodeCache::HasCodeCache(resource->CacheHandler()));
}

TEST_F(V8ScriptRunnerTest, TraceScriptIdAndNestedCallFunctionAttribution) {
  base::test::TracingEnvironment tracing_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  ScriptState* script_state = scope.GetScriptState();
  ExecutionContext* execution_context = ExecutionContext::From(script_state);

  trace_analyzer::Start("v8");

  String source_code =
      "function myNestedCallback() { return 42; }\n"
      "myNestedCallback;\n";
  ClassicScript* classic_script =
      ClassicScript::Create(source_code, Url(), Url(), ScriptFetchOptions(),
                            ScriptSourceLocationType::kInline);
  ScriptEvaluationResult eval_result =
      classic_script->RunScriptOnScriptStateAndReturnValue(script_state);
  ASSERT_EQ(eval_result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  ASSERT_TRUE(eval_result.GetSuccessValue()->IsFunction());
  v8::Local<v8::Function> callback_fn =
      eval_result.GetSuccessValue().As<v8::Function>();
  int expected_script_id = callback_fn->ScriptId();
  EXPECT_GT(expected_script_id, 0);

  // Invoke V8ScriptRunner::CallFunction at nested microtask depth (depth > 0).
  {
    v8::MicrotasksScope nested_scope(isolate,
                                     ToMicrotaskQueue(execution_context),
                                     v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::MaybeLocal<v8::Value> call_result = V8ScriptRunner::CallFunction(
        callback_fn, execution_context, scope.GetContext()->Global(), 0,
        nullptr, isolate);
    EXPECT_FALSE(call_result.IsEmpty());
  }

  auto analyzer = trace_analyzer::Stop();

  // 1. Verify v8.run has scriptId matching the compiled script.
  trace_analyzer::TraceEventVector run_events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs("v8.run"),
                       &run_events);
  ASSERT_FALSE(run_events.empty());
  EXPECT_EQ(run_events.back()->GetKnownArgAsInt("scriptId"),
            expected_script_id);

  // 2. Verify nested v8.callFunction (depth > 0) has scriptId, startPosition,
  // and data.functionName.
  trace_analyzer::TraceEventVector call_events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs("v8.callFunction"),
                       &call_events);
  ASSERT_FALSE(call_events.empty());
  const trace_analyzer::TraceEvent* call_event = call_events.back();
  EXPECT_EQ(call_event->GetKnownArgAsInt("scriptId"), expected_script_id);
  EXPECT_EQ(call_event->GetKnownArgAsInt("startPosition"),
            callback_fn->GetScriptStartPosition());
  ASSERT_TRUE(call_event->HasDictArg("data"));
  auto call_data = call_event->GetKnownArgAsDict("data");
  EXPECT_EQ(call_data.FindStr("functionName"), "myNestedCallback");
}

template <typename Callback>
void RunAtMicrotaskDepth(ExecutionContext* execution_context,
                         int remaining_depth,
                         Callback&& callback) {
  if (remaining_depth <= 0) {
    std::forward<Callback>(callback)();
    return;
  }
  V8RunMicrotasksScope microtasks_scope(execution_context);
  RunAtMicrotaskDepth(execution_context, remaining_depth - 1,
                      std::forward<Callback>(callback));
}

TEST_F(V8ScriptRunnerTest, ScriptForbiddenScopeCheckedBeforeRecursionLimit) {
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();
  ScriptState* script_state = scope.GetScriptState();
  ExecutionContext* execution_context = ExecutionContext::From(script_state);

  // Called from the window 'error' handleEvent getter during a legitimate stack
  // overflow (outside ScriptForbiddenScope) to verify that entering a nested
  // ScriptForbiddenScope while IsHandlingRecursionLevelError() is true still
  // throws "Script execution is forbidden." instead of returning undefined.
  v8::Local<v8::Function> nested_forbidden_check =
      v8::Function::New(context, [](const v8::FunctionCallbackInfo<v8::Value>&
                                        info) {
        v8::Isolate* cb_isolate = info.GetIsolate();
        v8::Local<v8::Context> cb_context = cb_isolate->GetCurrentContext();
        ExecutionContext* cb_exec_context = ExecutionContext::From(cb_context);
        ASSERT_TRUE(info[0]->IsFunction());

        v8::Local<v8::Value> nested_exception;
        {
          ScriptForbiddenScope forbid_script;
          v8::TryCatch try_catch(cb_isolate);
          try_catch.SetVerbose(true);
          v8::MaybeLocal<v8::Value> result = V8ScriptRunner::CallFunction(
              info[0].As<v8::Function>(), cb_exec_context, cb_context->Global(),
              0, nullptr, cb_isolate);
          EXPECT_TRUE(result.IsEmpty());
          EXPECT_TRUE(try_catch.HasCaught());
          EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
          if (try_catch.HasCaught()) {
            nested_exception = try_catch.Exception();
          }
        }
        ASSERT_FALSE(nested_exception.IsEmpty());
        EXPECT_EQ(ToCoreString(
                      cb_isolate,
                      nested_exception->ToString(cb_context).ToLocalChecked()),
                  "Error: Script execution is forbidden.");
        info.GetReturnValue().Set(true);
      }).ToLocalChecked();
  ASSERT_TRUE(context->Global()
                  ->Set(context, V8String(isolate, "runNestedForbiddenCheck"),
                        nested_forbidden_check)
                  .FromJust());

  ClassicScript* setup_script = ClassicScript::Create(
      R"JS(
        window.callCount = 0;
        window.errorGetterCount = 0;
        window.expectScriptForbidden = false;
        window.ranInForbiddenScope = false;
        window.nestedForbiddenCheckCompleted = false;
        function sampleCallback() {
          window.callCount++;
        }
        function SampleConstructor() {
          window.callCount++;
        }
        window.addEventListener('error', {
          get handleEvent() {
            window.errorGetterCount++;
            if (window.expectScriptForbidden) {
              window.ranInForbiddenScope = true;
            } else {
              window.nestedForbiddenCheckCompleted =
                  Boolean(window.runNestedForbiddenCheck(sampleCallback));
            }
            return function() {};
          }
        });
        ({ sampleCallback, SampleConstructor });
      )JS",
      Url(), Url(), ScriptFetchOptions(), ScriptSourceLocationType::kInline);
  ScriptEvaluationResult setup_result =
      setup_script->RunScriptOnScriptStateAndReturnValue(script_state);
  ASSERT_EQ(setup_result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  v8::Local<v8::Object> exports =
      setup_result.GetSuccessValue().As<v8::Object>();
  v8::Local<v8::Function> sample_fn =
      exports->Get(context, V8String(isolate, "sampleCallback"))
          .ToLocalChecked()
          .As<v8::Function>();
  v8::Local<v8::Function> sample_ctor =
      exports->Get(context, V8String(isolate, "SampleConstructor"))
          .ToLocalChecked()
          .As<v8::Function>();

  auto get_int = [&](const char* name) {
    return context->Global()
        ->Get(context, V8String(isolate, name))
        .ToLocalChecked()
        ->Int32Value(context)
        .FromJust();
  };
  auto get_bool = [&](const char* name) {
    return context->Global()
        ->Get(context, V8String(isolate, name))
        .ToLocalChecked()
        ->BooleanValue(isolate);
  };
  auto exception_str = [&](v8::Local<v8::Value> exception) -> String {
    if (exception.IsEmpty()) {
      return String();
    }
    return ToCoreString(isolate, exception->ToString(context).ToLocalChecked());
  };

  // 1. Outside ScriptForbiddenScope at depth > 44, verbose TryCatch throws
  // RangeError and dispatches 'error' on window while enforcing nested
  // ScriptForbiddenScope inside the handler.
  v8::Local<v8::Value> overflow_exception;
  RunAtMicrotaskDepth(execution_context, 45, [&]() {
    v8::TryCatch try_catch(isolate);
    try_catch.SetVerbose(true);
    EXPECT_TRUE(V8ScriptRunner::CallFunction(sample_fn, execution_context,
                                             context->Global(), 0, nullptr,
                                             isolate)
                    .IsEmpty());
    ASSERT_TRUE(try_catch.HasCaught());
    overflow_exception = try_catch.Exception();
  });
  EXPECT_EQ(exception_str(overflow_exception),
            "RangeError: Maximum call stack size exceeded.");
  EXPECT_EQ(get_int("callCount"), 0);
  EXPECT_EQ(get_int("errorGetterCount"), 1);
  EXPECT_TRUE(get_bool("nestedForbiddenCheckCompleted"));

  // 2. Inside ScriptForbiddenScope at depth >= 44 and > 44, all V8ScriptRunner
  // entry points must reject script execution without lifting
  // ScriptForbiddenScope or dispatching 'error'.
  ASSERT_TRUE(context->Global()
                  ->Set(context, V8String(isolate, "expectScriptForbidden"),
                        v8::Boolean::New(isolate, true))
                  .FromJust());

  v8::Local<v8::Value> depth44_call_exception;
  v8::Local<v8::Value> depth44_ctor_exception;
  RunAtMicrotaskDepth(execution_context, 44, [&]() {
    ScriptForbiddenScope forbid_script;
    {
      v8::TryCatch try_catch(isolate);
      try_catch.SetVerbose(true);
      EXPECT_TRUE(V8ScriptRunner::CallFunction(sample_fn, execution_context,
                                               context->Global(), 0, nullptr,
                                               isolate)
                      .IsEmpty());
      EXPECT_TRUE(try_catch.HasCaught());
      depth44_call_exception = try_catch.Exception();
      EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    }
    {
      v8::TryCatch try_catch(isolate);
      try_catch.SetVerbose(true);
      EXPECT_TRUE(V8ScriptRunner::CallAsConstructor(
                      isolate, sample_ctor, execution_context, 0, nullptr)
                      .IsEmpty());
      EXPECT_TRUE(try_catch.HasCaught());
      depth44_ctor_exception = try_catch.Exception();
      EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    }
  });

  ClassicScript* forbidden_inline_script = ClassicScript::Create(
      "window.callCount++;", Url(), Url(), ScriptFetchOptions(),
      ScriptSourceLocationType::kInline);
  v8::Local<v8::Value> depth45_call_exception;
  v8::Local<v8::Value> depth45_ctor_exception;
  v8::Local<v8::Value> depth45_script_exception;
  RunAtMicrotaskDepth(execution_context, 45, [&]() {
    ScriptForbiddenScope forbid_script;
    {
      v8::TryCatch try_catch(isolate);
      try_catch.SetVerbose(true);
      EXPECT_TRUE(V8ScriptRunner::CallFunction(sample_fn, execution_context,
                                               context->Global(), 0, nullptr,
                                               isolate)
                      .IsEmpty());
      EXPECT_TRUE(try_catch.HasCaught());
      depth45_call_exception = try_catch.Exception();
      EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    }
    {
      v8::TryCatch try_catch(isolate);
      try_catch.SetVerbose(true);
      EXPECT_TRUE(V8ScriptRunner::CallAsConstructor(
                      isolate, sample_ctor, execution_context, 0, nullptr)
                      .IsEmpty());
      EXPECT_TRUE(try_catch.HasCaught());
      depth45_ctor_exception = try_catch.Exception();
      EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    }
    {
      ScriptEvaluationResult eval_result = V8ScriptRunner::CompileAndRunScript(
          script_state, forbidden_inline_script,
          ExecuteScriptPolicy::kExecuteScriptWhenScriptsDisabled,
          V8ScriptRunner::RethrowErrorsOption::DoNotRethrow());
      EXPECT_EQ(eval_result.GetResultType(),
                ScriptEvaluationResult::ResultType::kException);
      if (eval_result.GetResultType() ==
          ScriptEvaluationResult::ResultType::kException) {
        depth45_script_exception =
            eval_result.GetExceptionForClassicForTesting();
      }
      EXPECT_TRUE(ScriptForbiddenScope::IsScriptForbidden());
    }
  });

  EXPECT_EQ(exception_str(depth44_call_exception),
            "Error: Script execution is forbidden.");
  EXPECT_EQ(exception_str(depth44_ctor_exception),
            "Error: Script execution is forbidden.");
  EXPECT_EQ(exception_str(depth45_call_exception),
            "Error: Script execution is forbidden.");
  EXPECT_EQ(exception_str(depth45_ctor_exception),
            "Error: Script execution is forbidden.");
  EXPECT_EQ(exception_str(depth45_script_exception),
            "Error: Script execution is forbidden.");
  EXPECT_EQ(get_int("callCount"), 0);
  EXPECT_EQ(get_int("errorGetterCount"), 1);
  EXPECT_FALSE(get_bool("ranInForbiddenScope"));
}

TEST_F(V8ScriptRunnerTest, RecursionLimitEnforcedWhileMicrotasksDeferred) {
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();
  ExecutionContext* execution_context =
      ExecutionContext::From(scope.GetScriptState());

  v8::Local<v8::Function> nop =
      v8::Function::New(context,
                        [](const v8::FunctionCallbackInfo<v8::Value>&) {})
          .ToLocalChecked();

  scheduler::EventLoop::ScopedDeferMicrotasks defer_microtasks;
  v8::Local<v8::Value> overflow_exception;
  RunAtMicrotaskDepth(execution_context, 44, [&]() {
    v8::TryCatch try_catch(isolate);
    EXPECT_TRUE(V8ScriptRunner::CallFunction(nop, execution_context,
                                             context->Global(), 0, nullptr,
                                             isolate)
                    .IsEmpty());
    ASSERT_TRUE(try_catch.HasCaught());
    overflow_exception = try_catch.Exception();
  });
  ASSERT_FALSE(overflow_exception.IsEmpty());
  EXPECT_EQ(
      ToCoreString(isolate,
                   overflow_exception->ToString(context).ToLocalChecked()),
      "RangeError: Maximum call stack size exceeded.");
}

TEST_F(V8ScriptRunnerTest,
       LocalCompileHintsProducerContinuesAfterCachedScript) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kLocalCompileHints);
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  ScriptState* script_state = scope.GetScriptState();
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  auto& producer = scope.GetFrame().GetV8LocalCompileHintsProducer();

  ClassicScript* first_script =
      CreateScript(CreateResource(isolate, Utf8Encoding()));
  counter_++;
  ClassicScript* second_script =
      CreateScript(CreateResource(isolate, Utf8Encoding()));

  v8::Local<v8::Script> compiled_first;
  ASSERT_TRUE(V8ScriptRunner::CompileScript(
                  script_state, *first_script,
                  first_script->CreateScriptOrigin(isolate),
                  v8::ScriptCompiler::kProduceCompileHints,
                  v8::ScriptCompiler::kNoCacheBecauseCacheTooCold)
                  .ToLocal(&compiled_first));
  v8::Local<v8::Script> compiled_second;
  ASSERT_TRUE(V8ScriptRunner::CompileScript(
                  script_state, *second_script,
                  second_script->CreateScriptOrigin(isolate),
                  v8::ScriptCompiler::kProduceCompileHints,
                  v8::ScriptCompiler::kNoCacheBecauseCacheTooCold)
                  .ToLocal(&compiled_second));

  producer.RecordScript(execution_context, compiled_first, first_script);
  producer.RecordScript(execution_context, compiled_second, second_script);

  // Give the first script a V8 code cache before GenerateData runs.
  Vector<uint8_t> dummy_code_cache(16, 1);
  first_script->CacheHandler()->SetCachedMetadata(
      ExecutionContext::GetCodeCacheHostFromContext(execution_context),
      TagForCodeCache(first_script->CacheHandler()), dummy_code_cache);
  ASSERT_TRUE(V8CodeCache::HasCodeCache(first_script->CacheHandler()));
  ASSERT_FALSE(V8CodeCache::HasCompileHints(second_script->CacheHandler()));

  base::HistogramTester histogram_tester;
  producer.GenerateData(/*final_data=*/true);

  EXPECT_TRUE(V8CodeCache::HasCompileHints(second_script->CacheHandler()));
  histogram_tester.ExpectBucketCount(
      v8_compile_hints::kLocalCompileHintsObsoletedByCodeCacheHistogram, true,
      1);
  histogram_tester.ExpectBucketCount(
      v8_compile_hints::kLocalCompileHintsObsoletedByCodeCacheHistogram, false,
      1);
  histogram_tester.ExpectUniqueSample(
      v8_compile_hints::kLocalCompileHintsGeneratedHistogram,
      v8_compile_hints::LocalCompileHintsGenerated::kFinal, 1);
}

class V8IdleCodeCacheProductionTest : public V8ScriptRunnerTest {
 public:
  V8IdleCodeCacheProductionTest() = default;

  void SetUp() override {
    V8ScriptRunnerTest::SetUp();
    feature_list_.InitAndEnableFeature(features::kV8IdleCodeCacheProduction);
  }

 protected:
  explicit V8IdleCodeCacheProductionTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : V8ScriptRunnerTest(time_source) {}

  ClassicScript* CreateWarmScript(V8TestingScope& scope) {
    ClassicScript* classic_script =
        CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
    SetCacheTimeStamp(ExecutionContext::GetCodeCacheHostFromContext(
                          scope.GetExecutionContext()),
                      classic_script->CacheHandler());
    return classic_script;
  }
};

// Verifies Visit-2 warm scripts serialize synchronously when idle code cache
// production is explicitly disabled.
TEST_F(V8ScriptRunnerTest,
       IdleCodeCacheProductionDisabledSerializesSynchronously) {
  feature_list_.InitAndDisableFeature(features::kV8IdleCodeCacheProduction);
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();
  SetCacheTimeStamp(ExecutionContext::GetCodeCacheHostFromContext(
                        scope.GetExecutionContext()),
                    cache_handler);

  ScriptEvaluationResult result =
      RunClassicScript(scope.GetScriptState(), classic_script);

  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  EXPECT_TRUE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies Visit-1 cold scripts write only the timestamp and do not serialize
// bytecode during idle.
TEST_F(V8IdleCodeCacheProductionTest,
       IdleCodeCacheProductionLeavesVisit1ColdScriptUntouched) {
  V8TestingScope scope;
  ClassicScript* classic_script =
      CreateScript(CreateResource(scope.GetIsolate(), Utf8Encoding()));
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ScriptEvaluationResult result =
      RunClassicScript(scope.GetScriptState(), classic_script);
  RunIdleTasks();

  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  EXPECT_TRUE(cache_handler->GetCachedMetadata(
      TagForTimeStamp(cache_handler), CachedMetadataHandler::kAllowUnchecked));
  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies warm Visit-2 scripts defer code cache production off the critical
// path until idle rather than serializing synchronously after execution.
TEST_F(V8IdleCodeCacheProductionTest,
       IdleCodeCacheProductionDefersWarmProduceCacheToIdle) {
  V8TestingScope scope;
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ScriptEvaluationResult result =
      RunClassicScript(scope.GetScriptState(), classic_script);

  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));

  RunIdleTasks();

  EXPECT_TRUE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies pending idle callbacks exit safely without serializing if the owning
// window context is destroyed before idle runs.
TEST_F(V8IdleCodeCacheProductionTest,
       IdleCodeCacheProductionIgnoresDestroyedContextBeforeIdle) {
  Persistent<CachedMetadataHandler> cache_handler;
  {
    V8TestingScope scope;
    ClassicScript* classic_script = CreateWarmScript(scope);
    cache_handler = classic_script->CacheHandler();

    ASSERT_EQ(RunClassicScript(scope.GetScriptState(), classic_script)
                  .GetResultType(),
              ScriptEvaluationResult::ResultType::kSuccess);
  }

  RunIdleTasks();

  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies pending idle serialization is cleared when the execution context
// enters BFCache before the process-global idle callback runs.
TEST_F(V8IdleCodeCacheProductionTest,
       IdleCodeCacheProductionClearsPendingInBFCache) {
  V8TestingScope scope;
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ASSERT_EQ(
      RunClassicScript(scope.GetScriptState(), classic_script).GetResultType(),
      ScriptEvaluationResult::ResultType::kSuccess);
  scope.GetExecutionContext()->SetIsInBackForwardCache(true);

  RunIdleTasks();

  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies pending scripts are cleared if execution pauses before idle runs.
TEST_F(V8IdleCodeCacheProductionTest,
       IdleCodeCacheProductionClearsPendingWhenPaused) {
  V8TestingScope scope;
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ASSERT_EQ(
      RunClassicScript(scope.GetScriptState(), classic_script).GetResultType(),
      ScriptEvaluationResult::ResultType::kSuccess);
  scope.GetExecutionContext()->SetLifecycleState(
      mojom::blink::FrameLifecycleState::kPaused);

  RunIdleTasks();

  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

class V8IdleCodeCacheProductionMockTimeTest
    : public V8IdleCodeCacheProductionTest {
 protected:
  V8IdleCodeCacheProductionMockTimeTest()
      : V8IdleCodeCacheProductionTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Verifies idle serialization defers while HTML parsing is active and runs once
// parsing finishes after the deferral timer fires.
TEST_F(V8IdleCodeCacheProductionMockTimeTest, DefersWhileDocumentIsParsing) {
  V8TestingScope scope;
  Document& document = scope.GetDocument();
  document.SetParsingState(Document::kParsing);
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ASSERT_EQ(
      RunClassicScript(scope.GetScriptState(), classic_script).GetResultType(),
      ScriptEvaluationResult::ResultType::kSuccess);
  RunIdleTasks();
  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
  document.SetParsingState(Document::kFinishedParsing);
  task_environment_.FastForwardBy(base::Milliseconds(200));
  RunIdleTasks();

  EXPECT_TRUE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies pending scripts are dropped if HTML parsing exceeds the maximum
// parse-deferral retry bound (50 x 200ms).
TEST_F(V8IdleCodeCacheProductionMockTimeTest,
       DropsPendingAfterMaxParseDeferRetries) {
  V8TestingScope scope;
  Document& document = scope.GetDocument();
  document.SetParsingState(Document::kParsing);
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ASSERT_EQ(
      RunClassicScript(scope.GetScriptState(), classic_script).GetResultType(),
      ScriptEvaluationResult::ResultType::kSuccess);
  for (int i = 0; i <= 50; ++i) {
    RunIdleTasks();
    task_environment_.FastForwardBy(base::Milliseconds(200));
  }
  document.SetParsingState(Document::kFinishedParsing);
  RunIdleTasks();

  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies pending parse-deferral callbacks are invalidated when the owning
// context is destroyed before the timer fires.
TEST_F(V8IdleCodeCacheProductionMockTimeTest,
       ClearsPendingParseTimerOnContextDestroyed) {
  V8TestingScope scope;
  Document& document = scope.GetDocument();
  document.SetParsingState(Document::kParsing);
  ClassicScript* classic_script = CreateWarmScript(scope);
  CachedMetadataHandler* cache_handler = classic_script->CacheHandler();

  ASSERT_EQ(
      RunClassicScript(scope.GetScriptState(), classic_script).GetResultType(),
      ScriptEvaluationResult::ResultType::kSuccess);
  RunIdleTasks();
  scope.GetExecutionContext()->NotifyContextDestroyed();
  document.SetParsingState(Document::kFinishedParsing);
  task_environment_.FastForwardBy(base::Milliseconds(200));

  RunIdleTasks();

  EXPECT_FALSE(V8CodeCache::HasCodeCache(
      cache_handler, CachedMetadataHandler::kAllowUnchecked));
}

// Verifies Visit-2 scripts fall back to synchronous serialization when the
// pending idle queue reaches its capacity limit instead of being dropped.
TEST_F(V8IdleCodeCacheProductionMockTimeTest, FallsBackToSyncWhenQueueFull) {
  V8TestingScope scope;
  Document& document = scope.GetDocument();
  document.SetParsingState(Document::kParsing);
  for (int i = 0; i < 128; ++i) {
    counter_++;
    ClassicScript* queued_script = CreateWarmScript(scope);
    ASSERT_EQ(
        RunClassicScript(scope.GetScriptState(), queued_script).GetResultType(),
        ScriptEvaluationResult::ResultType::kSuccess);
    ASSERT_FALSE(V8CodeCache::HasCodeCache(
        queued_script->CacheHandler(), CachedMetadataHandler::kAllowUnchecked));
  }
  counter_++;
  ClassicScript* overflow_script = CreateWarmScript(scope);
  CachedMetadataHandler* overflow_handler = overflow_script->CacheHandler();

  ScriptEvaluationResult result =
      RunClassicScript(scope.GetScriptState(), overflow_script);

  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  EXPECT_TRUE(V8CodeCache::HasCodeCache(
      overflow_handler, CachedMetadataHandler::kAllowUnchecked));
}

}  // namespace

}  // namespace blink
