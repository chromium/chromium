// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/synchronization/tagged_metric_lock.h"

#include "base/features.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock_metrics_recorder.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/gtest_util.h"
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

// Helper to perform a loop of Acquire/Try/Release operations and track
// acquisition count.
void AcquireAndTryLoop(TaggedMetricLock& lock,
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

class BasicTaggedLockTestThread : public PlatformThread::Delegate {
 public:
  explicit BasicTaggedLockTestThread(TaggedMetricLock* lock) : lock_(lock) {}

  BasicTaggedLockTestThread(const BasicTaggedLockTestThread&) = delete;
  BasicTaggedLockTestThread& operator=(const BasicTaggedLockTestThread&) =
      delete;

  void ThreadMain() override { AcquireAndTryLoop(*lock_, 10, acquired_); }

  size_t acquired() const { return acquired_; }

 private:
  raw_ptr<TaggedMetricLock> lock_;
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
  class TestThread : public PlatformThread::Delegate {
   public:
    explicit TestThread(TaggedMetricLock* lock) : lock_(lock) {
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

    void CreateLockContention(LockMetricTagPtr custom_tag) {
      lock_acquired_event_.Wait();
      TaggedMetricAutoLock auto_lock(*lock_, custom_tag);
    }

   private:
    raw_ptr<TaggedMetricLock> lock_;
    WaitableEvent lock_acquired_event_;
    PlatformThreadHandle handle_;
  };

  base::test::ScopedFeatureList scoped_feature_list_;
  MetricsSubSampler::ScopedAlwaysSampleForTesting always_sample_;
};

// Test TaggedMetricLock tag getter.
TEST_F(TaggedMetricLockTest, GettersReturnCorrectTags) {
  TaggedMetricLock lock_single_tag(&kTestCoreLockMetricTag);
  EXPECT_EQ(lock_single_tag.tag(), kTestCoreLockMetricTag);

  TaggedMetricLock lock_both_tags(&kTestCustomLockMetricTag);
  EXPECT_EQ(lock_both_tags.tag(), kTestCustomLockMetricTag);
}

// Test TaggedMetricLock direct Try, AssertAcquired, AssertNotHeld, and Release.
TEST_F(TaggedMetricLockTest, DirectAcquireAndRelease) {
  TaggedMetricLock tagged_lock(&kTestCoreLockMetricTag);
  tagged_lock.AssertNotHeld();

  EXPECT_TRUE(tagged_lock.Try());
  tagged_lock.AssertAcquired();

  tagged_lock.Release();
  tagged_lock.AssertNotHeld();
}

// Test TaggedMetricAutoLock acquires on creation and releases on scope exit.
TEST_F(TaggedMetricLockTest, TaggedMetricAutoLockRAII) {
  TaggedMetricLock tagged_lock(&kTestCoreLockMetricTag);
  tagged_lock.AssertNotHeld();

  {
    TaggedMetricAutoLock auto_lock(tagged_lock);
    tagged_lock.AssertAcquired();
  }

  tagged_lock.AssertNotHeld();
}

// Test TaggedMetricLock basic functionality on different threads.
TEST_F(TaggedMetricLockTest, ConcurrentAcquireAndRelease) {
  TaggedMetricLock tagged_lock(&kTestCoreLockMetricTag);
  BasicTaggedLockTestThread thread(&tagged_lock);
  PlatformThreadHandle handle;

  constexpr size_t kAcquiredCount = 10;
  ASSERT_TRUE(PlatformThread::Create(0, &thread, &handle));

  size_t main_acquired = 0;
  AcquireAndTryLoop(tagged_lock, kAcquiredCount, main_acquired);

  PlatformThread::Join(handle);

  EXPECT_GE(main_acquired, kAcquiredCount);
  EXPECT_GE(thread.acquired(), kAcquiredCount);
}

// Test TaggedMetricLock contention records the tag and its parent chain.
TEST_F(TaggedMetricLockTest, ContentionRecordsBothTags) {
  TaggedMetricLock tagged_lock(&kTestCustomLockMetricTag);

  TestThread thread(&tagged_lock);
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
  TaggedMetricLock lock1(&kTestCoreLockMetricTag);
  TaggedMetricLock lock2(&kTestCustomLockMetricTag);

  {
    TestThread thread1(&lock1);
    thread1.CreateLockContention();
  }
  {
    TestThread thread2(&lock2);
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
  TaggedMetricLock tagged_lock(&kTestCustomLockMetricTag);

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

// Test using different TaggedMetricAutoLock constructor overloads on the same
// lock instance to verify per-acquisition custom tag overriding in histograms.
TEST_F(TaggedMetricLockTest, TaggedMetricAutoLockOverloadOverridesCustomTag) {
  constexpr std::string_view kHistogramPrefix =
      "Scheduling.ContendedLockAcquisitionTime.BaseLock.";
  base::HistogramTester histogram_tester;

  TaggedMetricLock tagged_lock(&kTestCoreLockMetricTag);

  // Standard TaggedMetricAutoLock (uses default core_tag) under contention.
  {
    TestThread thread(&tagged_lock);
    thread.CreateLockContention();
  }

  // TaggedMetricAutoLock with custom_tag override under contention.
  {
    TestThread thread(&tagged_lock);
    thread.CreateLockContention(&kTestOverrideCustomLockMetricTag);
  }

  LockMetricsRecorder::GetForCurrentThread()->ReportLockAcquisitionTimes();

  // Core tag histogram should receive both acquisitions
  histogram_tester.ExpectTotalCount(
      StrCat({kHistogramPrefix, "TestCoreLockTag.TestThread"}), 2);

  // Custom tag histogram should receive only 1 acquisition
  histogram_tester.ExpectTotalCount(
      StrCat({kHistogramPrefix, "TestOverrideCustomTag.TestThread"}), 1);
}

inline constexpr LockMetricTag kTestOrphanTag("BaseLock.TestOrphanTag");

TEST_F(TaggedMetricLockTest, InvalidTagInvariantsCheckFail) {
  EXPECT_CHECK_DEATH(TaggedMetricLock orphan_lock(&kTestOrphanTag));

  TaggedMetricLock lock(&kTestCoreLockMetricTag);
  EXPECT_CHECK_DEATH(
      TaggedMetricAutoLock auto_lock(lock, &kBaseLockMetricTag));
}

}  // namespace base
