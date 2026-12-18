// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/synchronization/tagged_metric_lock.h"

#include <string_view>
#include <utility>

#include "base/features.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/lock_metrics_recorder.h"
#include "base/synchronization/lock_metrics_recorder_tags.h"
#include "base/synchronization/lock_subtle.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

namespace {

inline constexpr LockMetricTag kTestCoreLockMetricTag(
    "BaseLock.TestCoreLockTag",
    &kBaseLockMetricTag);
inline constexpr LockMetricTag kTestCustomLockMetricTag(
    "BaseLock.TestCustomLockTag",
    &kTestCoreLockMetricTag);
inline constexpr LockMetricTag kTestOverrideCustomLockMetricTag(
    "BaseLock.TestOverrideCustomTag",
    &kTestCoreLockMetricTag);

static_assert(sizeof(TaggedMetricLock<Lock, kTestCoreLockMetricTag>) ==
              sizeof(Lock));
static_assert(sizeof(TaggedMetricLock<Lock, kTestCustomLockMetricTag>) ==
              sizeof(Lock));

template <typename T>
concept HasTry = requires(T& l) { l.Try(); };

template <typename LockType>
void ConsumeMovedLock(TaggedMetricMovableAutoLock<LockType> moved_lock,
                      const LockType& lock) NO_THREAD_SAFETY_ANALYSIS {
  lock.AssertAcquired();
}

// Helper to perform a loop of Acquire/Try/Release operations and track
// acquisition count.
template <typename LockType>
void AcquireAndTryLoop(LockType& lock,
                       size_t iterations,
                       size_t& acquired_count) {
  for (size_t i = 0; i < iterations; ++i) {
    lock.Acquire();
    acquired_count++;
    lock.Release();

    if (lock.Try()) {
      acquired_count++;
      lock.Release();
    }
  }
}

template <typename LockType>
class BasicTaggedLockTestThread : public PlatformThread::Delegate {
 public:
  explicit BasicTaggedLockTestThread(LockType& lock) : lock_(lock) {}

  BasicTaggedLockTestThread(const BasicTaggedLockTestThread&) = delete;
  BasicTaggedLockTestThread& operator=(const BasicTaggedLockTestThread&) =
      delete;

  void ThreadMain() override { AcquireAndTryLoop(*lock_, 10, acquired_); }

  size_t acquired() const { return acquired_; }

 private:
  const raw_ref<LockType> lock_;
  size_t acquired_ = 0;
};

}  // namespace

class TaggedMetricLockTest : public ::testing::Test {
 public:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        base::features::kRecordLockAcquisitionTime);
    LockMetricsRecorder::SetAllowedThreadsForTesting({kThreadName});
    LockMetricsRecorder::EnableRecordingOnCurrentThread(kThreadName);
  }

  void TearDown() override {
    LockMetricsRecorder::DisableRecordingOnCurrentThreadForTesting();
  }

 protected:
  static constexpr char kThreadName[] = "TestThread";

  // Helper thread to safely create lock contention.
  template <typename LockType>
  class TestThread : public PlatformThread::Delegate {
   public:
    explicit TestThread(LockType& lock) : lock_(lock) {
      EXPECT_TRUE(PlatformThread::Create(0, this, &handle_));
    }

    ~TestThread() override { PlatformThread::Join(handle_); }

    void ThreadMain() override {
      TaggedMetricAutoLock auto_lock(*lock_);
      lock_acquired_event_.Signal();
      // Sleep for enough time to ensure the other thread takes the slow path
      // of acquire and will record a sample.
      PlatformThread::Sleep(TestTimeouts::tiny_timeout());
    }

    // Wait for the thread to signal that it has acquired the lock and then
    // acquire the lock on the main thread to create contention.
    void CreateLockContention() {
      lock_acquired_event_.Wait();
      TaggedMetricAutoLock auto_lock(*lock_);
    }

    template <const LockMetricTag& kOverrideTag>
    void CreateLockContentionWithOverride() {
      lock_acquired_event_.Wait();
      TaggedMetricAutoLock auto_lock(*lock_,
                                     LockMetricTagOverride<kOverrideTag>{});
    }

   private:
    const raw_ref<LockType> lock_;
    WaitableEvent lock_acquired_event_;
    PlatformThreadHandle handle_;
  };

  base::test::ScopedFeatureList scoped_feature_list_;
  MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample_;
};

// Test TaggedMetricLock direct Try, AssertAcquired, AssertNotHeld, and Release.
TEST_F(TaggedMetricLockTest, DirectAcquireAndRelease) {
  TaggedMetricLock<Lock, kTestCoreLockMetricTag> tagged_lock;
  tagged_lock.AssertNotHeld();

  EXPECT_TRUE(tagged_lock.Try());
  tagged_lock.AssertAcquired();

  tagged_lock.Release();
  tagged_lock.AssertNotHeld();
}

// Test tagged RAII guards acquire on creation and release on scope exit.
TEST_F(TaggedMetricLockTest, AutoLockRAII) {
  using TestLock = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  TestLock tagged_lock;
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricAutoLock auto_lock(tagged_lock);
    tagged_lock.AssertAcquired();
    {
      TaggedMetricAutoUnlock auto_unlock(tagged_lock);
      tagged_lock.AssertNotHeld();
    }
    tagged_lock.AssertAcquired();
  }
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricAutoLockMaybe auto_lock(&tagged_lock);
    tagged_lock.AssertAcquired();
  }
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricAutoLockMaybe<TestLock> auto_lock(nullptr);
    tagged_lock.AssertNotHeld();
  }

  {
    TaggedMetricMovableAutoLock<TestLock> auto_lock(tagged_lock);
    tagged_lock.AssertAcquired();
    ConsumeMovedLock(std::move(auto_lock), tagged_lock);
  }
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricReleasableAutoLock auto_lock(&tagged_lock);
    tagged_lock.AssertAcquired();
    auto_lock.Release();
    tagged_lock.AssertNotHeld();
  }

  {
    TaggedMetricAutoTryLock auto_lock(tagged_lock);
    EXPECT_TRUE(auto_lock.is_acquired());
    tagged_lock.AssertAcquired();
  }
  tagged_lock.AssertNotHeld();

  // Exercise `LockMetricTagOverride` forwarding across Maybe/Movable/Releasable
  // guards.
  {
    TaggedMetricAutoLockMaybe auto_lock(
        &tagged_lock, LockMetricTagOverride<kTestOverrideCustomLockMetricTag>{});
    tagged_lock.AssertAcquired();
  }
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricMovableAutoLock<TestLock> auto_lock(
        tagged_lock, LockMetricTagOverride<kTestOverrideCustomLockMetricTag>{});
    tagged_lock.AssertAcquired();
  }
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricReleasableAutoLock auto_lock(
        &tagged_lock, LockMetricTagOverride<kTestOverrideCustomLockMetricTag>{});
    tagged_lock.AssertAcquired();
    auto_lock.Release();
    tagged_lock.AssertNotHeld();
  }
}

// Verify `ConditionVariable::Wait()` works with a `TaggedMetricLock`.
TEST_F(TaggedMetricLockTest, ConditionVariableWait) {
  using TestLock = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  TestLock tagged_lock;
  ConditionVariable cv(&tagged_lock);
  bool ready = false;

  class SignalerThread : public PlatformThread::Delegate {
   public:
    SignalerThread(TestLock& lock, ConditionVariable& cv, bool& ready)
        : lock_(lock), cv_(cv), ready_(ready) {}
    void ThreadMain() override {
      TaggedMetricAutoLock auto_lock(*lock_);
      *ready_ = true;
      cv_->Signal();
    }

   private:
    const raw_ref<TestLock> lock_;
    const raw_ref<ConditionVariable> cv_;
    const raw_ref<bool> ready_;
  };

  SignalerThread signaler(tagged_lock, cv, ready);
  PlatformThreadHandle handle;

  {
    TaggedMetricAutoLock auto_lock(tagged_lock);
    ASSERT_TRUE(PlatformThread::Create(0, &signaler, &handle));
    while (!ready) {
      cv.Wait();
    }
    EXPECT_TRUE(ready);
  }
  PlatformThread::Join(handle);
}

// Verify `TaggedMetricAutoTryLock` fails when the lock is already held.
TEST_F(TaggedMetricLockTest, ContendedAutoTryLockFails) {
  using TestLock = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  TestLock tagged_lock;
  WaitableEvent held_event;
  WaitableEvent release_event;

  class HolderThread : public PlatformThread::Delegate {
   public:
    HolderThread(TestLock& lock, WaitableEvent& held, WaitableEvent& release)
        : lock_(lock), held_(held), release_(release) {}
    void ThreadMain() override {
      TaggedMetricAutoLock auto_lock(*lock_);
      held_->Signal();
      release_->Wait();
    }

   private:
    const raw_ref<TestLock> lock_;
    const raw_ref<WaitableEvent> held_;
    const raw_ref<WaitableEvent> release_;
  };

  HolderThread holder(tagged_lock, held_event, release_event);
  PlatformThreadHandle handle;
  ASSERT_TRUE(PlatformThread::Create(0, &holder, &handle));

  held_event.Wait();
  {
    TaggedMetricAutoTryLock try_lock(tagged_lock);
    EXPECT_FALSE(try_lock.is_acquired());
  }
  release_event.Signal();
  PlatformThread::Join(handle);
}

// Verify `TaggedMetricLock` forwarding constructor, `underlying_lock()`, and
// constrained `Try()` omission on a custom `TaggableLock` without `Try()`.
TEST_F(TaggedMetricLockTest, CustomTaggableLockWithoutTry) {
  class NonTryStubLock {
   public:
    explicit NonTryStubLock(int id) : id_(id) {}
    void Acquire(LockMetricTagPtr tag, subtle::LockTracking) {
      last_tag_ = tag.get();
      held_ = true;
    }
    void Release() { held_ = false; }
    void AssertAcquired() const { EXPECT_TRUE(held_); }
    void AssertNotHeld() const { EXPECT_FALSE(held_); }
    int id() const { return id_; }
    const LockMetricTag* last_tag() const { return last_tag_; }

   private:
    int id_;
    bool held_ = false;
    raw_ptr<const LockMetricTag> last_tag_ = nullptr;
  };

  using TaggedStub = TaggedMetricLock<NonTryStubLock, kTestCoreLockMetricTag>;
  static_assert(!HasTry<TaggedStub>);

  TaggedStub tagged_stub(42);
  EXPECT_EQ(tagged_stub.underlying_lock().id(), 42);
  {
    TaggedMetricAutoLock auto_lock(tagged_stub);
    EXPECT_EQ(tagged_stub.underlying_lock().last_tag(),
              &kTestCoreLockMetricTag);
  }
  tagged_stub.AssertNotHeld();
}

// Test TaggedMetricLock basic functionality on different threads.
TEST_F(TaggedMetricLockTest, ConcurrentAcquireAndRelease) {
  using TestLock = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  TestLock tagged_lock;
  BasicTaggedLockTestThread<TestLock> thread(tagged_lock);
  PlatformThreadHandle handle;

  constexpr size_t kAcquiredCount = 10;
  ASSERT_TRUE(PlatformThread::Create(0, &thread, &handle));

  size_t main_acquired = 0;
  AcquireAndTryLoop(tagged_lock, kAcquiredCount, main_acquired);

  PlatformThread::Join(handle);

  EXPECT_GE(main_acquired, kAcquiredCount);
  EXPECT_GE(thread.acquired(), kAcquiredCount);
}

// Test TaggedMetricLock contention records the lock's tag.
TEST_F(TaggedMetricLockTest, ContentionRecordsTag) {
  using TestLock = TaggedMetricLock<Lock, kTestCustomLockMetricTag>;
  TestLock tagged_lock;

  TestThread<TestLock> thread(tagged_lock);
  thread.CreateLockContention();

  // Iterate through recorded samples to find the expected tags.
  // Filter explicitly rather than asserting on every sample, as organic lock
  // contention from internal process locks during test execution can place
  // extra samples into the thread-local buffer. Without the filter, the test
  // is flaky.
  bool did_record_sample = false;
  LockMetricsRecorder::GetForCurrentThread()->ForEachSample(
      [&](const LockMetricsRecorder::LockMetricSample& sample) {
        if (sample.tag && *sample.tag == kTestCustomLockMetricTag) {
          did_record_sample = true;
        }
      });

  EXPECT_TRUE(did_record_sample);
}

// Test multiple TaggedMetricLocks log their respective tags.
TEST_F(TaggedMetricLockTest, MultipleLocksLogDistinctTags) {
  using Lock1 = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  using Lock2 = TaggedMetricLock<Lock, kTestCustomLockMetricTag>;
  Lock1 lock1;
  Lock2 lock2;

  {
    TestThread<Lock1> thread1(lock1);
    thread1.CreateLockContention();
  }
  {
    TestThread<Lock2> thread2(lock2);
    thread2.CreateLockContention();
  }

  bool lock1_logged = false;
  bool lock2_logged = false;

  LockMetricsRecorder::GetForCurrentThread()->ForEachSample(
      [&](const LockMetricsRecorder::LockMetricSample& sample) {
        if (sample.tag && *sample.tag == kTestCoreLockMetricTag) {
          lock1_logged = true;
        } else if (sample.tag && *sample.tag == kTestCustomLockMetricTag) {
          lock2_logged = true;
        }
      });

  EXPECT_TRUE(lock1_logged);
  EXPECT_TRUE(lock2_logged);
}

// Test uncontended TaggedMetricLock records no samples.
TEST_F(TaggedMetricLockTest, TaggedMetricLockUncontendedRecordsNoSamples) {
  TaggedMetricLock<Lock, kTestCustomLockMetricTag> tagged_lock;

  {
    TaggedMetricAutoLock auto_lock(tagged_lock);
  }

  size_t sample_count = 0;
  LockMetricsRecorder::GetForCurrentThread()->ForEachSample(
      [&sample_count](const LockMetricsRecorder::LockMetricSample& sample) {
        sample_count++;
      });
  EXPECT_EQ(sample_count, 0u);
}

// Test per-acquisition descendant tag overrides via `LockMetricTagOverride`.
TEST_F(TaggedMetricLockTest, OverrideTagLogsDescendantHistogram) {
  constexpr std::string_view kHistogramPrefix =
      "Scheduling.ContendedLockAcquisitionTime.BaseLock.";
  base::HistogramTester histogram_tester;

  using TestLock = TaggedMetricLock<Lock, kTestCoreLockMetricTag>;
  TestLock tagged_lock;

  // Standard TaggedMetricAutoLock (uses default tag) under contention.
  {
    TestThread<TestLock> thread(tagged_lock);
    thread.CreateLockContention();
  }

  // TaggedMetricAutoLock with descendant tag override under contention.
  {
    TestThread<TestLock> thread(tagged_lock);
    thread.template CreateLockContentionWithOverride<
        kTestOverrideCustomLockMetricTag>();
  }

  LockMetricsRecorder::GetForCurrentThread()->ReportLockAcquisitionTimes();

  // Core tag histogram should receive both acquisitions.
  histogram_tester.ExpectTotalCount(
      StrCat({kHistogramPrefix, "TestCoreLockTag.TestThread"}), 2);

  // Override tag histogram should receive only 1 acquisition.
  histogram_tester.ExpectTotalCount(
      StrCat({kHistogramPrefix, "TestOverrideCustomTag.TestThread"}), 1);
}

// Test `AutoLock` forwarding a `LockMetricTagPtr` to `Lock::Acquire`.
TEST_F(TaggedMetricLockTest, AutoLockForwardsLockMetricTagPtr) {
  Lock lock;
  WaitableEvent lock_acquired_event;

  class HolderThread : public PlatformThread::Delegate {
   public:
    HolderThread(Lock& lock, WaitableEvent& event)
        : lock_(lock), event_(event) {}
    void ThreadMain() override {
      AutoLock auto_lock(*lock_);
      event_->Signal();
      PlatformThread::Sleep(TestTimeouts::tiny_timeout());
    }

   private:
    const raw_ref<Lock> lock_;
    const raw_ref<WaitableEvent> event_;
  };

  HolderThread holder(lock, lock_acquired_event);
  PlatformThreadHandle handle;
  ASSERT_TRUE(PlatformThread::Create(0, &holder, &handle));

  lock_acquired_event.Wait();
  {
    AutoLock auto_lock(lock, LockMetricTagPtr(&kTestCoreLockMetricTag));
  }
  PlatformThread::Join(handle);

  bool recorded = false;
  LockMetricsRecorder::GetForCurrentThread()->ForEachSample(
      [&](const LockMetricsRecorder::LockMetricSample& sample) {
        if (sample.tag && *sample.tag == kTestCoreLockMetricTag) {
          recorded = true;
        }
      });
  EXPECT_TRUE(recorded);
}

}  // namespace base
