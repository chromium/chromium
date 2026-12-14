// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/containers/id_map.h"

#include <stdint.h>

#include <array>
#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/not_fatal_until.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

namespace {

class TestObject {};

class DestructorCounter {
 public:
  explicit DestructorCounter(int* counter) : counter_(counter) {}
  ~DestructorCounter() { ++(*counter_); }

 private:
  raw_ptr<int> counter_;
};

}  // namespace

TEST(IDMapTest, Basic) {
  IDMap<TestObject*> map;
  EXPECT_TRUE(map.IsEmpty());
  EXPECT_EQ(0U, map.size());

  TestObject obj1;
  TestObject obj2;

  int32_t id1 = map.Add(&obj1);
  EXPECT_FALSE(map.IsEmpty());
  EXPECT_EQ(1U, map.size());
  EXPECT_EQ(&obj1, map.Lookup(id1));

  int32_t id2 = map.Add(&obj2);
  EXPECT_FALSE(map.IsEmpty());
  EXPECT_EQ(2U, map.size());

  EXPECT_EQ(&obj1, map.Lookup(id1));
  EXPECT_EQ(&obj2, map.Lookup(id2));

  map.Remove(id1);
  EXPECT_FALSE(map.IsEmpty());
  EXPECT_EQ(1U, map.size());

  map.Remove(id2);
  EXPECT_TRUE(map.IsEmpty());
  EXPECT_EQ(0U, map.size());

  map.AddWithID(&obj1, 1);
  map.AddWithID(&obj2, 2);
  EXPECT_EQ(&obj1, map.Lookup(1));
  EXPECT_EQ(&obj2, map.Lookup(2));

  EXPECT_EQ(&obj2, map.Replace(2, &obj1));
  EXPECT_EQ(&obj1, map.Lookup(2));

  EXPECT_EQ(0, map.live_iterator_count());
}

TEST(IDMapTest, IteratorRemainsValidWhenRemovingCurrentElement) {
  IDMap<TestObject*> map;

  TestObject obj1;
  TestObject obj2;
  TestObject obj3;

  map.Add(&obj1);
  map.Add(&obj2);
  map.Add(&obj3);

  {
    IDMap<TestObject*>::const_iterator iter(&map);

    EXPECT_EQ(1, map.live_iterator_count());

    while (!iter.IsAtEnd()) {
      map.Remove(iter.GetCurrentKey());
      iter.Advance();
    }

    // Test that while an iterator is still in scope, we get the map emptiness
    // right (http://crbug.com/35571).
    EXPECT_TRUE(map.IsEmpty());
    EXPECT_EQ(0U, map.size());
  }

  EXPECT_TRUE(map.IsEmpty());
  EXPECT_EQ(0U, map.size());

  EXPECT_EQ(0, map.live_iterator_count());
}

TEST(IDMapTest, IteratorRemainsValidWhenRemovingOtherElements) {
  IDMap<TestObject*> map;

  const int kCount = 5;
  TestObject obj[kCount];

  for (auto& i : obj) {
    map.Add(&i);
  }

  // IDMap has no predictable iteration order.
  std::array<int32_t, kCount> ids_in_iteration_order;
  std::array<const TestObject*, kCount> objs_in_iteration_order;
  int counter = 0;
  for (IDMap<TestObject*>::const_iterator iter(&map); !iter.IsAtEnd();
       iter.Advance()) {
    ids_in_iteration_order[counter] = iter.GetCurrentKey();
    objs_in_iteration_order[counter] = iter.GetCurrentValue();
    counter++;
  }

  counter = 0;
  for (IDMap<TestObject*>::const_iterator iter(&map); !iter.IsAtEnd();
       iter.Advance()) {
    EXPECT_EQ(1, map.live_iterator_count());

    switch (counter) {
      case 0:
        EXPECT_EQ(ids_in_iteration_order[0], iter.GetCurrentKey());
        EXPECT_EQ(objs_in_iteration_order[0], iter.GetCurrentValue());
        map.Remove(ids_in_iteration_order[1]);
        break;
      case 1:
        EXPECT_EQ(ids_in_iteration_order[2], iter.GetCurrentKey());
        EXPECT_EQ(objs_in_iteration_order[2], iter.GetCurrentValue());
        map.Remove(ids_in_iteration_order[3]);
        break;
      case 2:
        EXPECT_EQ(ids_in_iteration_order[4], iter.GetCurrentKey());
        EXPECT_EQ(objs_in_iteration_order[4], iter.GetCurrentValue());
        map.Remove(ids_in_iteration_order[0]);
        break;
      default:
        FAIL() << "should not have that many elements";
    }

    counter++;
  }

  EXPECT_EQ(0, map.live_iterator_count());
}

TEST(IDMapTest, CopyIterator) {
  IDMap<TestObject*> map;

  TestObject obj1;
  TestObject obj2;
  TestObject obj3;

  map.Add(&obj1);
  map.Add(&obj2);
  map.Add(&obj3);

  EXPECT_EQ(0, map.live_iterator_count());

  {
    IDMap<TestObject*>::const_iterator iter1(&map);
    EXPECT_EQ(1, map.live_iterator_count());

    // Make sure that copying the iterator correctly increments
    // map's live iterator count.
    IDMap<TestObject*>::const_iterator iter2(iter1);
    EXPECT_EQ(2, map.live_iterator_count());
  }

  // Make sure after destroying all iterators the map's live iterator count
  // returns to initial state.
  EXPECT_EQ(0, map.live_iterator_count());
}

TEST(IDMapTest, CopyIteratorOnRemovedEntry) {
  using Iterator = IDMap<std::unique_ptr<DestructorCounter>>::const_iterator;

  int destruction_count = 0;
  IDMap<std::unique_ptr<DestructorCounter>> map;
  map.Add(std::make_unique<DestructorCounter>(&destruction_count));
  map.Add(std::make_unique<DestructorCounter>(&destruction_count));

  {
    auto iter1 = std::make_unique<Iterator>(&map);

    const int32_t removed_key = iter1->GetCurrentKey();
    map.Remove(removed_key);
    EXPECT_EQ(removed_key, iter1->GetCurrentKey());
    EXPECT_EQ(nullptr, iter1->GetCurrentValue());

    // Copying an iterator preserves its position rather than advancing over
    // the removed entry.
    Iterator iter2(*iter1);
    EXPECT_FALSE(iter2.IsAtEnd());
    EXPECT_EQ(removed_key, iter2.GetCurrentKey());
    EXPECT_EQ(nullptr, iter2.GetCurrentValue());

    // A freshly constructed iterator still skips entries already queued for
    // removal.
    {
      Iterator fresh(&map);
      EXPECT_FALSE(fresh.IsAtEnd());
      EXPECT_NE(removed_key, fresh.GetCurrentKey());
      EXPECT_NE(nullptr, fresh.GetCurrentValue());
    }

    // Destroying the original leaves the entry uncompacted while `iter2` is
    // still alive.
    iter1.reset();
    EXPECT_EQ(0, destruction_count);
    EXPECT_FALSE(iter2.IsAtEnd());
    EXPECT_EQ(removed_key, iter2.GetCurrentKey());
    EXPECT_EQ(nullptr, iter2.GetCurrentValue());

    iter2.Advance();
    EXPECT_FALSE(iter2.IsAtEnd());
    EXPECT_NE(removed_key, iter2.GetCurrentKey());
    EXPECT_NE(nullptr, iter2.GetCurrentValue());
  }

  EXPECT_EQ(1, destruction_count);
}

TEST(IDMapTest, AssignIterator) {
  IDMap<TestObject*> map;

  TestObject obj1;
  TestObject obj2;
  TestObject obj3;

  map.Add(&obj1);
  map.Add(&obj2);
  map.Add(&obj3);

  EXPECT_EQ(0, map.live_iterator_count());

  {
    IDMap<TestObject*>::const_iterator iter1(&map);
    EXPECT_EQ(1, map.live_iterator_count());

    {
      IDMap<TestObject*>::const_iterator iter2(&map);
      EXPECT_EQ(2, map.live_iterator_count());

      iter2.Advance();
      ASSERT_NE(iter1.GetCurrentKey(), iter2.GetCurrentKey());

      // Assigning between two iterators on the same map leaves the map's
      // live iterator count unchanged.
      iter1 = iter2;
      EXPECT_EQ(2, map.live_iterator_count());
      EXPECT_EQ(iter2.GetCurrentKey(), iter1.GetCurrentKey());
      EXPECT_EQ(iter2.GetCurrentValue(), iter1.GetCurrentValue());
    }

    EXPECT_EQ(1, map.live_iterator_count());
  }

  // Make sure after destroying all iterators the map's live iterator count
  // returns to initial state.
  EXPECT_EQ(0, map.live_iterator_count());
}

TEST(IDMapTest, AssignIteratorDifferentMap) {
  using Iterator = IDMap<std::unique_ptr<DestructorCounter>>::const_iterator;

  int destruction_count1 = 0;
  int destruction_count2 = 0;
  IDMap<std::unique_ptr<DestructorCounter>> map1;
  IDMap<std::unique_ptr<DestructorCounter>> map2;
  const int32_t id1 =
      map1.Add(std::make_unique<DestructorCounter>(&destruction_count1));
  auto obj2 = std::make_unique<DestructorCounter>(&destruction_count2);
  const DestructorCounter* obj2_ptr = obj2.get();
  const int32_t id2 = map2.Add(std::move(obj2));

  {
    Iterator iter1(&map1);
    EXPECT_EQ(1, map1.live_iterator_count());

    // Defer deletion in `map1` while `iter1` is alive.
    map1.Remove(id1);
    EXPECT_EQ(0, destruction_count1);

    {
      Iterator iter2(&map2);
      EXPECT_EQ(1, map2.live_iterator_count());

      // Reassigning `iter1` to `map2` should decrement `map1`'s count to 0
      // (triggering compaction) and increment `map2`'s count.
      iter1 = iter2;
      EXPECT_EQ(0, map1.live_iterator_count());
      EXPECT_EQ(1, destruction_count1);
      EXPECT_EQ(2, map2.live_iterator_count());
      EXPECT_EQ(id2, iter1.GetCurrentKey());
      EXPECT_EQ(obj2_ptr, iter1.GetCurrentValue());
    }

    EXPECT_EQ(1, map2.live_iterator_count());
  }

  EXPECT_EQ(0, map2.live_iterator_count());
  EXPECT_EQ(0, destruction_count2);
}

TEST(IDMapTest, SelfAssignIterator) {
  using Iterator = IDMap<std::unique_ptr<DestructorCounter>>::const_iterator;

  int destruction_count = 0;
  IDMap<std::unique_ptr<DestructorCounter>> map;
  map.Add(std::make_unique<DestructorCounter>(&destruction_count));
  map.Add(std::make_unique<DestructorCounter>(&destruction_count));

  {
    Iterator iter(&map);
    EXPECT_EQ(1, map.live_iterator_count());

    const int32_t removed_key = iter.GetCurrentKey();
    map.Remove(removed_key);
    EXPECT_EQ(0, destruction_count);

    // Self-assignment must not drop `live_iterator_count_` to 0 (which would
    // compact `map` and invalidate `iter`) or leak a count.
    // Assign through a reference to avoid -Wself-assign-overloaded.
    auto& iter_ref = iter;
    iter = iter_ref;
    EXPECT_EQ(1, map.live_iterator_count());
    EXPECT_EQ(0, destruction_count);
    EXPECT_FALSE(iter.IsAtEnd());
    EXPECT_EQ(removed_key, iter.GetCurrentKey());
    EXPECT_EQ(nullptr, iter.GetCurrentValue());
  }

  EXPECT_EQ(0, map.live_iterator_count());
  EXPECT_EQ(1, destruction_count);
}

TEST(IDMapTest, IteratorRemainsValidWhenClearing) {
  IDMap<TestObject*> map;

  const int kCount = 5;
  TestObject obj[kCount];

  for (auto& i : obj) {
    map.Add(&i);
  }

  // IDMap has no predictable iteration order.
  std::array<int32_t, kCount> ids_in_iteration_order;
  std::array<const TestObject*, kCount> objs_in_iteration_order;
  int counter = 0;
  for (IDMap<TestObject*>::const_iterator iter(&map); !iter.IsAtEnd();
       iter.Advance()) {
    ids_in_iteration_order[counter] = iter.GetCurrentKey();
    objs_in_iteration_order[counter] = iter.GetCurrentValue();
    counter++;
  }

  counter = 0;
  for (IDMap<TestObject*>::const_iterator iter(&map); !iter.IsAtEnd();
       iter.Advance()) {
    switch (counter) {
      case 0:
        EXPECT_EQ(ids_in_iteration_order[0], iter.GetCurrentKey());
        EXPECT_EQ(objs_in_iteration_order[0], iter.GetCurrentValue());
        break;
      case 1:
        EXPECT_EQ(ids_in_iteration_order[1], iter.GetCurrentKey());
        EXPECT_EQ(objs_in_iteration_order[1], iter.GetCurrentValue());
        map.Clear();
        EXPECT_TRUE(map.IsEmpty());
        EXPECT_EQ(0U, map.size());
        break;
      default:
        FAIL() << "should not have that many elements";
    }
    counter++;
  }

  EXPECT_TRUE(map.IsEmpty());
  EXPECT_EQ(0U, map.size());
}

TEST(IDMapTest, OwningPointersDeletesThemOnRemove) {
  const int kCount = 3;

  int external_del_count = 0;
  std::array<DestructorCounter*, kCount> external_obj;
  std::array<int, kCount> map_external_ids;

  int owned_del_count = 0;
  std::array<int, kCount> map_owned_ids;

  IDMap<DestructorCounter*> map_external;
  IDMap<std::unique_ptr<DestructorCounter>> map_owned;

  for (int i = 0; i < kCount; ++i) {
    external_obj[i] = new DestructorCounter(&external_del_count);
    map_external_ids[i] = map_external.Add(external_obj[i]);

    map_owned_ids[i] =
        map_owned.Add(std::make_unique<DestructorCounter>(&owned_del_count));
  }

  for (int i = 0; i < kCount; ++i) {
    EXPECT_EQ(external_del_count, 0);
    EXPECT_EQ(owned_del_count, i);

    map_external.Remove(map_external_ids[i]);
    map_owned.Remove(map_owned_ids[i]);
  }

  for (auto* i : external_obj) {
    delete i;
  }

  EXPECT_EQ(external_del_count, kCount);
  EXPECT_EQ(owned_del_count, kCount);
}

TEST(IDMapTest, OwningPointersDeletesThemOnClear) {
  const int kCount = 3;

  int external_del_count = 0;
  DestructorCounter* external_obj[kCount];

  int owned_del_count = 0;

  IDMap<DestructorCounter*> map_external;
  IDMap<std::unique_ptr<DestructorCounter>> map_owned;

  for (auto*& i : external_obj) {
    i = new DestructorCounter(&external_del_count);
    map_external.Add(i);

    map_owned.Add(std::make_unique<DestructorCounter>(&owned_del_count));
  }

  EXPECT_EQ(external_del_count, 0);
  EXPECT_EQ(owned_del_count, 0);

  map_external.Clear();
  map_owned.Clear();

  EXPECT_EQ(external_del_count, 0);
  EXPECT_EQ(owned_del_count, kCount);

  for (auto* i : external_obj) {
    delete i;
  }

  EXPECT_EQ(external_del_count, kCount);
  EXPECT_EQ(owned_del_count, kCount);
}

TEST(IDMapTest, OwningPointersDeletesThemOnDestruct) {
  const int kCount = 3;

  int external_del_count = 0;
  DestructorCounter* external_obj[kCount];

  int owned_del_count = 0;

  {
    IDMap<DestructorCounter*> map_external;
    IDMap<std::unique_ptr<DestructorCounter>> map_owned;

    for (auto*& i : external_obj) {
      i = new DestructorCounter(&external_del_count);
      map_external.Add(i);

      map_owned.Add(std::make_unique<DestructorCounter>(&owned_del_count));
    }
  }

  EXPECT_EQ(external_del_count, 0);

  for (auto* i : external_obj) {
    delete i;
  }

  EXPECT_EQ(external_del_count, kCount);
  EXPECT_EQ(owned_del_count, kCount);
}

TEST(IDMapTest, Int64KeyType) {
  IDMap<TestObject*, int64_t> map;
  TestObject obj1;
  const int64_t kId1 = 999999999999999999;

  map.AddWithID(&obj1, kId1);
  EXPECT_EQ(&obj1, map.Lookup(kId1));

  IDMap<TestObject*, int64_t>::const_iterator iter(&map);
  ASSERT_FALSE(iter.IsAtEnd());
  EXPECT_EQ(kId1, iter.GetCurrentKey());
  EXPECT_EQ(&obj1, iter.GetCurrentValue());
  iter.Advance();
  ASSERT_TRUE(iter.IsAtEnd());

  map.Remove(kId1);
  EXPECT_TRUE(map.IsEmpty());
}

TEST(IDMapTest, RemovedValueHandling) {
  TestObject obj;
  IDMap<TestObject*> map;
  int key = map.Add(&obj);

  {
    IDMap<TestObject*>::iterator itr(&map);
    // Queues the `key` for removal.
    map.Clear();
    // Removes nothing, already queued.
    map.Remove(key);
    // Can not replace a key that is not present. If it's queued for removal
    // it's not present.
    EXPECT_CHECK_DEATH(map.Replace(key, &obj));
    EXPECT_FALSE(map.Lookup(key));
    EXPECT_FALSE(itr.IsAtEnd());
    EXPECT_FALSE(itr.GetCurrentValue());

    EXPECT_TRUE(map.IsEmpty());
    // Adding while an iterator is alive is not allowed, even for a key queued
    // for removal.
    EXPECT_CHECK_DEATH(map.AddWithID(&obj, key), base::NotFatalUntil::M163);
    EXPECT_CHECK_DEATH(map.Add(&obj), base::NotFatalUntil::M163);
  }

  // Once the iterator is destroyed, the queued removal is compacted and the
  // key can be added again.
  map.AddWithID(&obj, key);
  EXPECT_EQ(1u, map.size());
  EXPECT_EQ(&obj, map.Lookup(key));
}

TEST(IDMapTest, AddDuringIterationCheckFails) {
  TestObject obj1;
  TestObject obj2;
  IDMap<TestObject*> map;
  map.Add(&obj1);

  {
    IDMap<TestObject*>::const_iterator iter(&map);
    EXPECT_CHECK_DEATH(map.Add(&obj2), base::NotFatalUntil::M163);

    // Still disallowed even after advancing to the end while the iterator is
    // alive.
    iter.Advance();
    ASSERT_TRUE(iter.IsAtEnd());
    EXPECT_CHECK_DEATH(map.Add(&obj2), base::NotFatalUntil::M163);
  }

  // Allowed again once all iterators have been destroyed.
  map.Add(&obj2);
  EXPECT_EQ(2u, map.size());
}

TEST(IDMapTest, AddWithIDDuringIterationCheckFails) {
  TestObject obj1;
  TestObject obj2;
  IDMap<TestObject*> map;
  map.AddWithID(&obj1, 1);

  {
    IDMap<TestObject*>::const_iterator iter(&map);
    EXPECT_CHECK_DEATH(map.AddWithID(&obj2, 2), base::NotFatalUntil::M163);

    // Still disallowed even after advancing to the end while the iterator is
    // alive.
    iter.Advance();
    ASSERT_TRUE(iter.IsAtEnd());
    EXPECT_CHECK_DEATH(map.AddWithID(&obj2, 2), base::NotFatalUntil::M163);
  }

  // Allowed again once all iterators have been destroyed.
  map.AddWithID(&obj2, 2);
  EXPECT_EQ(2u, map.size());
}

}  // namespace base
