// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "No Compile Test" suite.
// http://dev.chromium.org/developers/testing/no-compile-tests

#include "base/synchronization/lock.h"
#include "base/synchronization/tagged_metric_lock.h"

namespace base {

class SynchronizedInt {
public:
  void ResetWithoutCheckingAutolock() {
    AutoTryLock maybe(lock);
    value = 0; // expected-error {{writing variable 'value' requires holding mutex 'lock' exclusively}}
  }

private:
  Lock lock;
  int value GUARDED_BY(lock) = 0;
};

struct StructWithLock {
  Lock lock;
};

void AutoLockAsTemporary(StructWithLock* s) {
  AutoLock(s->lock); // expected-error {{ignoring temporary of type 'BasicAutoLock<base::Lock>' declared with 'nodiscard' attribute}}
}

void AutoUnlockWithoutHoldingLock(StructWithLock* s) {
  AutoUnlock unlock(s->lock); // expected-error {{calling function 'BasicAutoUnlock' requires holding mutex 's->lock' exclusively}}
}

void TaggedMetricAutoLockWithStandardLock(Lock& lock) {
  TaggedMetricAutoLock auto_lock(lock); // expected-error {{no matching constructor for initialization of 'TaggedMetricAutoLock'}}
}

void AutoLockWithTaggedMetricLock(TaggedMetricLock& lock) {
  AutoLock auto_lock(lock); // expected-error {{no matching constructor for initialization of 'AutoLock'}}
}

void LockMetricTagFromTemporary() {
  LockMetricTag tag("BaseLock.Temporary"); // expected-error {{call to deleted constructor of 'LockMetricTag'}}
}

// expected-error@+2 {{call to consteval function 'base::LockMetricTag::LockMetricTag' is not a constant expression}}
// expected-error@+1 {{constexpr variable 'kEmptyTag' must be initialized by a constant expression}}
DEFINE_LOCK_METRIC_TAG(kEmptyTag, "");

void EmptyLockMetricTagList() {
  constexpr LockMetricTagList kEmptyList{kLockMetricTagNone}; // expected-error {{constexpr variable 'kEmptyList' must be initialized by a constant expression}}
}

}  // namespace base
