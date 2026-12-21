// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/webui_jank_monitor.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "gin/converter.h"
#include "gin/function_template.h"
#include "gin/public/isolate_holder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-message.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-persistent-handle.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-script.h"
#include "v8/include/v8-template.h"

namespace content {

namespace {

using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

constexpr base::TimeDelta kTestThreshold = base::Milliseconds(5);

}  // namespace

class WebUIJankMonitorTest : public testing::Test {
 public:
  WebUIJankMonitorTest()
      : isolate_holder_(task_environment_.GetMainThreadTaskRunner(),
                        gin::IsolateHolder::IsolateType::kTest),
        isolate_scope_(isolate_holder_.isolate()),
        isolate_(isolate_holder_.isolate()) {}

 protected:
  void SetUp() override {
    // Match Blink's main-thread isolate policy (`V8Initializer`) so unit tests
    // enforce explicit `v8::MicrotasksScope` coverage.
    isolate_->SetMicrotasksPolicy(v8::MicrotasksPolicy::kScoped);
    v8::HandleScope handle_scope(isolate_);
    v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(isolate_);
    global->Set(isolate_, "isJankCaptured",
                gin::CreateFunctionTemplate(
                    isolate_, base::BindRepeating(
                                  &WebUIJankMonitorTest::PollForJankCapture,
                                  base::Unretained(this))));
    global->Set(
        isolate_, "runHostHook",
        gin::CreateFunctionTemplate(
            isolate_, base::BindRepeating(&WebUIJankMonitorTest::RunHostHook,
                                          base::Unretained(this))));
    context_.Reset(isolate_, v8::Context::New(isolate_, nullptr, global));
  }

  void TearDown() override {
    host_hook_.Reset();
    context_.Reset();
  }

  void RunScript(std::string_view source_str, std::string_view script_name) {
    v8::HandleScope handle_scope(isolate_);
    v8::Local<v8::Context> context = context_.Get(isolate_);
    v8::Context::Scope context_scope(context);
    v8::MicrotasksScope microtasks_scope(context,
                                         v8::MicrotasksScope::kRunMicrotasks);
    v8::TryCatch try_catch(isolate_);
    v8::ScriptOrigin origin(gin::StringToV8(isolate_, script_name));
    v8::Local<v8::Script> script =
        v8::Script::Compile(context, gin::StringToV8(isolate_, source_str),
                            &origin)
            .ToLocalChecked();
    EXPECT_FALSE(script->Run(context).IsEmpty());
    EXPECT_FALSE(try_catch.HasCaught());
  }

  void PostScriptTask(std::string_view source_str,
                      std::string_view script_name,
                      const WebUIJankMonitor* monitor = nullptr,
                      base::OnceClosure done = {}) {
    base::OnceClosure task = base::BindOnce(
        [](WebUIJankMonitorTest* self, std::string source, std::string name,
           const WebUIJankMonitor* expected_monitor) {
          base::AutoReset<raw_ptr<const WebUIJankMonitor>> reset_monitor(
              &self->active_monitor_, expected_monitor);
          base::AutoReset<base::TimeTicks> reset_deadline(&self->poll_deadline_,
                                                          base::TimeTicks());
          self->RunScript(source, name);
        },
        base::Unretained(this), std::string(source_str),
        std::string(script_name), base::Unretained(monitor));
    if (done) {
      task = std::move(task).Then(std::move(done));
    }
    task_environment_.GetMainThreadTaskRunner()->PostTask(FROM_HERE,
                                                          std::move(task));
  }

  void PostJankyScriptTask(const WebUIJankMonitor& monitor,
                           std::string_view fn_name = "spinUntilInterrupted",
                           std::string_view script_name = "jank_test.js",
                           base::OnceClosure done = {}) {
    PostScriptTask(base::StrCat({"function ", fn_name,
                                 "() {\n"
                                 "  while (!isJankCaptured()) {\n"
                                 "    for (let i = 0; i < 200; ++i) {}\n"
                                 "  }\n"
                                 "}\n",
                                 fn_name, "();\n"}),
                   script_name, &monitor, std::move(done));
  }

  void WaitForPendingInterrupt(const WebUIJankMonitor& monitor) {
    const base::TimeTicks deadline =
        base::subtle::TimeTicksNowIgnoringOverride() +
        TestTimeouts::action_timeout();
    while (!monitor.HasPendingInterruptForTesting() &&
           base::subtle::TimeTicksNowIgnoringOverride() < deadline) {
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
    EXPECT_TRUE(monitor.HasPendingInterruptForTesting());
  }

  bool PollForJankCapture() {
    CHECK(active_monitor_);
    if (active_monitor_->HasCapturedJankForCurrentTaskForTesting()) {
      poll_deadline_ = base::TimeTicks();
      return true;
    }
    const base::TimeTicks real_now =
        base::subtle::TimeTicksNowIgnoringOverride();
    if (poll_deadline_.is_null()) {
      poll_deadline_ = real_now + TestTimeouts::action_timeout();
      if (!active_monitor_->HasPendingInterruptForTesting()) {
        task_environment_.AdvanceClock(kTestThreshold * 2);
      }
    } else if (real_now >= poll_deadline_) {
      poll_deadline_ = base::TimeTicks();
      ADD_FAILURE() << "Timed out waiting for WebUIJankMonitor interrupt";
      return true;
    }
    base::PlatformThread::Sleep(base::Milliseconds(1));
    return false;
  }

  void RunHostHook() {
    if (host_hook_) {
      std::move(host_hook_).Run();
    }
  }

  void InvokeOnInterruptForTesting() {
    WebUIJankMonitor::OnInterrupt(isolate_, /*data=*/nullptr);
  }

  // Drains all currently queued main-thread tasks plus any follow-up task
  // posted by their `DidProcessTask()` hooks (such as `InvokeCallback`).
  void FlushMainThread() {
    base::RunLoop first_hop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, first_hop.QuitClosure());
    first_hop.Run();

    base::RunLoop second_hop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, second_hop.QuitClosure());
    second_hop.Run();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  gin::IsolateHolder isolate_holder_;
  v8::Isolate::Scope isolate_scope_;
  const raw_ptr<v8::Isolate> isolate_;
  v8::Global<v8::Context> context_;

  raw_ptr<const WebUIJankMonitor> active_monitor_ = nullptr;
  base::TimeTicks poll_deadline_;
  base::OnceClosure host_hook_;
};

TEST_F(WebUIJankMonitorTest, ThresholdClamping) {
  {
    WebUIJankMonitor default_monitor(
        isolate_, task_environment_.GetMainThreadTaskRunner());
    EXPECT_EQ(WebUIJankMonitor::kDefaultThreshold,
              default_monitor.threshold_for_testing());
  }

  static constexpr std::pair<base::TimeDelta, base::TimeDelta> kCases[] = {
      {base::Milliseconds(15), base::Milliseconds(15)},
      {base::TimeDelta(), WebUIJankMonitor::kMinThreshold},
      {base::Milliseconds(-10), WebUIJankMonitor::kMinThreshold},
      {base::Hours(10), WebUIJankMonitor::kMaxThreshold},
      {base::TimeDelta::Max(), WebUIJankMonitor::kMaxThreshold},
  };
  for (const auto& [input, expected] : kCases) {
    WebUIJankMonitor monitor(isolate_,
                             task_environment_.GetMainThreadTaskRunner(),
                             WebUIJankMonitor::JankCallback(), input);
    EXPECT_EQ(expected, monitor.threshold_for_testing());
  }
}

TEST_F(WebUIJankMonitorTest, FastTaskDoesNotTriggerJankCallback) {
  bool callback_invoked = false;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double, std::vector<std::string>) { callback_invoked = true; }),
      kTestThreshold);

  PostScriptTask("globalThis.fastResult = 1 + 1;", "fast_script.js");
  FlushMainThread();
  EXPECT_FALSE(callback_invoked);
}

TEST_F(WebUIJankMonitorTest, CapturesNamedAnonymousAndUnknownFramesOnJank) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  int jank_call_count = 0;
  double jank_duration = 0.0;
  std::vector<std::string> jank_stack;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double duration, std::vector<std::string> stack) {
            ++jank_call_count;
            jank_duration = duration;
            jank_stack = std::move(stack);
            run_loop.Quit();
          }),
      kTestThreshold);

  // Define the leaf helper inside an unnamed script so V8 reports an empty
  // script resource name, exercising `<unknown>` alongside `<anonymous>` and
  // named frames in `CaptureCurrentStackTrace`.
  RunScript(
      "globalThis.unknownOriginSpin = function unknownOriginSpin() {\n"
      "  while (!isJankCaptured()) {\n"
      "    for (let i = 0; i < 200; ++i) {}\n"
      "  }\n"
      "};\n",
      /*script_name=*/"");

  PostScriptTask(
      "function testJankyEntry() {\n"
      "  (() => globalThis.unknownOriginSpin())();\n"
      "}\n"
      "testJankyEntry();\n",
      "chrome://settings/settings.js", &monitor);
  run_loop.Run();

  EXPECT_EQ(1, jank_call_count);
  EXPECT_GE(jank_duration, 10.0);
  ASSERT_GE(jank_stack.size(), 3u);
  EXPECT_THAT(jank_stack[0], HasSubstr("unknownOriginSpin (<unknown>:"));
  EXPECT_THAT(jank_stack[1],
              HasSubstr("<anonymous> (chrome://settings/settings.js:"));
  EXPECT_THAT(jank_stack[2],
              HasSubstr("testJankyEntry (chrome://settings/settings.js:"));
  histogram_tester.ExpectUniqueSample(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kStackCaptured, 1);
}

TEST_F(WebUIJankMonitorTest, MidTaskReplacementStopsFirstAndStartsSecond) {
  int first_call_count = 0;
  auto first_monitor = std::make_unique<WebUIJankMonitor>(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double, std::vector<std::string>) { ++first_call_count; }),
      kTestThreshold);

  base::RunLoop second_jank_loop;
  int second_call_count = 0;
  std::unique_ptr<WebUIJankMonitor> second_monitor;
  // Destroy `first_monitor` and create `second_monitor` *mid-task* (just like
  // calling `chrome.webUIJankMonitor.start()` from JS), exercising
  // `DidProcessTask()`'s empty-`active_tasks_` guard when the creation task
  // finishes, then verify `second_monitor` captures subsequent janky tasks.
  host_hook_ = base::BindLambdaForTesting([&]() {
    first_monitor.reset();
    second_monitor = std::make_unique<WebUIJankMonitor>(
        isolate_, task_environment_.GetMainThreadTaskRunner(),
        base::BindLambdaForTesting([&](double, std::vector<std::string>) {
          ++second_call_count;
          second_jank_loop.Quit();
        }),
        kTestThreshold);
  });
  PostScriptTask("runHostHook();", "replace_mid_task.js");
  FlushMainThread();
  ASSERT_NE(nullptr, second_monitor);

  PostJankyScriptTask(*second_monitor, "secondMonitorJank",
                      "replacement_test.js");
  second_jank_loop.Run();

  EXPECT_EQ(0, first_call_count);
  EXPECT_EQ(1, second_call_count);
}

TEST_F(WebUIJankMonitorTest, DestroyingMonitorCancelsPendingJankCallback) {
  int callback_count = 0;
  auto monitor = std::make_unique<WebUIJankMonitor>(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double, std::vector<std::string>) { ++callback_count; }),
      kTestThreshold);

  PostJankyScriptTask(*monitor, "jankBeforeDestroy", "cancel_test.js");
  // Runs before `InvokeCallback`, which is appended when `PostJankyScriptTask`
  // finishes `DidProcessTask()`.
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() { monitor.reset(); }));

  FlushMainThread();
  EXPECT_EQ(nullptr, monitor);
  EXPECT_EQ(0, callback_count);
}

TEST_F(WebUIJankMonitorTest, StaleInterruptAfterMonitorDestructionIsSafeNoOp) {
  base::HistogramTester histogram_tester;
  int callback_count = 0;
  auto monitor = std::make_unique<WebUIJankMonitor>(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double, std::vector<std::string>) { ++callback_count; }),
      kTestThreshold);

  // Queue a real V8 interrupt without entering JS, then destroy `monitor`
  // while `&WebUIJankMonitor::OnInterrupt` is still pending in `isolate_`.
  base::RunLoop interrupt_loop;
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        task_environment_.AdvanceClock(kTestThreshold * 2);
        WaitForPendingInterrupt(*monitor);
        interrupt_loop.Quit();
      }));
  interrupt_loop.Run();
  ASSERT_TRUE(monitor->HasPendingInterruptForTesting());
  monitor.reset();

  PostScriptTask("globalThis.afterDestroy = 1 + 1;", "after_destroy.js");
  FlushMainThread();
  EXPECT_EQ(0, callback_count);
  histogram_tester.ExpectUniqueSample(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kNoActiveMonitor, 1);
}

TEST_F(WebUIJankMonitorTest, DestroyingMonitorInsideCallbackIsSafe) {
  base::RunLoop run_loop;
  bool callback_ran = false;
  std::unique_ptr<WebUIJankMonitor> monitor;
  monitor = std::make_unique<WebUIJankMonitor>(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](double, std::vector<std::string>) {
        callback_ran = true;
        monitor.reset();
        run_loop.Quit();
      }),
      kTestThreshold);

  PostJankyScriptTask(*monitor, "reentrantJank", "reentrant_destroy_test.js");
  run_loop.Run();

  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(nullptr, monitor);
}

TEST_F(WebUIJankMonitorTest, SlowJankCallbackDoesNotTriggerRecursiveReport) {
  base::RunLoop run_loop;
  int jank_call_count = 0;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](double, std::vector<std::string>) {
        ++jank_call_count;
        task_environment_.AdvanceClock(base::Milliseconds(20));
        base::PlatformThread::Sleep(base::Milliseconds(10));
        RunScript("for (let i = 0; i < 1000; ++i) {}", "cb_work.js");
        run_loop.Quit();
      }),
      kTestThreshold);

  PostJankyScriptTask(monitor, "initialJankyWork", "self_jank_test.js");
  run_loop.Run();
  FlushMainThread();

  EXPECT_EQ(1, jank_call_count);
}

TEST_F(WebUIJankMonitorTest, LongNonJsTaskDrainsStaleInterruptWithoutReport) {
  base::HistogramTester histogram_tester;
  base::RunLoop jank_loop;
  int jank_call_count = 0;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting([&](double, std::vector<std::string>) {
        ++jank_call_count;
        jank_loop.Quit();
      }),
      kTestThreshold);

  // 1. A long pure-C++ task queues a V8 interrupt but finishes with no report.
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        task_environment_.AdvanceClock(base::Milliseconds(10));
        WaitForPendingInterrupt(monitor);
      }));
  FlushMainThread();
  EXPECT_TRUE(monitor.HasPendingInterruptForTesting());
  EXPECT_EQ(0, jank_call_count);

  // 2. The next fast JS task drains the stale V8 interrupt cleanly.
  PostScriptTask("globalThis.fastAfterCpp = 1 + 1;", "fast_after_cpp.js");
  FlushMainThread();
  EXPECT_FALSE(monitor.HasPendingInterruptForTesting());
  EXPECT_EQ(0, jank_call_count);
  histogram_tester.ExpectUniqueSample(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kTaskBelowThreshold, 1);

  // 3. A subsequent janky JS task still gets interrupted and reported.
  PostJankyScriptTask(monitor, "jankAfterStaleDrain", "fresh_jank.js");
  jank_loop.Run();
  EXPECT_EQ(1, jank_call_count);
  histogram_tester.ExpectBucketCount(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kTaskBelowThreshold, 1);
  histogram_tester.ExpectBucketCount(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kStackCaptured, 1);
  histogram_tester.ExpectTotalCount("WebUI.JankMonitor.InterruptResult", 2);
}

TEST_F(WebUIJankMonitorTest, RearmsOverdueOuterTaskAfterNestedRunLoopDrainsV8) {
  base::RunLoop run_loop;
  std::vector<std::pair<double, std::vector<std::string>>> reports;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double duration, std::vector<std::string> stack) {
            reports.emplace_back(duration, std::move(stack));
            run_loop.Quit();
          }),
      kTestThreshold);

  bool inner_js_ran = false;
  host_hook_ = base::BindLambdaForTesting([&]() {
    // 1. Exceed `threshold` inside `outerJankyAfterNestedLoop` and wait for
    // `Watchdog` to queue the V8 interrupt.
    task_environment_.AdvanceClock(base::Milliseconds(10));
    WaitForPendingInterrupt(monitor);

    // 2. Run a fast inner JS task inside a nested `RunLoop`, draining the
    // pending V8 interrupt while the inner task is on top of `active_tasks_`.
    base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
    PostScriptTask("globalThis.inner = 1 + 1;", "inner.js", /*monitor=*/nullptr,
                   base::BindLambdaForTesting([&]() {
                     inner_js_ran = true;
                     nested_loop.Quit();
                   }));
    nested_loop.Run();

    // 3. `DidProcessTask` must synchronously re-queue the V8 interrupt for
    // the still-uncaptured overdue outer task before returning to its JS loop.
    EXPECT_TRUE(monitor.HasPendingInterruptForTesting());
  });

  // `Watchdog` is already dormant, so `isJankCaptured` only becomes true
  // because `DidProcessTask` re-queued the V8 interrupt via
  // `Watchdog::PopTask`.
  PostScriptTask(
      "function outerJankyAfterNestedLoop() {\n"
      "  runHostHook();\n"
      "  while (!isJankCaptured()) { for (let i = 0; i < 200; ++i) {} }\n"
      "}\n"
      "outerJankyAfterNestedLoop();\n",
      "nested_test.js", &monitor);
  run_loop.Run();

  EXPECT_TRUE(inner_js_ran);
  ASSERT_EQ(1u, reports.size());
  EXPECT_GE(reports[0].first, 10.0);
  ASSERT_FALSE(reports[0].second.empty());
  EXPECT_THAT(reports[0].second.front(),
              HasSubstr("outerJankyAfterNestedLoop (nested_test.js:"));
}

TEST_F(WebUIJankMonitorTest, InterruptOutsideV8ContextIsIgnored) {
  base::HistogramTester histogram_tester;
  int callback_count = 0;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double, std::vector<std::string>) { ++callback_count; }),
      kTestThreshold);

  // Simulate V8 draining a queued API interrupt from a C++ task where no
  // `v8::Context` is entered (e.g., `TracingCpuProfilerImpl` flushing
  // interrupts).
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        ASSERT_FALSE(isolate_->InContext());
        task_environment_.AdvanceClock(kTestThreshold * 2);
        WaitForPendingInterrupt(monitor);
        InvokeOnInterruptForTesting();
        EXPECT_FALSE(monitor.HasPendingInterruptForTesting());
        EXPECT_FALSE(monitor.HasCapturedJankForCurrentTaskForTesting());
      }));
  FlushMainThread();

  EXPECT_EQ(0, callback_count);
  histogram_tester.ExpectUniqueSample(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kNotInContext, 1);
}

TEST_F(WebUIJankMonitorTest,
       InterruptInContextWithoutJsFramesReportsEmptyStack) {
  base::HistogramTester histogram_tester;
  std::vector<std::pair<double, std::vector<std::string>>> reports;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double duration, std::vector<std::string> stack) {
            reports.emplace_back(duration, std::move(stack));
          }),
      kTestThreshold);

  // Simulate V8 draining a queued API interrupt while a `v8::Context` is
  // entered but no JS frames are on the stack: the task is still reported with
  // an empty stack trace and recorded under `kEmptyStackTrace`.
  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        v8::HandleScope handle_scope(isolate_);
        v8::Context::Scope context_scope(context_.Get(isolate_));
        ASSERT_TRUE(isolate_->InContext());
        task_environment_.AdvanceClock(kTestThreshold * 2);
        WaitForPendingInterrupt(monitor);
        InvokeOnInterruptForTesting();
        EXPECT_FALSE(monitor.HasPendingInterruptForTesting());
        EXPECT_TRUE(monitor.HasCapturedJankForCurrentTaskForTesting());
      }));
  FlushMainThread();

  ASSERT_EQ(1u, reports.size());
  EXPECT_GE(reports[0].first, 10.0);
  EXPECT_THAT(reports[0].second, IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kEmptyStackTrace, 1);
}

TEST_F(WebUIJankMonitorTest,
       CapturingJankInNestedTaskDisarmsEnclosingOuterTask) {
  base::HistogramTester histogram_tester;
  std::vector<std::pair<double, std::vector<std::string>>> reports;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double duration, std::vector<std::string> stack) {
            reports.emplace_back(duration, std::move(stack));
          }),
      kTestThreshold);

  host_hook_ = base::BindLambdaForTesting([&]() {
    // 1. Capturing jank in a nested task disarms all enclosing tasks on both
    // `Watchdog`'s deadline stack and `active_tasks_`.
    base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
    PostJankyScriptTask(monitor, "innerJank", "inner_jank.js",
                        nested_loop.QuitClosure());
    nested_loop.Run();
    EXPECT_FALSE(monitor.HasPendingInterruptForTesting());
    EXPECT_FALSE(monitor.HasCapturedJankForCurrentTaskForTesting());

    // 2. A subsequent long non-JS nested task queues a stale V8 interrupt that
    // remains pending when `outerTask` resumes JS. Because `outerTask` was
    // also marked disarmed in `active_tasks_`, draining that interrupt must
    // skip `outerTask` instead of reporting it.
    base::RunLoop cpp_nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          task_environment_.AdvanceClock(kTestThreshold * 2);
          WaitForPendingInterrupt(monitor);
          cpp_nested_loop.Quit();
        }));
    cpp_nested_loop.Run();
    EXPECT_TRUE(monitor.HasPendingInterruptForTesting());
  });

  PostScriptTask(
      "function outerTask() {\n"
      "  runHostHook();\n"
      "  globalThis.outerAfterHook = 0;\n"
      "  for (let i = 0; i < 200; ++i) { globalThis.outerAfterHook += i; }\n"
      "}\n"
      "outerTask();\n",
      "outer_task.js", &monitor);
  FlushMainThread();

  EXPECT_FALSE(monitor.HasPendingInterruptForTesting());
  ASSERT_EQ(1u, reports.size());
  EXPECT_GE(reports[0].first, 10.0);
  ASSERT_THAT(reports[0].second, Not(IsEmpty()));
  EXPECT_THAT(reports[0].second.front(),
              HasSubstr("innerJank (inner_jank.js:"));
  histogram_tester.ExpectBucketCount(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kStackCaptured, 1);
  histogram_tester.ExpectBucketCount(
      "WebUI.JankMonitor.InterruptResult",
      WebUIJankMonitor::InterruptResult::kAlreadyCapturedForTask, 1);
  histogram_tester.ExpectTotalCount("WebUI.JankMonitor.InterruptResult", 2);
}

TEST_F(WebUIJankMonitorTest, RestoresOuterDeadlineAfterFastNestedTask) {
  base::RunLoop run_loop;
  std::vector<std::pair<double, std::vector<std::string>>> reports;
  WebUIJankMonitor monitor(
      isolate_, task_environment_.GetMainThreadTaskRunner(),
      base::BindLambdaForTesting(
          [&](double duration, std::vector<std::string> stack) {
            reports.emplace_back(duration, std::move(stack));
            run_loop.Quit();
          }),
      kTestThreshold);

  bool inner_ran = false;
  host_hook_ = base::BindLambdaForTesting([&]() {
    // Run a fast nested task at t = 2ms (< kTestThreshold = 5ms). Its
    // `WillProcessTask` pushes a 7ms deadline onto `Watchdog`'s stack; on exit
    // at t = 2ms, `DidProcessTask` pops it back to the outer 5ms deadline
    // without queuing an immediate interrupt. Advancing another 3ms to t = 5ms
    // (< 7ms) must then trigger `Watchdog` on the restored outer deadline.
    task_environment_.AdvanceClock(base::Milliseconds(2));
    base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
    PostScriptTask("globalThis.fastInner = 1 + 1;", "fast_inner.js",
                   /*monitor=*/nullptr, base::BindLambdaForTesting([&]() {
                     inner_ran = true;
                     nested_loop.Quit();
                   }));
    nested_loop.Run();
    EXPECT_FALSE(monitor.HasPendingInterruptForTesting());

    task_environment_.AdvanceClock(base::Milliseconds(3));
    WaitForPendingInterrupt(monitor);
  });

  PostScriptTask(
      "function outerJankAfterFastInner() {\n"
      "  runHostHook();\n"
      "  while (!isJankCaptured()) { for (let i = 0; i < 200; ++i) {} }\n"
      "}\n"
      "outerJankAfterFastInner();\n",
      "outer_after_fast_inner.js", &monitor);
  run_loop.Run();

  EXPECT_TRUE(inner_ran);
  ASSERT_EQ(1u, reports.size());
  EXPECT_DOUBLE_EQ(5.0, reports[0].first);
  ASSERT_THAT(reports[0].second, Not(IsEmpty()));
  EXPECT_THAT(reports[0].second.front(),
              HasSubstr("outerJankAfterFastInner (outer_after_fast_inner.js:"));
}

}  // namespace content
