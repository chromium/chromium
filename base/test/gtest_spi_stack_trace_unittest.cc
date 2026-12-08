// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <string>

#include "base/debug/stack_trace.h"
#include "base/functional/bind.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/thread.h"
#include "testing/gtest/include/gtest/gtest-spi.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {
namespace {

bool IsSuppressedOnThread(Thread& thread) {
  bool suppressed = false;
  WaitableEvent done;
  thread.task_runner()->PostTask(
      FROM_HERE, BindOnce(
                     [](bool* out_suppressed, WaitableEvent* event) {
                       *out_suppressed = ::testing::internal::
                           IsGTestStackTraceSuppressedForCurrentThread();
                       event->Signal();
                     },
                     &suppressed, &done));
  done.Wait();
  return suppressed;
}

TEST(GTestSpiStackTraceTest, BaselineStackTraceAvailableWhenSymbolizing) {
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
  if (debug::StackTrace::WillSymbolizeToStreamForTesting() &&
      GTEST_FLAG_GET(stack_trace_depth) > 0) {
    EXPECT_FALSE(
        ::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty());
  }
}

TEST(GTestSpiStackTraceTest, ExpectNonFatalFailureSuppressesStackTrace) {
  bool suppressed_inside = false;
  bool suppressed_in_substr = true;
  std::string stack_inside = "sentinel";

  EXPECT_NONFATAL_FAILURE(
      {
        suppressed_inside =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        stack_inside = ::testing::internal::GetCurrentOsStackTraceExceptTop(0);
        ADD_FAILURE() << "expected non-fatal failure";
      },
      ([&]() {
        suppressed_in_substr =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        return "expected non-fatal failure";
      }()));

  EXPECT_FALSE(suppressed_in_substr);
  EXPECT_TRUE(suppressed_inside);
  EXPECT_TRUE(stack_inside.empty());
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(GTestSpiStackTraceTest, ExpectFatalFailureSuppressesStackTrace) {
  static bool suppressed_inside = false;
  static bool stack_empty_inside = false;
  bool suppressed_in_substr = true;
  suppressed_inside = false;
  stack_empty_inside = false;

  EXPECT_FATAL_FAILURE(
      {
        suppressed_inside =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        stack_empty_inside =
            ::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty();
        FAIL() << "expected fatal failure";
      },
      ([&]() {
        suppressed_in_substr =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        return "expected fatal failure";
      }()));

  EXPECT_FALSE(suppressed_in_substr);
  EXPECT_TRUE(suppressed_inside);
  EXPECT_TRUE(stack_empty_inside);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(GTestSpiStackTraceTest,
     ExpectNonFatalFailureOnAllThreadsSuppressesAcrossThreads) {
  Thread worker("GTestSpiStackTraceWorker");
  ASSERT_TRUE(worker.Start());

  bool worker_suppressed = false;
  std::string worker_stack = "sentinel";

  EXPECT_NONFATAL_FAILURE_ON_ALL_THREADS(
      {
        WaitableEvent done;
        worker.task_runner()->PostTask(
            FROM_HERE,
            BindOnce(
                [](bool* suppressed, std::string* stack, WaitableEvent* event) {
                  *suppressed = ::testing::internal::
                      IsGTestStackTraceSuppressedForCurrentThread();
                  *stack =
                      ::testing::internal::GetCurrentOsStackTraceExceptTop(0);
                  ADD_FAILURE() << "expected cross-thread failure";
                  event->Signal();
                },
                &worker_suppressed, &worker_stack, &done));
        done.Wait();
      },
      "expected cross-thread failure");

  EXPECT_TRUE(worker_suppressed);
  EXPECT_TRUE(worker_stack.empty());
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
  EXPECT_FALSE(IsSuppressedOnThread(worker));
}

TEST(GTestSpiStackTraceTest,
     ExpectFatalFailureOnAllThreadsSuppressesAcrossThreads) {
  static Thread* worker_ptr = nullptr;
  static bool worker_suppressed = false;
  static bool worker_stack_empty = false;

  Thread worker("GTestSpiStackTraceFatalWorker");
  ASSERT_TRUE(worker.Start());
  worker_ptr = &worker;
  worker_suppressed = false;
  worker_stack_empty = false;

  EXPECT_FATAL_FAILURE_ON_ALL_THREADS(
      {
        WaitableEvent done;
        worker_ptr->task_runner()->PostTask(
            FROM_HERE,
            BindOnce(
                [](WaitableEvent* event) {
                  worker_suppressed = ::testing::internal::
                      IsGTestStackTraceSuppressedForCurrentThread();
                  worker_stack_empty =
                      ::testing::internal::GetCurrentOsStackTraceExceptTop(0)
                          .empty();
                  auto fail_fn = []() {
                    FAIL() << "expected cross-thread fatal failure";
                  };
                  fail_fn();
                  event->Signal();
                },
                &done));
        done.Wait();
      },
      "expected cross-thread fatal failure");

  worker_ptr = nullptr;
  EXPECT_TRUE(worker_suppressed);
  EXPECT_TRUE(worker_stack_empty);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
  EXPECT_FALSE(IsSuppressedOnThread(worker));
}

TEST(GTestSpiStackTraceTest,
     SingleThreadExpectFailureDoesNotSuppressOtherThreads) {
  Thread worker("GTestSpiStackTraceOtherThread");
  ASSERT_TRUE(worker.Start());

  bool worker_suppressed = true;
  EXPECT_NONFATAL_FAILURE(
      {
        EXPECT_TRUE(
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
        worker_suppressed = IsSuppressedOnThread(worker);
        ADD_FAILURE() << "expected single-thread failure";
      },
      "expected single-thread failure");

  EXPECT_FALSE(worker_suppressed);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(GTestSpiStackTraceTest, NestedExpectNonFatalFailuresPreserveSuppression) {
  bool suppressed_after_inner = false;

  EXPECT_NONFATAL_FAILURE(
      {
        []() {
          EXPECT_NONFATAL_FAILURE(
              { ADD_FAILURE() << "inner failure"; }, "inner failure");
        }();
        suppressed_after_inner =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        ADD_FAILURE() << "outer failure";
      },
      "outer failure");

  EXPECT_TRUE(suppressed_after_inner);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(GTestSpiStackTraceTest, NestedExpectFatalFailuresPreserveSuppression) {
  static bool suppressed_after_inner = false;
  suppressed_after_inner = false;

  EXPECT_FATAL_FAILURE(
      {
        EXPECT_FATAL_FAILURE(
            { FAIL() << "inner fatal failure"; }, "inner fatal failure");
        suppressed_after_inner =
            ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread();
        FAIL() << "outer fatal failure";
      },
      "outer fatal failure");

  EXPECT_TRUE(suppressed_after_inner);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
}

TEST(GTestSpiStackTraceTest,
     NestedExpectFatalFailuresOnAllThreadsPreserveSuppression) {
  static Thread* worker_ptr = nullptr;
  static bool worker_suppressed_after_inner = false;

  Thread worker("GTestSpiStackTraceNestedFatalWorker");
  ASSERT_TRUE(worker.Start());
  worker_ptr = &worker;
  worker_suppressed_after_inner = false;

  EXPECT_FATAL_FAILURE_ON_ALL_THREADS(
      {
        EXPECT_FATAL_FAILURE_ON_ALL_THREADS(
            { FAIL() << "inner all-threads fatal failure"; },
            "inner all-threads fatal failure");
        worker_suppressed_after_inner = IsSuppressedOnThread(*worker_ptr);
        FAIL() << "outer all-threads fatal failure";
      },
      "outer all-threads fatal failure");

  worker_ptr = nullptr;
  EXPECT_TRUE(worker_suppressed_after_inner);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
  EXPECT_FALSE(IsSuppressedOnThread(worker));
}

TEST(GTestSpiStackTraceTest, AssertNoFatalFailureDoesNotSuppressStackTrace) {
  const bool has_baseline_stack =
      !::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty();

  ASSERT_NO_FATAL_FAILURE({
    EXPECT_FALSE(
        ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
    if (has_baseline_stack) {
      EXPECT_FALSE(
          ::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty());
    }
  });
}

TEST(GTestSpiStackTraceTest, DirectFakeReporterDoesNotSuppressStackTrace) {
  if (::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty()) {
    GTEST_SKIP() << "Stack trace capture is unavailable in this build.";
  }

  ::testing::TestPartResultArray failures;
  {
    ::testing::ScopedFakeTestPartResultReporter reporter(
        ::testing::ScopedFakeTestPartResultReporter::INTERCEPT_ALL_THREADS,
        &failures);
    EXPECT_FALSE(
        ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
    ADD_FAILURE() << "direct fake reporter failure";
  }

  ASSERT_EQ(failures.size(), 1);
  EXPECT_NE(
      std::string(failures.GetTestPartResult(0).message()).find("Stack trace:"),
      std::string::npos);
}

TEST(GTestSpiStackTraceTest, ZeroStackTraceDepthReturnsEmpty) {
  const int32_t previous_depth = GTEST_FLAG_GET(stack_trace_depth);
  GTEST_FLAG_SET(stack_trace_depth, 0);
  const std::string stack =
      ::testing::internal::GetCurrentOsStackTraceExceptTop(0);
  GTEST_FLAG_SET(stack_trace_depth, previous_depth);

  EXPECT_TRUE(stack.empty());
}

TEST(GTestSpiStackTraceTest, UnmatchedExpectFailureStillCapturesStackTrace) {
  if (::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty()) {
    GTEST_SKIP() << "Stack trace capture is unavailable in this build.";
  }

  ::testing::TestPartResultArray outer_failures;
  {
    // Install a raw per-thread reporter (without
    // ScopedSuppressGTestStackTraces) to capture the real failure generated by
    // SingleFailureChecker when EXPECT_NONFATAL_FAILURE fails to match.
    ::testing::ScopedFakeTestPartResultReporter outer_reporter(
        ::testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &outer_failures);
    EXPECT_NONFATAL_FAILURE({}, "expected failure");
  }

  ASSERT_EQ(outer_failures.size(), 1);
  EXPECT_NE(std::string(outer_failures.GetTestPartResult(0).message())
                .find("Stack trace:"),
            std::string::npos);
}

TEST(GTestSpiStackTraceTest,
     UnmatchedExpectFailureOnAllThreadsStillCapturesStackTrace) {
  if (::testing::internal::GetCurrentOsStackTraceExceptTop(0).empty()) {
    GTEST_SKIP() << "Stack trace capture is unavailable in this build.";
  }

  Thread worker("GTestSpiStackTraceUnmatchedWorker");
  ASSERT_TRUE(worker.Start());

  ::testing::TestPartResultArray outer_failures;
  {
    ::testing::ScopedFakeTestPartResultReporter outer_reporter(
        ::testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &outer_failures);
    EXPECT_NONFATAL_FAILURE_ON_ALL_THREADS({}, "expected cross-thread failure");
  }

  ASSERT_EQ(outer_failures.size(), 1);
  EXPECT_NE(std::string(outer_failures.GetTestPartResult(0).message())
                .find("Stack trace:"),
            std::string::npos);
  EXPECT_FALSE(
      ::testing::internal::IsGTestStackTraceSuppressedForCurrentThread());
  EXPECT_FALSE(IsSuppressedOnThread(worker));
}

}  // namespace
}  // namespace base
