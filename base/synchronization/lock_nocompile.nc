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

inline constexpr LockMetricTag kTestLockTag("BaseLock.TestLock",
                                            &kBaseLockMetricTag);
inline constexpr LockMetricTag kTestUnrelatedTag("BaseLock.TestUnrelated",
                                                 &kBaseLockMetricTag);

void TaggedMetricAutoLockWithStandardLock(Lock& lock) {
  TaggedMetricAutoLock auto_lock(lock); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'TaggedMetricAutoLock'}}
}

void AutoLockWithTaggedMetricLock(TaggedMetricLock<Lock, kTestLockTag>& lock) {
  AutoLock auto_lock(lock); // expected-error {{no matching constructor for initialization of 'AutoLock'}}
}

void AutoLockWithLockMetricTagOverride(Lock& lock) {
  AutoLock auto_lock(lock, LockMetricTagOverride<kTestLockTag>{}); // expected-error {{no matching constructor for initialization of 'AutoLock'}}
}

void TaggedMetricAutoLockWithLockMetricTagPtr(
    TaggedMetricLock<Lock, kTestLockTag>& lock) {
  TaggedMetricAutoLock auto_lock(lock, LockMetricTagPtr(&kTestUnrelatedTag)); // expected-error {{no matching constructor for initialization of}}
}

inline constexpr LockMetricTag kTestOrphanTag("BaseLock.Orphan");

void TaggedMetricLockWithoutBaseLockAncestor() {
  TaggedMetricLock<Lock, kTestOrphanTag> lock; // expected-error@base/synchronization/tagged_metric_lock.h:* {{TaggedMetricLock tags must include kBaseLockMetricTag in their parent chain.}}
}

void NestedTaggedMetricLock() {
  TaggedMetricLock<TaggedMetricLock<Lock, kTestLockTag>, kTestUnrelatedTag> lock; // expected-error {{constraints not satisfied for class template 'TaggedMetricLock'}}
}

void TaggedMetricAutoLockOverrideNotDescendant() {
  TaggedMetricLock<Lock, kTestLockTag> lock;
  TaggedMetricAutoLock auto_lock(lock, LockMetricTagOverride<kTestUnrelatedTag>{}); // expected-error {{no matching constructor for initialization of}}
}
// expected-error@+2 {{call to consteval function 'base::LockMetricTag::LockMetricTag' is not a constant expression}}
// expected-error@+1 {{constexpr variable 'kEmptyTag' must be initialized by a constant expression}}
inline constexpr LockMetricTag kEmptyTag("");

void LockMetricTagPtrFromStack() {
  LockMetricTag stack_tag("BaseLock.Stack");
  LockMetricTagPtr ptr(&stack_tag); // expected-error {{call to consteval function 'base::LockMetricTagPtr::LockMetricTagPtr' is not a constant expression}}
}

void LockMetricTagPtrFromLocalConstexpr() {
  constexpr LockMetricTag local_tag("BaseLock.Local");
  LockMetricTagPtr ptr(&local_tag); // expected-error {{call to consteval function 'base::LockMetricTagPtr::LockMetricTagPtr' is not a constant expression}}
}

void LockMetricTagPtrFromNull() {
  LockMetricTagPtr ptr(nullptr); // expected-error {{call to consteval function 'base::LockMetricTagPtr::LockMetricTagPtr' is not a constant expression}}
}

void LockMetricTagPtrDefaultConstructed() {
  LockMetricTagPtr ptr; // expected-error {{calling a private constructor of class 'base::LockMetricTagPtr'}}
}

// expected-error@+2 {{constexpr variable 'kSelfCycleTag' must be initialized by a constant expression}}
// expected-error@+1 {{call to consteval function 'base::LockMetricTag::LockMetricTag' is not a constant expression}}
inline constexpr LockMetricTag kSelfCycleTag("BaseLock.SelfCycle",
                                             &kSelfCycleTag);

// expected-error@+2 {{call to consteval function 'base::LockMetricTag::LockMetricTag' is not a constant expression}}
// expected-error@+1 {{constexpr variable 'kDuplicateAncestorTag' must be initialized by a constant expression}}
inline constexpr LockMetricTag kDuplicateAncestorTag("BaseLock",
                                                     &kBaseLockMetricTag);

}  // namespace base
