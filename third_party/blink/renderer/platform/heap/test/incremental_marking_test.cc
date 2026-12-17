// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <initializer_list>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "build/buildflag.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_deque.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_counted_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_linked_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/heap_buildflags.h"
#include "third_party/blink/renderer/platform/heap/heap_test_objects.h"
#include "third_party/blink/renderer/platform/heap/heap_test_utilities.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/heap/trace_traits.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

class IncrementalMarkingTest : public TestSupportingGC {};

namespace incremental_marking_test {

// =============================================================================
// HeapVector support. =========================================================
// =============================================================================

namespace {

// HeapVector allows for insertion of container objects that can be traced but
// are themselves non-garbage collected.
class NonGarbageCollectedContainer {
  DISALLOW_NEW();

 public:
  NonGarbageCollectedContainer(LinkedObject* obj, int y) : obj_(obj), y_(y) {}

  virtual ~NonGarbageCollectedContainer() {}
  virtual void Trace(Visitor* visitor) const { visitor->Trace(obj_); }

 private:
  Member<LinkedObject> obj_;
  int y_;
};

class NonGarbageCollectedContainerRoot {
  DISALLOW_NEW();

 public:
  NonGarbageCollectedContainerRoot(LinkedObject* obj1,
                                   LinkedObject* obj2,
                                   int y)
      : next_(obj1, y), obj_(obj2) {}
  virtual ~NonGarbageCollectedContainerRoot() {}

  virtual void Trace(Visitor* visitor) const {
    visitor->Trace(next_);
    visitor->Trace(obj_);
  }

 private:
  NonGarbageCollectedContainer next_;
  Member<LinkedObject> obj_;
};

struct CopyStepHook {
  void (*fn)(IncrementalMarkingTestDriver*) = nullptr;
  IncrementalMarkingTestDriver* driver = nullptr;

  CopyStepHook() = default;
  CopyStepHook(void (*fn)(IncrementalMarkingTestDriver*),
               IncrementalMarkingTestDriver* driver)
      : fn(fn), driver(driver) {}
  CopyStepHook(const CopyStepHook& other) : fn(other.fn), driver(other.driver) {
    if (fn && ThreadState::Current()->IsIncrementalMarking()) {
      fn(driver);
    }
  }
  CopyStepHook& operator=(const CopyStepHook& other) {
    fn = other.fn;
    driver = other.driver;
    if (fn && ThreadState::Current()->IsIncrementalMarking()) {
      fn(driver);
    }
    return *this;
  }
};

struct NestedHeapVectorContainer {
  DISALLOW_NEW();

 public:
  NestedHeapVectorContainer() = default;
  explicit NestedHeapVectorContainer(
      LinkedObject* obj,
      void (*fn)(IncrementalMarkingTestDriver*) = nullptr,
      IncrementalMarkingTestDriver* driver = nullptr)
      : hook_(fn, driver) {
    items_.push_back(obj);
  }
  NestedHeapVectorContainer(const NestedHeapVectorContainer&) = default;
  NestedHeapVectorContainer& operator=(const NestedHeapVectorContainer&) =
      default;

  void Trace(Visitor* visitor) const { visitor->Trace(items_); }

  CopyStepHook hook_;
  HeapVector<Member<LinkedObject>> items_;
};

}  // namespace

}  // namespace incremental_marking_test

template <>
struct VectorTraits<incremental_marking_test::NestedHeapVectorContainer>
    : VectorTraitsBase<incremental_marking_test::NestedHeapVectorContainer> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

namespace incremental_marking_test {

TEST_F(IncrementalMarkingTest, HeapVectorPushBackMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->push_back(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorPushBackNonGCedContainer) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->push_back(NonGarbageCollectedContainer(obj, 1));
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorPushBackStdPair) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<std::pair<Member<LinkedObject>, Member<LinkedObject>>>* vec =
      MakeGarbageCollected<GCedHeapVector<
          std::pair<Member<LinkedObject>, Member<LinkedObject>>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->push_back(
      std::make_pair(Member<LinkedObject>(obj1), Member<LinkedObject>(obj2)));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorEmplaceBackMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->emplace_back(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorEmplaceBackNonGCedContainer) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->emplace_back(obj, 1);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorEmplaceBackStdPair) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<std::pair<Member<LinkedObject>, Member<LinkedObject>>>* vec =
      MakeGarbageCollected<GCedHeapVector<
          std::pair<Member<LinkedObject>, Member<LinkedObject>>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->emplace_back(obj1, obj2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  vec->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>() = *vec;
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyMemberInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  vec->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>(*vec);
  driver.FinishGC();
  // Copy construction into an on-heap vector emits a backing write barrier so
  // that in-place construction inside an already-marked object cannot lose its
  // backing if a sibling allocation triggers GC.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyNonGCedContainer) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  vec->emplace_back(obj, 1);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>() = *vec;
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyNonGCedContainerInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  vec->emplace_back(obj, 1);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>(*vec);
  driver.FinishGC();
  // Copy construction into an on-heap vector emits a backing write barrier.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyNestedHeapVectorContainer) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> dst =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> src =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  // Drain the outer backing write barrier during element 0's copy before its
  // nested vector backing is allocated, and finish GC during element 1's copy.
  src->emplace_back(
      obj1, [](IncrementalMarkingTestDriver* d) { d->TriggerMarkingSteps(); },
      &driver);
  src->emplace_back(
      obj2, [](IncrementalMarkingTestDriver* d) { d->FinishGC(); }, &driver);
  driver.StartGC();
  *dst = *src;
  EXPECT_TRUE(obj1);
  ASSERT_EQ(2u, dst->size());
  ASSERT_EQ(1u, (*dst)[0].items_.size());
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
  PreciselyCollectGarbage();
  EXPECT_TRUE(obj1);
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyNestedHeapVectorReservedBacking) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> dst =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  dst->reserve(4);
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> src =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  src->emplace_back(obj1);
  src->emplace_back(
      obj2, [](IncrementalMarkingTestDriver* d) { d->FinishGC(); }, &driver);
  driver.StartGC();
  driver.TriggerMarkingSteps();
  *dst = *src;
  EXPECT_TRUE(obj1);
  ASSERT_EQ(2u, dst->size());
  ASSERT_EQ(1u, (*dst)[0].items_.size());
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
  PreciselyCollectGarbage();
  EXPECT_TRUE(obj1);
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
}

TEST_F(IncrementalMarkingTest,
       HeapVectorCopyAssignExistingNestedHeapVectorContainer) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> dst =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  dst->emplace_back(MakeGarbageCollected<LinkedObject>());
  dst->emplace_back(MakeGarbageCollected<LinkedObject>());
  Persistent<GCedHeapVector<NestedHeapVectorContainer, 1>> src =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  src->emplace_back(
      obj1, [](IncrementalMarkingTestDriver* d) { d->TriggerMarkingSteps(); },
      &driver);
  src->emplace_back(
      obj2, [](IncrementalMarkingTestDriver* d) { d->FinishGC(); }, &driver);
  driver.StartGC();
  *dst = *src;
  EXPECT_TRUE(obj1);
  ASSERT_EQ(2u, dst->size());
  ASSERT_EQ(1u, (*dst)[0].items_.size());
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
  PreciselyCollectGarbage();
  EXPECT_TRUE(obj1);
  EXPECT_EQ(obj1, (*dst)[0].items_[0]);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyNestedHeapVectorContainerInCtor) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NestedHeapVectorContainer, 1>* src =
      MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>();
  src->emplace_back(obj1);
  src->emplace_back(obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<NestedHeapVectorContainer, 1>>(*src);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyStdPair) {
  using ValueType = std::pair<Member<LinkedObject>, Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<ValueType>* vec =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec->emplace_back(obj1, obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<ValueType>>() = *vec;
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyStdPairInCtor) {
  using ValueType = std::pair<Member<LinkedObject>, Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<ValueType>* vec =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec->emplace_back(obj1, obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<ValueType>>(*vec);
  driver.FinishGC();
  // Copy construction into an on-heap vector emits a backing write barrier.
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  vec->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>() =
      std::move(*vec);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveMemberInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  vec->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>(std::move(*vec));
  driver.FinishGC();
  // Move construction into an on-heap vector emits a backing write barrier.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveNonGCedContainer) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  vec->emplace_back(obj, 1);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>() =
      std::move(*vec);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveNonGCedContainerInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<NonGarbageCollectedContainer>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>();
  vec->emplace_back(obj, 1);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainer>>(
      std::move(*vec));
  driver.FinishGC();
  // Move construction into an on-heap vector emits a backing write barrier.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveStdPair) {
  using ValueType = std::pair<Member<LinkedObject>, Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<ValueType>* vec =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec->emplace_back(obj1, obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapVector<ValueType>>() = std::move(*vec);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveStdPairInCtor) {
  using ValueType = std::pair<Member<LinkedObject>, Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<ValueType>* vec =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec->emplace_back(obj1, obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapVector<ValueType>>(std::move(*vec));
  driver.FinishGC();
  // Move construction into an on-heap vector emits a backing write barrier.
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorSwapMember) {
  using VectorType = GCedHeapVector<Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  VectorType* vec1 = MakeGarbageCollected<VectorType>();
  vec1->push_back(obj1);
  VectorType* vec2 = MakeGarbageCollected<VectorType>();
  vec2->push_back(obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec1->swap(*vec2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorSwapNonGCedContainer) {
  using VectorType = GCedHeapVector<NonGarbageCollectedContainer>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  VectorType* vec1 = MakeGarbageCollected<VectorType>();
  vec1->emplace_back(obj1, 1);
  VectorType* vec2 = MakeGarbageCollected<VectorType>();
  vec2->emplace_back(obj2, 2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec1->swap(*vec2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorSwapStdPair) {
  using ValueType = std::pair<Member<LinkedObject>, Member<LinkedObject>>;
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<ValueType>* vec1 =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec1->emplace_back(obj1, nullptr);
  GCedHeapVector<ValueType>* vec2 =
      MakeGarbageCollected<GCedHeapVector<ValueType>>();
  vec2->emplace_back(nullptr, obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec1->swap(*vec2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorSubscriptOperator) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  vec->push_back(obj1);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_EQ(1u, vec->size());
  EXPECT_EQ(obj1, (*vec)[0]);
  (*vec)[0] = obj2.Get();
  EXPECT_EQ(obj2, (*vec)[0]);
  driver.FinishGC();
  EXPECT_FALSE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapVectorEagerTracingStopsAtMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  obj1->set_next(obj3);
  GCedHeapVector<NonGarbageCollectedContainerRoot>* vec =
      MakeGarbageCollected<GCedHeapVector<NonGarbageCollectedContainerRoot>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  vec->emplace_back(obj1, obj2, 3);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
  EXPECT_TRUE(obj3);
}

// =============================================================================
// HeapDeque support. ==========================================================
// =============================================================================

TEST_F(IncrementalMarkingTest, HeapDequePushBackMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  deq->push_back(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequePushFrontMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  deq->push_front(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeEmplaceBackMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  deq->emplace_back(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeEmplaceFrontMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  deq->emplace_front(obj);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeCopyMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>() = *deq;
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeCopyMemberInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>(*deq);
  driver.FinishGC();
  // Copy construction into an on-heap deque emits a backing write barrier.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeMoveMember) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>() =
      std::move(*deq);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeMoveMemberInCtor) {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq->push_back(obj);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>(std::move(*deq));
  driver.FinishGC();
  // Move construction into an on-heap deque emits a backing write barrier.
  EXPECT_TRUE(obj);
}

TEST_F(IncrementalMarkingTest, HeapDequeSwapMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapDeque<Member<LinkedObject>>* deq1 =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq1->push_back(obj1);
  GCedHeapDeque<Member<LinkedObject>>* deq2 =
      MakeGarbageCollected<GCedHeapDeque<Member<LinkedObject>>>();
  deq2->push_back(obj2);
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  deq1->Swap(*deq2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

// =============================================================================
// HeapHashSet support. ========================================================
// =============================================================================

namespace {

template <typename Container>
void Insert() {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  Container* container = MakeGarbageCollected<Container>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  container->insert(obj.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

template <typename Container>
void Copy() {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  Container* container1 = MakeGarbageCollected<Container>();
  container1->insert(obj.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  Container* container2 = MakeGarbageCollected<Container>(*container1);
  EXPECT_TRUE(container1->Contains(obj));
  EXPECT_TRUE(container2->Contains(obj));
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

template <typename Container>
void Move() {
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  Container* container1 = MakeGarbageCollected<Container>();
  Container* container2 = MakeGarbageCollected<Container>();
  container1->insert(obj.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  *container2 = std::move(*container1);
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

template <typename Container>
void Swap() {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  Container* container1 = MakeGarbageCollected<Container>();
  container1->insert(obj1.Get());
  Container* container2 = MakeGarbageCollected<Container>();
  container2->insert(obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  if constexpr (requires(Container& c) { c.swap(c); }) {
    container1->swap(*container2);
  } else if constexpr (requires(Container& c) { c.Swap(c); }) {
    container1->Swap(*container2);
  } else {
    // Container should support either Swap() or swap().
    static_assert(false);
  }
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

}  // namespace

TEST_F(IncrementalMarkingTest, HeapHashSetInsert) {
  Insert<GCedHeapHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Insert<GCedHeapHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapHashSetCopy) {
  Copy<GCedHeapHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Copy<GCedHeapHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapHashSetMove) {
  Move<GCedHeapHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Move<GCedHeapHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapHashSetSwap) {
  Swap<GCedHeapHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Swap<GCedHeapHashSet<WeakMember<LinkedObject>>>();
}

// =============================================================================
// HeapLinkedHashSet support. ==================================================
// =============================================================================

TEST_F(IncrementalMarkingTest, HeapLinkedHashSetInsert) {
  Insert<GCedHeapLinkedHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Insert<GCedHeapLinkedHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapLinkedHashSetCopy) {
  Copy<GCedHeapLinkedHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Copy<GCedHeapLinkedHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapLinkedHashSetMove) {
  Move<GCedHeapLinkedHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Move<GCedHeapLinkedHashSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapLinkedHashSetSwap) {
  Swap<GCedHeapLinkedHashSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Swap<GCedHeapLinkedHashSet<WeakMember<LinkedObject>>>();
}

// =============================================================================
// HeapHashCountedSet support. =================================================
// =============================================================================

// HeapHashCountedSet does not support copy or move.

TEST_F(IncrementalMarkingTest, HeapHashCountedSetInsert) {
  Insert<GCedHeapHashCountedSet<Member<LinkedObject>>>();
  // Weak references are strongified for the current cycle.
  Insert<GCedHeapHashCountedSet<WeakMember<LinkedObject>>>();
}

TEST_F(IncrementalMarkingTest, HeapHashCountedSetSwap) {
  // HeapHashCountedSet is not move constructible so we cannot use std::swap.
  {
    WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
    WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
    GCedHeapHashCountedSet<Member<LinkedObject>>* container1 =
        MakeGarbageCollected<GCedHeapHashCountedSet<Member<LinkedObject>>>();
    container1->insert(obj1.Get());
    GCedHeapHashCountedSet<Member<LinkedObject>>* container2 =
        MakeGarbageCollected<GCedHeapHashCountedSet<Member<LinkedObject>>>();
    container2->insert(obj2.Get());
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    container1->swap(*container2);
    driver.FinishGC();
    EXPECT_TRUE(obj1);
    EXPECT_TRUE(obj2);
  }
  {
    WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
    WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
    GCedHeapHashCountedSet<WeakMember<LinkedObject>>* container1 =
        MakeGarbageCollected<
            GCedHeapHashCountedSet<WeakMember<LinkedObject>>>();
    container1->insert(obj1.Get());
    GCedHeapHashCountedSet<WeakMember<LinkedObject>>* container2 =
        MakeGarbageCollected<
            GCedHeapHashCountedSet<WeakMember<LinkedObject>>>();
    container2->insert(obj2.Get());
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    container1->swap(*container2);
    driver.FinishGC();
    EXPECT_TRUE(obj1);
    EXPECT_TRUE(obj2);
  }
}

// =============================================================================
// HeapHashMap support. ========================================================
// =============================================================================

TEST_F(IncrementalMarkingTest, HeapHashMapInsertMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map->insert(obj1.Get(), obj2.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapInsertWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map =
      MakeGarbageCollected<GCedHeapHashMap<WeakMember<LinkedObject>,
                                           WeakMember<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map->insert(obj1.Get(), obj2.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapInsertMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map->insert(obj1.Get(), obj2.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapInsertWeakMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map->insert(obj1.Get(), obj2.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSetMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map->Set(obj1.Get(), obj2.Get());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSetMemberUpdateValue) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  // Only |obj3| is newly added to |map|, so we only expect the barrier to
  // fire on this one.
  map->Set(obj1.Get(), obj3.Get());
  driver.FinishGC();
  EXPECT_FALSE(obj1);
  EXPECT_FALSE(obj2);
  EXPECT_TRUE(obj3);
}

TEST_F(IncrementalMarkingTest, HeapHashMapIteratorChangeKey) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  auto it = map->find(obj1.Get());
  EXPECT_NE(map->end(), it);
  it->key = obj3.Get();
  driver.FinishGC();
  EXPECT_FALSE(obj1);
  EXPECT_FALSE(obj2);
  EXPECT_TRUE(obj3);
}

TEST_F(IncrementalMarkingTest, HeapHashMapIteratorChangeValue) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  auto it = map->find(obj1.Get());
  EXPECT_NE(map->end(), it);
  it->value = obj3.Get();
  driver.FinishGC();
  EXPECT_FALSE(obj1);
  EXPECT_FALSE(obj2);
  EXPECT_TRUE(obj3);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_TRUE(map1->Contains(obj1));
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>(*map1);
  EXPECT_TRUE(map1->Contains(obj1));
  EXPECT_TRUE(map2->Contains(obj1));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyWeakMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map1 =
      MakeGarbageCollected<GCedHeapHashMap<WeakMember<LinkedObject>,
                                           WeakMember<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_TRUE(map1->Contains(obj1));
  // Weak references are strongified for the current cycle.
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>>(
          *map1);
  EXPECT_TRUE(map1->Contains(obj1));
  EXPECT_TRUE(map2->Contains(obj1));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_TRUE(map1->Contains(obj1));
  // Weak references are strongified for the current cycle.
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>(
          *map1);
  EXPECT_TRUE(map1->Contains(obj1));
  EXPECT_TRUE(map2->Contains(obj1));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyWeakMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_TRUE(map1->Contains(obj1));
  // Weak references are strongified for the current cycle.
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>(
          *map1);
  EXPECT_TRUE(map1->Contains(obj1));
  EXPECT_TRUE(map2->Contains(obj1));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapMoveMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<
      GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>(
      std::move(*map));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapMoveWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map =
      MakeGarbageCollected<GCedHeapHashMap<WeakMember<LinkedObject>,
                                           WeakMember<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<
      GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>>(
      std::move(*map));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapMoveMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<
      GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>(
      std::move(*map));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapMoveWeakMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<
      GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>(
      std::move(*map));
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSwapMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj4 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map2->insert(obj3.Get(), obj4.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map1->swap(*map2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
  EXPECT_TRUE(obj3);
  EXPECT_TRUE(obj4);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSwapWeakMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj4 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map1 =
      MakeGarbageCollected<GCedHeapHashMap<WeakMember<LinkedObject>,
                                           WeakMember<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  GCedHeapHashMap<WeakMember<LinkedObject>, WeakMember<LinkedObject>>* map2 =
      MakeGarbageCollected<GCedHeapHashMap<WeakMember<LinkedObject>,
                                           WeakMember<LinkedObject>>>();
  map2->insert(obj3.Get(), obj4.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map1->swap(*map2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
  EXPECT_TRUE(obj3);
  EXPECT_TRUE(obj4);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSwapMemberWeakMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj4 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, WeakMember<LinkedObject>>>();
  map2->insert(obj3.Get(), obj4.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map1->swap(*map2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
  EXPECT_TRUE(obj3);
  EXPECT_TRUE(obj4);
}

TEST_F(IncrementalMarkingTest, HeapHashMapSwapWeakMemberMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj3 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj4 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map1 =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>();
  map1->insert(obj1.Get(), obj2.Get());
  GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>* map2 =
      MakeGarbageCollected<
          GCedHeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>>>();
  map2->insert(obj3.Get(), obj4.Get());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  map1->swap(*map2);
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_TRUE(obj2);
  EXPECT_TRUE(obj3);
  EXPECT_TRUE(obj4);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyKeysToVectorMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  // Only key should have its write barrier fired. A write barrier call for
  // value hints to an inefficient implementation.
  vec->assign(map->Keys());
  driver.FinishGC();
  EXPECT_TRUE(obj1);
  EXPECT_FALSE(obj2);
}

TEST_F(IncrementalMarkingTest, HeapHashMapCopyValuesToVectorMember) {
  WeakPersistent<LinkedObject> obj1 = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> obj2 = MakeGarbageCollected<LinkedObject>();
  GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>* map =
      MakeGarbageCollected<
          GCedHeapHashMap<Member<LinkedObject>, Member<LinkedObject>>>();
  map->insert(obj1.Get(), obj2.Get());
  GCedHeapVector<Member<LinkedObject>>* vec =
      MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  // Only value should have its write barrier fired. A write barrier call for
  // key hints to an inefficient implementation.
  vec->assign(map->Values());
  driver.FinishGC();
  EXPECT_FALSE(obj1);
  EXPECT_TRUE(obj2);
}

// =============================================================================
// Tests that execute complete incremental garbage collections. ================
// =============================================================================

TEST_F(IncrementalMarkingTest, TestDriver) {
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  EXPECT_TRUE(ThreadState::Current()->IsIncrementalMarking());
  driver.TriggerMarkingSteps();
  EXPECT_TRUE(ThreadState::Current()->IsIncrementalMarking());
  driver.FinishGC();
  EXPECT_FALSE(ThreadState::Current()->IsIncrementalMarking());
}

TEST_F(IncrementalMarkingTest, DropBackingStore) {
  // Regression test: https://crbug.com/828537
  using WeakStore = GCedHeapHashCountedSet<WeakMember<LinkedObject>>;

  Persistent<WeakStore> persistent(MakeGarbageCollected<WeakStore>());
  persistent->insert(MakeGarbageCollected<LinkedObject>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  persistent->clear();
  // Marking verifier should not crash on a black backing store with all
  // black->white edges.
  driver.FinishGC();
}

TEST_F(IncrementalMarkingTest, NoBackingFreeDuringIncrementalMarking) {
  // Regression test: https://crbug.com/870306
  // Only reproduces in ASAN configurations.
  using WeakStore = GCedHeapHashCountedSet<WeakMember<LinkedObject>>;

  Persistent<WeakStore> persistent(MakeGarbageCollected<WeakStore>());
  // Prefill the collection to grow backing store. A new backing store
  // allocationwould trigger the write barrier, mitigating the bug where
  // a backing store is promptly freed.
  for (size_t i = 0; i < 8; i++) {
    persistent->insert(MakeGarbageCollected<LinkedObject>());
  }
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  persistent->insert(MakeGarbageCollected<LinkedObject>());
  // Is not allowed to free the backing store as the previous insert may have
  // registered a slot.
  persistent->clear();
  driver.TriggerMarkingSteps();
  driver.FinishGC();
}

TEST_F(IncrementalMarkingTest, DropReferenceWithHeapCompaction) {
  using Store = GCedHeapHashCountedSet<Member<LinkedObject>>;

  Persistent<Store> persistent(MakeGarbageCollected<Store>());
  persistent->insert(MakeGarbageCollected<LinkedObject>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  driver.StartGC();
  driver.TriggerMarkingSteps();
  persistent->clear();
  driver.FinishGC();
}

namespace {

class ObjectWithWeakMember : public GarbageCollected<ObjectWithWeakMember> {
 public:
  ObjectWithWeakMember() = default;

  void set_object(LinkedObject* object) { object_ = object; }

  void Trace(Visitor* visitor) const { visitor->Trace(object_); }

 private:
  WeakMember<LinkedObject> object_ = nullptr;
};

}  // namespace

TEST_F(IncrementalMarkingTest, WeakMember) {
  // Regression test: https://crbug.com/913431

  Persistent<ObjectWithWeakMember> persistent(
      MakeGarbageCollected<ObjectWithWeakMember>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  persistent->set_object(MakeGarbageCollected<LinkedObject>());
  driver.FinishGC();
  ConservativelyCollectGarbage();
}

TEST_F(IncrementalMarkingTest, MemberSwap) {
  // Regression test: https://crbug.com/913431
  //
  // MemberBase::Swap may be used to swap in a not-yet-processed member into an
  // already-processed member. This leads to a stale pointer that is not marked.

  Persistent<LinkedObject> object1(MakeGarbageCollected<LinkedObject>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  // The repro leverages the fact that initializing stores do not emit a barrier
  // (because they are still reachable from stack) to simulate the problematic
  // interleaving.
  driver.TriggerMarkingSteps();
  LinkedObject* object2 =
      MakeGarbageCollected<LinkedObject>(MakeGarbageCollected<LinkedObject>());
  object2->next_ref().Swap(object1->next_ref());
  driver.FinishGC();
  ConservativelyCollectGarbage();
}

namespace {

template <typename T>
class ObjectHolder : public GarbageCollected<ObjectHolder<T>> {
 public:
  ObjectHolder() = default;

  virtual void Trace(Visitor* visitor) const { visitor->Trace(holder_); }

  void set_value(T* value) { holder_ = value; }
  T* value() const { return holder_.Get(); }

 private:
  Member<T> holder_;
};

}  // namespace

TEST_F(IncrementalMarkingTest, StepDuringObjectConstruction) {
  // Test ensures that objects in construction are delayed for processing to
  // allow omitting write barriers on initializing stores.

  using O = ObjectWithCallbackBeforeInitializer<LinkedObject>;
  using Holder = ObjectHolder<O>;
  Persistent<Holder> holder(MakeGarbageCollected<Holder>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<O>(
      BindOnce(
          [](IncrementalMarkingTestDriver* driver, Holder* holder, O* thiz) {
            // Publish not-fully-constructed object |thiz| by triggering write
            // barrier for the object.
            holder->set_value(thiz);
            // Finish call incremental steps.
            driver->TriggerMarkingStepsWithStack();
          },
          Unretained(&driver), WrapWeakPersistent(holder.Get())),
      MakeGarbageCollected<LinkedObject>());
  driver.FinishGC();
  PreciselyCollectGarbage();
}

TEST_F(IncrementalMarkingTest, StepDuringMixinObjectConstruction) {
  // Test ensures that mixin objects in construction are delayed for processing
  // to allow omitting write barriers on initializing stores.

  using Parent = ObjectWithMixinWithCallbackBeforeInitializer<LinkedObject>;
  using Mixin = MixinWithCallbackBeforeInitializer<LinkedObject>;
  using Holder = ObjectHolder<Mixin>;
  Persistent<Holder> holder(MakeGarbageCollected<Holder>());
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  MakeGarbageCollected<Parent>(
      BindOnce(
          [](IncrementalMarkingTestDriver* driver, Holder* holder,
             Mixin* thiz) {
            // Publish not-fully-constructed object
            // |thiz| by triggering write barrier for
            // the object.
            holder->set_value(thiz);
            // Finish call incremental steps.
            driver->TriggerMarkingStepsWithStack();
          },
          Unretained(&driver), WrapWeakPersistent(holder.Get())),
      MakeGarbageCollected<LinkedObject>());
  driver.FinishGC();
  PreciselyCollectGarbage();
}

TEST_F(IncrementalMarkingTest, IncrementalMarkingShrinkingBackingCompaction) {
  // Regression test: https://crbug.com/918064

  using Nested = GCedHeapVector<HeapVector<Member<LinkedObject>>>;
  // The following setup will ensure that the outer HeapVector's backing store
  // contains slots to other to-be-compacted backings.
  Persistent<Nested> holder(MakeGarbageCollected<Nested>());
  for (int i = 0; i < 32; i++) {
    holder->emplace_back();
    holder->at(i).emplace_back(MakeGarbageCollected<LinkedObject>());
  }
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  driver.StartGC();
  driver.TriggerMarkingSteps();
  // Reduce size of the outer backing store.
  for (int i = 0; i < 16; i++) {
    holder->pop_back();
  }
  // Ensure that shrinking the backing does not crash in compaction as there may
  // be registered slots left in the area that is already freed.
  holder->shrink_to_fit();
  driver.FinishGC();
}

TEST_F(IncrementalMarkingTest,
       InPayloadWriteBarrierRegistersInvalidSlotForCompaction) {
  // Regression test: https://crbug.com/918064

  using Nested = GCedHeapVector<HeapVector<Member<LinkedObject>>>;
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  // Allocate a vector and reserve a buffer to avoid triggering the write
  // barrier during incremental marking.
  WeakPersistent<Nested> nested = MakeGarbageCollected<Nested>();
  nested->reserve(32);
  driver.StartGC();
  // Initialize the inner vector, triggering tracing and slots registration.
  // This could be an object using DISALLOW_NEW() but HeapVector is easier to
  // test.
  nested->emplace_back(1);
  // Use the inner vector as otherwise the slot would not be registered due to
  // not having a backing store itself.
  nested->at(0).emplace_back(MakeGarbageCollected<LinkedObject>());
  driver.TriggerMarkingSteps();
  // GCs here are without stack. This is just to show that we don't want this
  // object marked.
  driver.FinishGC();
  EXPECT_FALSE(nested);
}

TEST_F(IncrementalMarkingTest, AdjustMarkedBytesOnMarkedBackingStore) {
  // Regression test: https://crbug.com/966456
  //
  // Test ensures that backing expansion does not crash in trying to adjust
  // marked bytes when the page is actually about to be swept and marking is not
  // in progress.

  // Disable concurrent sweeping to check that sweeping is not in progress after
  // the FinishGC call.
  using Container = GCedHeapVector<Member<LinkedObject>>;
  Persistent<Container> holder(MakeGarbageCollected<Container>());
  WeakPersistent<Container> canary(holder.Get());
  holder->push_back(MakeGarbageCollected<LinkedObject>());
  holder->Grow(16);
  PreciselyCollectGarbage();
  // Slowly shrink down the backing, only adjusting capacity without performing
  // free as the resulting memory block is too small for a free list entry.
  for (int i = 15; i > 0; i--) {
    holder->Shrink(i);
    holder->shrink_to_fit();
  }
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  driver.FinishGC();
  CHECK(canary);
  // Re-grow to some size within the initial payload size (capacity=16).
  holder->Grow(8);
}

TEST_F(IncrementalMarkingTest, HeapCompactWithStaleSlotInNestedContainer) {
  // Regression test: https://crbug.com/980962
  //
  // Test ensures that interior pointers are updated even if the backing store
  // itself is not referenced anymore. Consider the case where a |B| is
  // references a value |V| through slot |B.x|. Even if |B| is not referred to
  // from an actual object any more, the slot |B.x| needs to be in valid state
  // when |V| is moved.

  using Nested = GCedHeapVector<HeapVector<Member<LinkedObject>>>;

  // Allocate dummy storage so that other vector backings are actually moved.
  HeapVector<Member<LinkedObject>> unused{MakeGarbageCollected<LinkedObject>()};

  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  driver.StartGC();
  Nested* outer = MakeGarbageCollected<Nested>();
  outer->push_back(HeapVector<Member<LinkedObject>>());
  outer->at(0).push_back(MakeGarbageCollected<LinkedObject>());
  // The outer HeapVector object is not marked, which leaves the backing store
  // as marked with a valid slot inside. Now, if the outer backing store moves
  // first and its page is freed, then referring to the slot when the inner
  // backing store is moved may crash.
  outer = nullptr;
  driver.TriggerMarkingSteps();
  driver.FinishGC();
}

class Destructed final : public GarbageCollected<Destructed> {
 public:
  ~Destructed() { n_destructed++; }

  void Trace(Visitor*) const {}

  static size_t n_destructed;
};

size_t Destructed::n_destructed = 0;

class LinkedHashSetWrapper final
    : public GarbageCollected<LinkedHashSetWrapper> {
 public:
  using HashType = HeapLinkedHashSet<Member<Destructed>>;

  LinkedHashSetWrapper() {
    for (size_t i = 0; i < 10; ++i) {
      hash_set_.insert(MakeGarbageCollected<Destructed>());
    }
  }

  void Trace(Visitor* v) const { v->Trace(hash_set_); }

  void Swap() {
    HashType hash_set;
    hash_set_.Swap(hash_set);
  }

  HashType hash_set_;
};

TEST_F(IncrementalMarkingTest, LinkedHashSetMovingCallback) {
  ClearOutOldGarbage();

  Destructed::n_destructed = 0;
  {
    HeapHashSet<Member<Destructed>> to_be_destroyed;
    to_be_destroyed.ReserveCapacityForSize(100);
  }
  Persistent<LinkedHashSetWrapper> wrapper =
      MakeGarbageCollected<LinkedHashSetWrapper>();

  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  driver.StartGC();
  driver.TriggerMarkingSteps();

  // Destroy the link between original HeapLinkedHashSet object and its backing
  // store.
  wrapper->Swap();
  DCHECK(wrapper->hash_set_.empty());

  PreciselyCollectGarbage();

  EXPECT_EQ(10u, Destructed::n_destructed);
}

class DestructedAndTraced final : public GarbageCollected<DestructedAndTraced> {
 public:
  ~DestructedAndTraced() { n_destructed++; }

  void Trace(Visitor*) const { n_traced++; }

  static size_t n_destructed;
  static size_t n_traced;
};

size_t DestructedAndTraced::n_destructed = 0;
size_t DestructedAndTraced::n_traced = 0;

// Flaky <https://crbug.com/1351511>.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_ConservativeGCOfWeakContainer \
  DISABLED_ConservativeGCOfWeakContainer
#else
#define MAYBE_ConservativeGCOfWeakContainer ConservativeGCOfWeakContainer
#endif
TEST_F(IncrementalMarkingTest, MAYBE_ConservativeGCOfWeakContainer) {
  // Regression test: https://crbug.com/1108676
  //
  // Test ensures that on-stack references to weak containers (e.g. iterators)
  // force re-tracing of the entire container. Otherwise, if the container was
  // previously traced and is not re-traced, some bucket might be deleted which
  // will make existing iterators invalid.

  using WeakContainer =
      GCedHeapHashMap<WeakMember<DestructedAndTraced>, size_t>;
  Persistent<WeakContainer> map = MakeGarbageCollected<WeakContainer>();
  static constexpr size_t kNumObjects = 10u;
  for (size_t i = 0; i < kNumObjects; ++i) {
    map->insert(MakeGarbageCollected<DestructedAndTraced>(), i);
  }
  DestructedAndTraced::n_destructed = 0;

  for (auto it = map->begin(); it != map->end(); ++it) {
    size_t value = it->value;
    DestructedAndTraced::n_traced = 0;
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    driver.TriggerMarkingSteps();
    // map should now be marked, but has not been traced since it's weak.
    EXPECT_EQ(0u, DestructedAndTraced::n_traced);
    ConservativelyCollectGarbage();
    // map buckets were traced (at least once).
    EXPECT_NE(kNumObjects, DestructedAndTraced::n_traced);
    // Check that iterator is still valid.
    EXPECT_EQ(value, it->value);
  }

  // All buckets were kept alive.
  EXPECT_EQ(0u, DestructedAndTraced::n_destructed);
}

TEST_F(IncrementalMarkingTest,
       WriteBarrierOfWeakContainersStrongifiesBackingStore) {
  // Regression test: https://crbug.com/1244057
  //
  // Test ensures that weak backing stores are strongified as part of their
  // write barrier.
  using WeakMap = HeapHashMap<WeakMember<DestructedAndTraced>, size_t>;
  using GCedWeakMap = GCedHeapHashMap<WeakMember<DestructedAndTraced>, size_t>;
  Persistent<GCedWeakMap> map = MakeGarbageCollected<GCedWeakMap>();
  map->insert(MakeGarbageCollected<DestructedAndTraced>(), 0);
  DestructedAndTraced::n_destructed = 0;
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  {
    WeakMap tmp_map;
    map->swap(tmp_map);
  }
  driver.FinishGC();
  // All buckets were kept alive.
  EXPECT_EQ(0u, DestructedAndTraced::n_destructed);
}

TEST_F(IncrementalMarkingTest, NestedVectorsWithInlineCapacityOnStack) {
  // Regression test: https://crbug.com/339967265
  //
  // Regression test ensures that on-stack nested vectors do not have their
  // backing slot registered for compaction. Registering the slot would result
  // in a nullptr crash.
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  CompactionTestDriver(ThreadState::Current()).ForceCompactionForNextGC();
  // Pre-filled vector to trigger write barrier for backing below.
  HeapVector<int> inner_vector({1});
  driver.StartGC();
  // Vector with inline capacity on stack.
  HeapVector<HeapVector<int>, 1> vector;
  vector.push_back(inner_vector);
  driver.FinishGC();
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyMemberNullFirstSlotUAF) {
  // Regression test: https://crbug.com/513737952
  using Vec = GCedHeapVector<Member<LinkedObject>>;
  Persistent<Vec> dst = MakeGarbageCollected<Vec>();
  dst->reserve(4);
  Vec* src = MakeGarbageCollected<Vec>();
  src->push_back(nullptr);
  src->push_back(MakeGarbageCollected<LinkedObject>());
  WeakPersistent<LinkedObject> victim_observer = src->at(1).Get();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  // No reallocation. This should just trigger a write barrier.
  *dst = *src;
  driver.FinishGC();
  EXPECT_TRUE(victim_observer);
}

TEST_F(IncrementalMarkingTest, HeapVectorCopyMemberNonNullFirstSlotControl) {
  // Regression test: https://crbug.com/513737952
  using Vec = GCedHeapVector<Member<LinkedObject>>;
  Persistent<Vec> dst = MakeGarbageCollected<Vec>();
  dst->reserve(4);
  Vec* src = MakeGarbageCollected<Vec>();
  src->push_back(MakeGarbageCollected<LinkedObject>());
  src->push_back(nullptr);
  WeakPersistent<LinkedObject> victim_observer = src->at(0).Get();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  *dst = *src;
  driver.FinishGC();
  EXPECT_TRUE(victim_observer);
}

TEST_F(IncrementalMarkingTest, HeapVectorAppendRangeNullFirstSlotUAF) {
  // Regression test: https://crbug.com/513737952
  using Vec = GCedHeapVector<Member<LinkedObject>>;
  Persistent<Vec> dst = MakeGarbageCollected<Vec>();
  dst->reserve(4);
  Vec* src = MakeGarbageCollected<Vec>();
  src->push_back(nullptr);
  src->push_back(MakeGarbageCollected<LinkedObject>());
  WeakPersistent<LinkedObject> victim_observer = src->at(1).Get();
  IncrementalMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  driver.TriggerMarkingSteps();
  // The following call performs no reallocation. Appending the range must
  // trigger write barriers.
  dst->append_range(*src);
  driver.FinishGC();
  EXPECT_TRUE(victim_observer);
}

namespace {

template <typename T>
class InlinePolymorphicHolder final
    : public GarbageCollected<InlinePolymorphicHolder<T>> {
 public:
  void Trace(Visitor* visitor) const {
    visitor->Trace(vec_);
    if (visitor->IsConcurrent()) {
      traced_concurrently_.store(true, std::memory_order_release);
    }
  }

  HeapVector<T, 2> vec_;
  mutable std::atomic<bool> traced_concurrently_{false};
};

struct TrackedBackingItem {
  DISALLOW_NEW();

 public:
  TrackedBackingItem() = default;
  TrackedBackingItem(LinkedObject* obj, int value) : obj_(obj), value_(value) {}
  TrackedBackingItem(const TrackedBackingItem&) = default;
  TrackedBackingItem& operator=(const TrackedBackingItem&) = default;
  ~TrackedBackingItem() {
    if (value_ != 0) {
      ++destructed_count_;
    }
  }

  void Trace(Visitor* visitor) const { visitor->Trace(obj_); }

  Member<LinkedObject> obj_;
  int value_ = 0;
  static size_t destructed_count_;
};

size_t TrackedBackingItem::destructed_count_ = 0;

struct HookOnCopyOrMove {
  void (*fn)(IncrementalMarkingTestDriver*) = nullptr;
  IncrementalMarkingTestDriver* driver = nullptr;
  bool run_when_not_marking = false;

  HookOnCopyOrMove() = default;
  HookOnCopyOrMove(const HookOnCopyOrMove& other)
      : fn(other.fn),
        driver(other.driver),
        run_when_not_marking(other.run_when_not_marking) {
    Run();
  }
  HookOnCopyOrMove(HookOnCopyOrMove&& other) noexcept
      : fn(other.fn),
        driver(other.driver),
        run_when_not_marking(other.run_when_not_marking) {
    other.fn = nullptr;
    other.driver = nullptr;
    Run();
  }
  HookOnCopyOrMove& operator=(const HookOnCopyOrMove&) = default;
  HookOnCopyOrMove& operator=(HookOnCopyOrMove&&) noexcept = default;

  void Run() const {
    if (fn && (run_when_not_marking ||
               ThreadState::Current()->IsIncrementalMarking())) {
      fn(driver);
    }
  }
};

struct DualVectorElement {
  DISALLOW_NEW();

 public:
  DualVectorElement() = default;
  DualVectorElement(LinkedObject* first_obj,
                    size_t first_count,
                    LinkedObject* second_obj) {
    for (size_t i = 0; i < first_count; ++i) {
      first_.emplace_back(first_obj, static_cast<int>(i + 1));
    }
    if (second_obj) {
      second_.push_back(second_obj);
    }
  }
  DualVectorElement(const DualVectorElement&) = default;
  DualVectorElement(DualVectorElement&&) noexcept = default;
  DualVectorElement& operator=(const DualVectorElement&) = default;
  DualVectorElement& operator=(DualVectorElement&&) noexcept = default;

  void Trace(Visitor* visitor) const {
    visitor->Trace(first_);
    visitor->Trace(second_);
  }

  HeapVector<TrackedBackingItem, 1> first_;
  HookOnCopyOrMove hook_;
  HeapVector<Member<LinkedObject>> second_;
};

struct DequeAndMapElement {
  DISALLOW_NEW();

 public:
  DequeAndMapElement() = default;
  DequeAndMapElement(LinkedObject* deque_obj,
                     LinkedObject* map_val,
                     LinkedObject* weak_key,
                     LinkedObject* weak_val) {
    deque_.push_back(deque_obj);
    map_.insert(1, TrackedBackingItem(map_val, 2));
    weak_map_.insert(weak_key, weak_val);
  }
  DequeAndMapElement(const DequeAndMapElement&) = default;
  DequeAndMapElement(DequeAndMapElement&&) noexcept = default;
  DequeAndMapElement& operator=(const DequeAndMapElement&) = default;
  DequeAndMapElement& operator=(DequeAndMapElement&&) noexcept = default;

  void Trace(Visitor* visitor) const {
    visitor->Trace(deque_);
    visitor->Trace(map_);
    visitor->Trace(weak_map_);
  }

  HeapDeque<Member<LinkedObject>> deque_;
  HeapHashMap<int, TrackedBackingItem> map_;
  HeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>> weak_map_;
  HookOnCopyOrMove hook_;
};

struct DefaultInitNestedElement {
  DISALLOW_NEW();

 public:
  DefaultInitNestedElement()
      : first_(2, TrackedBackingItem(MakeGarbageCollected<LinkedObject>(), 1)) {
    if (g_driver && ThreadState::Current()->IsIncrementalMarking()) {
      TrackedBackingItem::destructed_count_ = 0;
      g_driver->FinishGC();
    }
  }

  void Trace(Visitor* visitor) const { visitor->Trace(first_); }

  HeapVector<TrackedBackingItem, 1> first_;
  static IncrementalMarkingTestDriver* g_driver;
};

IncrementalMarkingTestDriver* DefaultInitNestedElement::g_driver = nullptr;

struct StepInnerItem {
  DISALLOW_NEW();

 public:
  StepInnerItem() = default;
  explicit StepInnerItem(LinkedObject* obj,
                         void (*fn)(IncrementalMarkingTestDriver*) = nullptr,
                         IncrementalMarkingTestDriver* driver = nullptr)
      : obj_(obj) {
    hook_.fn = fn;
    hook_.driver = driver;
  }
  StepInnerItem(const StepInnerItem&) = default;
  StepInnerItem& operator=(const StepInnerItem&) = default;

  void Trace(Visitor* visitor) const { visitor->Trace(obj_); }

  HookOnCopyOrMove hook_;
  Member<LinkedObject> obj_;
};

struct StepOuterElement {
  DISALLOW_NEW();

 public:
  StepOuterElement() = default;
  StepOuterElement(const StepOuterElement&) = default;
  StepOuterElement& operator=(const StepOuterElement&) = default;

  void Trace(Visitor* visitor) const { visitor->Trace(items_); }

  HeapVector<StepInnerItem> items_;
};

class NestedCollectionsHolder final
    : public GarbageCollected<NestedCollectionsHolder> {
 public:
  void Trace(Visitor* visitor) const {
    visitor->Trace(inline_dual_);
    visitor->Trace(out_of_line_dual_);
    visitor->Trace(deque_and_map_);
    visitor->Trace(default_init_);
    visitor->Trace(step_outer_);
    visitor->Trace(weak_map_);
  }

  HeapVector<DualVectorElement, 1> inline_dual_;
  HeapVector<DualVectorElement> out_of_line_dual_;
  HeapVector<DequeAndMapElement, 1> deque_and_map_;
  HeapVector<DefaultInitNestedElement, 1> default_init_;
  HeapVector<StepOuterElement> step_outer_;
  HeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>> weak_map_;
};

}  // namespace

TEST_F(IncrementalMarkingTest,
       HeapVectorInlinePolymorphicDeferredConcurrentTrace) {
  ClearOutOldGarbage();
  WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
  Persistent<InlinePolymorphicHolder<NonGarbageCollectedContainer>> holder =
      MakeGarbageCollected<
          InlinePolymorphicHolder<NonGarbageCollectedContainer>>();
  holder->vec_.emplace_back(obj.Get(), 1);
  // Slot 1 in the inline buffer is unused (zeroed, null vtable).
  ConcurrentMarkingTestDriver driver(ThreadState::Current());
  driver.StartGC();
  for (int i = 0; i < 10000 &&
                  !holder->traced_concurrently_.load(std::memory_order_acquire);
       ++i) {
    driver.TriggerMarkingSteps();
    base::PlatformThread::YieldCurrentThread();
  }
  driver.FinishGC();
  EXPECT_TRUE(obj);
}

}  // namespace incremental_marking_test

template <>
struct VectorTraits<incremental_marking_test::TrackedBackingItem>
    : VectorTraitsBase<incremental_marking_test::TrackedBackingItem> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

template <>
struct VectorTraits<incremental_marking_test::DualVectorElement>
    : VectorTraitsBase<incremental_marking_test::DualVectorElement> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

template <>
struct VectorTraits<incremental_marking_test::DequeAndMapElement>
    : VectorTraitsBase<incremental_marking_test::DequeAndMapElement> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

template <>
struct VectorTraits<incremental_marking_test::DefaultInitNestedElement>
    : VectorTraitsBase<incremental_marking_test::DefaultInitNestedElement> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

template <>
struct VectorTraits<incremental_marking_test::StepInnerItem>
    : VectorTraitsBase<incremental_marking_test::StepInnerItem> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

template <>
struct VectorTraits<incremental_marking_test::StepOuterElement>
    : VectorTraitsBase<incremental_marking_test::StepOuterElement> {
  static constexpr bool kCanClearUnusedSlotsWithMemset = true;
};

namespace incremental_marking_test {

TEST_F(IncrementalMarkingTest, HeapVectorCopyNestedVectorsDuringMarking) {
  // Regression test for crbug.com/586997585.
  ClearOutOldGarbage();

  Persistent<NestedCollectionsHolder> holder =
      MakeGarbageCollected<NestedCollectionsHolder>();
  holder->out_of_line_dual_.reserve(4);

  WeakPersistent<LinkedObject> first_observer =
      MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> second_observer =
      MakeGarbageCollected<LinkedObject>();

  Persistent<GCedHeapVector<DualVectorElement, 1>> src =
      MakeGarbageCollected<GCedHeapVector<DualVectorElement, 1>>();
  src->emplace_back(first_observer.Get(), /*first_count=*/2,
                    second_observer.Get());

  // 1. Copy-assignment into inline-capacity destination with out-of-line nested
  // backing finalized before the second nested vector allocates.
  TrackedBackingItem::destructed_count_ = 0;
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    (*src)[0].hook_.driver = &driver;
    (*src)[0].hook_.fn = [](IncrementalMarkingTestDriver* d) { d->FinishGC(); };
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->inline_dual_ = *src;
  }
  EXPECT_EQ(0u, TrackedBackingItem::destructed_count_);
  ASSERT_EQ(1u, holder->inline_dual_.size());
  ASSERT_EQ(2u, holder->inline_dual_[0].first_.size());
  EXPECT_EQ(1, holder->inline_dual_[0].first_[0].value_);
  EXPECT_EQ(2, holder->inline_dual_[0].first_[1].value_);

  // 2. Copy-assignment into reserved out-of-line destination.
  TrackedBackingItem::destructed_count_ = 0;
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    (*src)[0].hook_.driver = &driver;
    (*src)[0].hook_.fn = [](IncrementalMarkingTestDriver* d) { d->FinishGC(); };
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->out_of_line_dual_ = *src;
  }
  EXPECT_EQ(0u, TrackedBackingItem::destructed_count_);
  ASSERT_EQ(1u, holder->out_of_line_dual_.size());
  ASSERT_EQ(2u, holder->out_of_line_dual_[0].first_.size());

  // 3. Nested vector fits in its own inline buffer (first_count == 1). Use a
  // stack-allocated source element directly (not inside a HeapVector whose
  // backing becomes out-of-line under ASan) so `FinishGC()` (kNoHeapPointers)
  // does not sweep the source itself while keeping `inline_observer` reachable
  // only through the destination's inline element.
  WeakPersistent<LinkedObject> inline_observer =
      MakeGarbageCollected<LinkedObject>();
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    DualVectorElement stack_elem(inline_observer.Get(), /*first_count=*/1,
                                 nullptr);
    stack_elem.hook_.driver = &driver;
    stack_elem.hook_.fn = [](IncrementalMarkingTestDriver* d) {
      d->FinishGC();
    };
    holder->inline_dual_.clear();
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->inline_dual_.push_back(stack_elem);
  }
  EXPECT_TRUE(inline_observer);
  ASSERT_EQ(1u, holder->inline_dual_.size());
  ASSERT_EQ(1u, holder->inline_dual_[0].first_.size());
  EXPECT_EQ(inline_observer.Get(),
            holder->inline_dual_[0].first_[0].obj_.Get());

  // 4. Marking is NOT active during `first_` construction; a full GC runs in
  // the hook while outer `inline_dual_.size()` is still 0.
  holder->inline_dual_.clear();
  PreciselyCollectGarbage();
  TrackedBackingItem::destructed_count_ = 0;
  {
    (*src)[0].hook_.driver = nullptr;
    (*src)[0].hook_.run_when_not_marking = true;
    (*src)[0].hook_.fn = [](IncrementalMarkingTestDriver*) {
      TestSupportingGC::ConservativelyCollectGarbage();
    };
    holder->inline_dual_ = *src;
    (*src)[0].hook_.run_when_not_marking = false;
  }
  EXPECT_EQ(0u, TrackedBackingItem::destructed_count_);
  ASSERT_EQ(1u, holder->inline_dual_.size());
  ASSERT_EQ(2u, holder->inline_dual_[0].first_.size());
}

TEST_F(IncrementalMarkingTest, HeapVectorMoveNestedVectorsDuringMarking) {
  ClearOutOldGarbage();

  Persistent<NestedCollectionsHolder> holder =
      MakeGarbageCollected<NestedCollectionsHolder>();
  holder->out_of_line_dual_.reserve(4);

  WeakPersistent<LinkedObject> first_observer =
      MakeGarbageCollected<LinkedObject>();

  // Move out-of-line nested backing into already-marked vector.
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    DualVectorElement elem(first_observer.Get(), /*first_count=*/2, nullptr);
    elem.hook_.driver = &driver;
    elem.hook_.fn = [](IncrementalMarkingTestDriver* d) { d->FinishGC(); };
    driver.StartGC();
    driver.TriggerMarkingSteps();
    TrackedBackingItem::destructed_count_ = 0;
    holder->out_of_line_dual_.push_back(std::move(elem));
  }
  EXPECT_EQ(0u, TrackedBackingItem::destructed_count_);
  EXPECT_TRUE(first_observer);
  ASSERT_EQ(1u, holder->out_of_line_dual_.size());
  EXPECT_EQ(2u, holder->out_of_line_dual_[0].first_.size());

  // Move inline nested backing into already-marked inline vector.
  WeakPersistent<LinkedObject> inline_observer =
      MakeGarbageCollected<LinkedObject>();
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    DualVectorElement elem(inline_observer.Get(), /*first_count=*/1, nullptr);
    elem.hook_.driver = &driver;
    elem.hook_.fn = [](IncrementalMarkingTestDriver* d) { d->FinishGC(); };
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->inline_dual_.push_back(std::move(elem));
  }
  EXPECT_TRUE(inline_observer);
  ASSERT_EQ(1u, holder->inline_dual_.size());
  ASSERT_EQ(1u, holder->inline_dual_[0].first_.size());
  EXPECT_EQ(inline_observer.Get(),
            holder->inline_dual_[0].first_[0].obj_.Get());
}

TEST_F(IncrementalMarkingTest,
       HeapVectorCopyNestedDequeAndHashMapDuringMarking) {
  ClearOutOldGarbage();

  Persistent<NestedCollectionsHolder> holder =
      MakeGarbageCollected<NestedCollectionsHolder>();
  WeakPersistent<LinkedObject> deque_observer =
      MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> map_observer =
      MakeGarbageCollected<LinkedObject>();
  Persistent<LinkedObject> weak_key = MakeGarbageCollected<LinkedObject>();
  WeakPersistent<LinkedObject> weak_val_observer =
      MakeGarbageCollected<LinkedObject>();

  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    DequeAndMapElement stack_elem(deque_observer.Get(), map_observer.Get(),
                                  weak_key.Get(), weak_val_observer.Get());
    stack_elem.hook_.driver = &driver;
    stack_elem.hook_.fn = [](IncrementalMarkingTestDriver* d) {
      d->FinishGC();
    };
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->deque_and_map_.push_back(stack_elem);
    // All observers must stay alive through the copy; the stack source itself
    // is not scanned under `kNoHeapPointers` so only `holder` keeps them alive.
    EXPECT_TRUE(deque_observer);
    EXPECT_TRUE(map_observer);
    EXPECT_TRUE(weak_val_observer);
    ASSERT_EQ(1u, holder->deque_and_map_.size());
    ASSERT_EQ(1u, holder->deque_and_map_[0].deque_.size());
    EXPECT_EQ(deque_observer.Get(), holder->deque_and_map_[0].deque_[0].Get());
    ASSERT_EQ(1u, holder->deque_and_map_[0].map_.size());
    EXPECT_EQ(2, holder->deque_and_map_[0].map_.at(1).value_);
    EXPECT_EQ(map_observer.Get(),
              holder->deque_and_map_[0].map_.at(1).obj_.Get());
    EXPECT_EQ(weak_val_observer.Get(),
              holder->deque_and_map_[0].weak_map_.at(weak_key.Get()));
  }
}

TEST_F(IncrementalMarkingTest, HeapVectorDefaultInitNestedVectorDuringMarking) {
  ClearOutOldGarbage();

  Persistent<NestedCollectionsHolder> holder =
      MakeGarbageCollected<NestedCollectionsHolder>();
  TrackedBackingItem::destructed_count_ = 0;
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    DefaultInitNestedElement::g_driver = &driver;
    driver.StartGC();
    driver.TriggerMarkingSteps();
    holder->default_init_.resize(1);
    DefaultInitNestedElement::g_driver = nullptr;
  }
  EXPECT_EQ(0u, TrackedBackingItem::destructed_count_);
  ASSERT_EQ(1u, holder->default_init_.size());
  EXPECT_EQ(2u, holder->default_init_[0].first_.size());
}

TEST_F(IncrementalMarkingTest, HeapVectorMidCopyMarkingStepOnGreyParent) {
  ClearOutOldGarbage();

  Persistent<NestedCollectionsHolder> holder =
      MakeGarbageCollected<NestedCollectionsHolder>();
  holder->step_outer_.reserve(2);

  WeakPersistent<LinkedObject> second_item_observer =
      MakeGarbageCollected<LinkedObject>();
  {
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    auto* unrooted_src =
        MakeGarbageCollected<GCedHeapVector<StepOuterElement>>();
    unrooted_src->emplace_back();
    (*unrooted_src)[0].items_.emplace_back(
        MakeGarbageCollected<LinkedObject>(),
        [](IncrementalMarkingTestDriver* d) { d->TriggerMarkingSteps(); },
        &driver);
    (*unrooted_src)[0].items_.emplace_back(second_item_observer.Get());

    driver.StartGC();
    // Do NOT run marking steps yet so `holder` and `holder->step_outer_` are
    // still grey/untraced when the copy begins.
    holder->step_outer_ = *unrooted_src;
    driver.FinishGC();
  }
  EXPECT_TRUE(second_item_observer);
  ASSERT_EQ(1u, holder->step_outer_.size());
  ASSERT_EQ(2u, holder->step_outer_[0].items_.size());
  EXPECT_EQ(second_item_observer.Get(),
            holder->step_outer_[0].items_[1].obj_.Get());
}

#if defined(CPPGC_CAGED_HEAP)
// On caged-heap builds, `BackingWriteBarrier` bails out via `AreWithinCage`
// when the container lives on the stack; non-caged-heap write barriers ignore
// the slot address and mark unconditionally.
TEST_F(IncrementalMarkingTest, StackHeapCollectionsCopyMoveInCtorNoBarrier) {
  ClearOutOldGarbage();
  {
    WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
    auto* vec = MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>>>();
    vec->push_back(obj);
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    {
      HeapVector<Member<LinkedObject>> copy(*vec);
      HeapVector<Member<LinkedObject>> moved(std::move(copy));
    }
    driver.FinishGC();
    EXPECT_FALSE(obj);
  }
  {
    WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
    auto* vec = MakeGarbageCollected<GCedHeapVector<Member<LinkedObject>, 2>>();
    vec->push_back(obj);
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    {
      HeapVector<Member<LinkedObject>, 2> copy(*vec);
      HeapVector<Member<LinkedObject>, 2> moved(std::move(copy));
    }
    driver.FinishGC();
    EXPECT_FALSE(obj);
  }
  {
    WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
    HeapDeque<Member<LinkedObject>> deq;
    deq.push_back(obj);
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    {
      HeapDeque<Member<LinkedObject>> copy(deq);
      HeapDeque<Member<LinkedObject>> moved(std::move(copy));
    }
    driver.FinishGC();
    EXPECT_FALSE(obj);
  }
  {
    WeakPersistent<LinkedObject> obj = MakeGarbageCollected<LinkedObject>();
    HeapHashMap<int, Member<LinkedObject>> map;
    map.insert(1, obj);
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    {
      HeapHashMap<int, Member<LinkedObject>> copy(map);
      HeapHashMap<int, Member<LinkedObject>> moved(std::move(copy));
    }
    driver.FinishGC();
    EXPECT_FALSE(obj);
  }
  {
    WeakPersistent<LinkedObject> key = MakeGarbageCollected<LinkedObject>();
    WeakPersistent<LinkedObject> val = MakeGarbageCollected<LinkedObject>();
    Persistent<NestedCollectionsHolder> holder =
        MakeGarbageCollected<NestedCollectionsHolder>();
    holder->weak_map_.insert(key, val);
    IncrementalMarkingTestDriver driver(ThreadState::Current());
    driver.StartGC();
    driver.TriggerMarkingSteps();
    {
      // Copying a weak table into a stack-local must not strongify either the
      // source backing or the stack-local copy's backing.
      HeapHashMap<WeakMember<LinkedObject>, Member<LinkedObject>> copy(
          holder->weak_map_);
    }
    driver.FinishGC();
    EXPECT_FALSE(key);
    EXPECT_FALSE(val);
    EXPECT_TRUE(holder->weak_map_.empty());
  }
}
#endif  // defined(CPPGC_CAGED_HEAP)

}  // namespace incremental_marking_test
}  // namespace blink
