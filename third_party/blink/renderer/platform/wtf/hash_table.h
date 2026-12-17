/*
 * Copyright (C) 2005, 2006, 2007, 2008, 2011, 2012 Apple Inc. All rights
 * reserved.
 * Copyright (C) 2008 David Levin <levin@chromium.org>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Library
 * General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_HASH_TABLE_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_HASH_TABLE_H_

#include <array>
#include <memory>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/dcheck_is_on.h"
#include "base/memory/stack_allocated.h"
#include "base/numerics/checked_math.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/allocator/partition_allocator.h"
#include "third_party/blink/renderer/platform/wtf/assertions.h"
#include "third_party/blink/renderer/platform/wtf/atomic_operations.h"
#include "third_party/blink/renderer/platform/wtf/construct_traits.h"
#include "third_party/blink/renderer/platform/wtf/gc_plugin.h"
#include "third_party/blink/renderer/platform/wtf/hash_traits.h"
#include "third_party/blink/renderer/platform/wtf/type_traits.h"
#include "third_party/blink/renderer/platform/wtf/wtf_buildflags.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

#if !defined(DUMP_HASHTABLE_STATS)
#define DUMP_HASHTABLE_STATS 0
#endif

#if !defined(DUMP_HASHTABLE_STATS_PER_TABLE)
#define DUMP_HASHTABLE_STATS_PER_TABLE 0
#endif

#if DUMP_HASHTABLE_STATS
#include "third_party/blink/renderer/platform/wtf/threading.h"
#endif

#if DUMP_HASHTABLE_STATS
#if DUMP_HASHTABLE_STATS_PER_TABLE

#define UPDATE_PROBE_COUNTS()                                          \
  ++stat_probe_count;                                                  \
  HashTableStats::Instance().RecordCollisionAtCount(stat_probe_count); \
  ++per_table_probe_count;                                             \
  stats_->RecordCollisionAtCount(per_table_probe_count)
#define UPDATE_ACCESS_COUNTS()                                  \
  HashTableStats::Instance().num_accesses.fetch_add(            \
      1, std::memory_order_relaxed);                            \
  int stat_probe_count = 0;                                     \
  stats_->num_accesses.fetch_add(1, std::memory_order_relaxed); \
  int per_table_probe_count = 0
#else
#define UPDATE_PROBE_COUNTS() \
  ++stat_probe_count;         \
  HashTableStats::Instance().RecordCollisionAtCount(stat_probe_count)
#define UPDATE_ACCESS_COUNTS()                       \
  HashTableStats::Instance().num_accesses.fetch_add( \
      1, std::memory_order_relaxed);                 \
  int stat_probe_count = 0
#endif
#else
#if DUMP_HASHTABLE_STATS_PER_TABLE
#define UPDATE_PROBE_COUNTS() \
  ++per_table_probe_count;    \
  stats_->RecordCollisionAtCount(per_table_probe_count)
#define UPDATE_ACCESS_COUNTS()                                  \
  stats_->num_accesses.fetch_add(1, std::memory_order_relaxed); \
  int per_able_probe_count = 0
#else
#define UPDATE_PROBE_COUNTS() \
  do {                        \
  } while (0)
#define UPDATE_ACCESS_COUNTS() \
  do {                         \
  } while (0)
#endif
#endif

namespace blink {

#if DCHECK_IS_ON() || BUILDFLAG(ENABLE_HEAP_HASH_TABLE_MODIFICATION_CHECKS)
inline constexpr bool kEnableHeapHashTableModificationChecks = true;
#else
inline constexpr bool kEnableHeapHashTableModificationChecks = false;
#endif

#if DCHECK_IS_ON() || BUILDFLAG(ENABLE_HASH_TABLE_MODIFICATION_CHECKS)
inline constexpr bool kEnableHashTableModificationChecks = true;
#else
inline constexpr bool kEnableHashTableModificationChecks = false;
#endif

template <typename Allocator>
inline constexpr bool kEnableHashTableModificationChecksForAllocator =
    (Allocator::kIsGarbageCollected &&
     kEnableHeapHashTableModificationChecks) ||
    (!Allocator::kIsGarbageCollected && kEnableHashTableModificationChecks);

#if DUMP_HASHTABLE_STATS || DUMP_HASHTABLE_STATS_PER_TABLE
struct WTF_EXPORT HashTableStats {
  HashTableStats() = default;

  // The following variables are all atomically incremented when modified.
  std::atomic_int num_accesses{0};
  std::atomic_int num_rehashes{0};
  std::atomic_int num_removes{0};
  std::atomic_int num_reinserts{0};

  // The following variables are only modified in the recordCollisionAtCount
  // method within a mutex.
  int max_collisions = 0;
  int num_collisions = 0;
  std::array<int, 4096> collision_graph{};

  void Copy(const HashTableStats& other);
  void RecordCollisionAtCount(int count);
  void DumpStats();

  static HashTableStats& Instance();

 private:
  void RecordCollisionAtCountWithoutLock(int count);
  void DumpStatsWithoutLock();
};

#if DUMP_HASHTABLE_STATS_PER_TABLE
template <typename Allocator, bool kIsGcType = Allocator::kIsGarbageCollected>
class HashTableStatsPtr;

template <typename Allocator>
class HashTableStatsPtr<Allocator, false> final {
  STATIC_ONLY(HashTableStatsPtr);

 public:
  static std::unique_ptr<HashTableStats> Create() {
    return std::make_unique<HashTableStats>();
  }

  static std::unique_ptr<HashTableStats> Copy(
      const std::unique_ptr<HashTableStats>& other) {
    if (!other)
      return nullptr;
    std::unique_ptr<HashTableStats> obj = Create();
    obj->Copy(*other);
    return obj;
  }

  static void swap(std::unique_ptr<HashTableStats>& stats,
                   std::unique_ptr<HashTableStats>& other) {
    stats.swap(other);
  }
};

template <typename Allocator>
class HashTableStatsPtr<Allocator, true> final {
  STATIC_ONLY(HashTableStatsPtr);

 public:
  static HashTableStats* Create() {
    // TODO(cavalcantii): fix this.
    return new HashTableStats;
  }

  static HashTableStats* Copy(const HashTableStats* other) {
    if (!other)
      return nullptr;
    HashTableStats* obj = Create();
    obj->Copy(*other);
    return obj;
  }

  static void swap(HashTableStats*& stats, HashTableStats*& other) {
    std::swap(stats, other);
  }
};
#endif
#endif

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class HashTable;
template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class HashTableIterator;
template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class HashTableConstIterator;
template <WeakHandlingFlag x,
          typename T,
          typename U,
          typename V,
          typename W,
          typename X,
          typename Y>
struct WeakProcessingHashTableHelper;

enum HashItemKnownGoodTag { kHashItemKnownGood };

// Base class that is marked as stack allocated if Allocator is a garbage
// collected allocator. Used as a base for hash table iterators to mark
// iterators to garbage collected hash table as stack allocated.
template <typename Allocator>
class ConditionallyStackAllocatedHashTableIteratorBase;

template <typename Allocator>
  requires(Allocator::kIsGarbageCollected)
class ConditionallyStackAllocatedHashTableIteratorBase<Allocator> {
  STACK_ALLOCATED();
};

template <typename Allocator>
  requires(!Allocator::kIsGarbageCollected)
class ConditionallyStackAllocatedHashTableIteratorBase<Allocator> {};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class HashTableConstIterator final
    : public ConditionallyStackAllocatedHashTableIteratorBase<Allocator> {
  using HashTableType =
      HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using iterator =
      HashTableIterator<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using const_iterator = HashTableConstIterator<Key,
                                                Value,
                                                Extractor,
                                                Traits,
                                                KeyTraits,
                                                Allocator>;
  using value_type = Value;
  using GetType = typename Traits::IteratorConstGetType;
  using PointerType = const value_type*;

  static constexpr bool kCheckModifications =
      kEnableHashTableModificationChecksForAllocator<Allocator>;

  friend class HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  friend class HashTableIterator<Key,
                                 Value,
                                 Extractor,
                                 Traits,
                                 KeyTraits,
                                 Allocator>;

  ALWAYS_INLINE void SkipEmptyBuckets() {
    // SAFETY: Advances `position_` until reaching `end_position_`.
    while (position_ != end_position_ &&
           HashTableType::IsEmptyOrDeletedBucket(*position_)) {
      UNSAFE_BUFFERS(++position_);
    }
  }

  ALWAYS_INLINE void ReverseSkipEmptyBuckets() {
    // SAFETY: Don't need to check for out-of-bounds positions, as
    // `begin_position_` is always going to be a non-empty bucket.
    while (HashTableType::IsEmptyOrDeletedBucket(*position_)) {
#if DCHECK_IS_ON()
      DCHECK_NE(position_, begin_position_);
#endif
      UNSAFE_BUFFERS(--position_);
    }
  }

  ALWAYS_INLINE HashTableConstIterator(PointerType position,
                                       PointerType begin_position,
                                       PointerType end_position,
                                       const HashTableType* container)
      : position_(position),
        end_position_(end_position)
#if DCHECK_IS_ON()
        ,
        begin_position_(begin_position)
#endif
  {
    if constexpr (kCheckModifications) {
      modification_state_.container = container;
      modification_state_.container_modifications = container->Modifications();
    }
    SkipEmptyBuckets();
  }

  ALWAYS_INLINE HashTableConstIterator(PointerType position,
                                       PointerType begin_position,
                                       PointerType end_position,
                                       const HashTableType* container,
                                       HashItemKnownGoodTag)
      : position_(position),
        end_position_(end_position)
#if DCHECK_IS_ON()
        ,
        begin_position_(begin_position)
#endif
  {
    if constexpr (kCheckModifications) {
      modification_state_.container = container;
      modification_state_.container_modifications = container->Modifications();
    }
  }

 public:
  constexpr HashTableConstIterator() = default;

  ALWAYS_INLINE void CheckModifications() const {
    if constexpr (kCheckModifications) {
      // HashTable and collections that build on it do not support
      // modifications while there is an iterator in use. The exception is
      // non-weak LinkedHashSet, which has its own iterators that tolerate
      // modification of the underlying set.

      CHECK_EQ(modification_state_.container_modifications,
               modification_state_.container->Modifications())
          << "HashTable modified while being iterated.";
#if DCHECK_IS_ON()
      DCHECK(!modification_state_.container->AccessForbidden());
#endif
    }
  }

  ALWAYS_INLINE GetType Get() const {
    CheckModifications();
    return position_;
  }
  ALWAYS_INLINE typename Traits::IteratorConstReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE const_iterator& operator++() {
    DCHECK_NE(position_, end_position_);
    CheckModifications();
    UNSAFE_TODO(++position_);
    SkipEmptyBuckets();
    return *this;
  }

  ALWAYS_INLINE const_iterator operator++(int) {
    auto copy = *this;
    ++(*this);
    return copy;
  }

  ALWAYS_INLINE const_iterator& operator--() {
#if DCHECK_IS_ON()
    DCHECK_NE(position_, begin_position_);
#endif
    CheckModifications();
    UNSAFE_TODO(--position_);
    ReverseSkipEmptyBuckets();
    return *this;
  }

  ALWAYS_INLINE const_iterator operator--(int) {
    auto copy = *this;
    --(*this);
    return copy;
  }

  // Comparison.
  ALWAYS_INLINE bool operator==(const const_iterator& other) const {
    return position_ == other.position_;
  }
  ALWAYS_INLINE bool operator==(const iterator& other) const {
    return *this == static_cast<const_iterator>(other);
  }

  std::ostream& PrintTo(std::ostream& stream) const {
    if (position_ == end_position_)
      return stream << "iterator representing <end>";
    // TODO(tkent): Change |position_| to |*position_| to show the
    // pointed object. It requires a lot of new stream printer functions.
    return stream << "iterator pointing to " << position_;
  }

 private:
  PointerType position_ = nullptr;
  PointerType end_position_ = nullptr;
#if DCHECK_IS_ON()
  PointerType begin_position_ = nullptr;
#endif
  struct ModificationTrackingState {
    const HashTableType* container = nullptr;
    uint32_t container_modifications = 0;
  };
  struct NoModificationTrackingState {};
  NO_UNIQUE_ADDRESS
  std::conditional_t<kCheckModifications,
                     ModificationTrackingState,
                     NoModificationTrackingState>
      modification_state_;
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
std::ostream& operator<<(std::ostream& stream,
                         const HashTableConstIterator<Key,
                                                      Value,
                                                      Extractor,
                                                      Traits,
                                                      KeyTraits,
                                                      Allocator>& iterator) {
  return iterator.PrintTo(stream);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class HashTableIterator final
    : public ConditionallyStackAllocatedHashTableIteratorBase<Allocator> {
  using HashTableType =
      HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using iterator =
      HashTableIterator<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using const_iterator = HashTableConstIterator<Key,
                                                Value,
                                                Extractor,
                                                Traits,
                                                KeyTraits,
                                                Allocator>;
  using value_type = Value;
  using GetType = typename Traits::IteratorGetType;
  using PointerType = value_type*;

  friend class HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>;

  ALWAYS_INLINE HashTableIterator(PointerType pos,
                                  PointerType begin,
                                  PointerType end,
                                  const HashTableType* container)
      : iterator_(pos, begin, end, container) {}
  ALWAYS_INLINE HashTableIterator(PointerType pos,
                                  PointerType begin,
                                  PointerType end,
                                  const HashTableType* container,
                                  HashItemKnownGoodTag tag)
      : iterator_(pos, begin, end, container, tag) {}

 public:
  constexpr HashTableIterator() = default;

  // default copy, assignment and destructor are OK

  ALWAYS_INLINE GetType Get() const {
    return const_cast<GetType>(iterator_.Get());
  }
  ALWAYS_INLINE typename Traits::IteratorReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE iterator& operator++() {
    ++iterator_;
    return *this;
  }

  ALWAYS_INLINE iterator operator++(int) {
    auto copy = *this;
    ++(*this);
    return copy;
  }

  ALWAYS_INLINE iterator& operator--() {
    --iterator_;
    return *this;
  }

  ALWAYS_INLINE iterator operator--(int) {
    auto copy = *this;
    --(*this);
    return copy;
  }

  // Comparison.
  ALWAYS_INLINE bool operator==(const iterator& other) const {
    return iterator_ == other.iterator_;
  }
  ALWAYS_INLINE bool operator==(const const_iterator& other) const {
    return iterator_ == other;
  }

  // NOLINTNEXTLINE(google-explicit-constructor)
  ALWAYS_INLINE operator const_iterator() const { return iterator_; }
  std::ostream& PrintTo(std::ostream& stream) const {
    return iterator_.PrintTo(stream);
  }

 private:
  const_iterator iterator_;
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
std::ostream& operator<<(std::ostream& stream,
                         const HashTableIterator<Key,
                                                 Value,
                                                 Extractor,
                                                 Traits,
                                                 KeyTraits,
                                                 Allocator>& iterator) {
  return iterator.PrintTo(stream);
}

template <typename T,
          typename Allocator,
          typename Traits,
          bool kEnterGcForbiddenScope>
struct Mover {
  STATIC_ONLY(Mover);
  static void Move(T&& from, T& to) {
    to.~T();
    new (base::NotNullTag::kNotNull, &to) T(std::move(from));
  }
};

template <typename T, typename Allocator, typename Traits>
struct Mover<T, Allocator, Traits, true> {
  STATIC_ONLY(Mover);
  static void Move(T&& from, T& to) {
    Allocator::EnterGCForbiddenScope();
    to.~T();
    new (base::NotNullTag::kNotNull, &to) T(std::move(from));
    Allocator::LeaveGCForbiddenScope();
  }
};

template <typename KeyTraits>
class IdentityHashTranslator {
  STATIC_ONLY(IdentityHashTranslator);

 public:
  template <typename T>
  static uint32_t GetHash(const T& key) {
    return KeyTraits::GetHash(key);
  }
  template <typename T, typename U>
  static bool Equal(const T& a, const U& b) {
    return KeyTraits::Equal(a, b);
  }
  template <typename T, typename U, typename V>
  static void Store(T& location, U&&, V&& value) {
    location = std::forward<V>(value);
  }
};

template <typename HashTableType, typename ValueType>
struct HashTableAddResult final {
  STACK_ALLOCATED();

 public:
  HashTableAddResult([[maybe_unused]] const HashTableType* container,
                     ValueType* stored_value,
                     bool is_new_entry)
      : stored_value(stored_value),
        is_new_entry(is_new_entry)
#if ENABLE_SECURITY_ASSERT
        ,
        container_(container),
        container_modifications_(container->Modifications())
#endif
  {
    DCHECK(container);
  }

  ValueType* stored_value;
  bool is_new_entry;

#if ENABLE_SECURITY_ASSERT
  ~HashTableAddResult() {
    // If rehash happened before accessing storedValue, it's
    // use-after-free. Any modification may cause a rehash, so we check for
    // modifications here.

    // Rehash after accessing storedValue is harmless but will assert if the
    // AddResult destructor takes place after a modification. You may need
    // to limit the scope of the AddResult.
    SECURITY_DCHECK(container_modifications_ == container_->Modifications());
  }

 private:
  const HashTableType* container_;
  const uint32_t container_modifications_;
#endif
};

template <typename HashTranslator,
          typename KeyTraits,
          bool kSafeToCompareToEmptyOrDeleted>
struct HashTableKeyChecker {
  STATIC_ONLY(HashTableKeyChecker);
  // There's no simple generic way to make this check if
  // kSafeToCompareToEmptyOrDeleted is false, so the check always passes.
  template <typename T>
  static bool CheckKey(const T&) {
    return true;
  }
};

template <typename HashTranslator, typename KeyTraits>
struct HashTableKeyChecker<HashTranslator, KeyTraits, true> {
  STATIC_ONLY(HashTableKeyChecker);
  template <typename T>
  static bool CheckKey(const T& key) {
    // FIXME : Check also equality to the deleted value.
    return !HashTranslator::Equal(KeyTraits::EmptyValue(), key);
  }
};

// Note: empty or deleted key values are not allowed, using them may lead to
// undefined behavior.  For pointer keys this means that null pointers are not
// allowed unless you supply custom key traits.
template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
class GC_PLUGIN_IGNORE("crbug.com/428987863") HashTable final {
  DISALLOW_NEW();

 public:
  using iterator =
      HashTableIterator<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using const_iterator = HashTableConstIterator<Key,
                                                Value,
                                                Extractor,
                                                Traits,
                                                KeyTraits,
                                                Allocator>;
  using ValueTraits = Traits;
  using KeyType = Key;
  using KeyPeekInType = typename KeyTraits::PeekInType;
  using ValueType = Value;
  using ExtractorType = Extractor;
  using KeyTraitsType = KeyTraits;
  using IdentityTranslatorType = IdentityHashTranslator<KeyTraits>;
  using AddResult = HashTableAddResult<HashTable, ValueType>;
  static constexpr bool kCheckModifications =
      kEnableHashTableModificationChecksForAllocator<Allocator>;

  HashTable();

  ~HashTable()
    requires(Allocator::kIsGarbageCollected)
  = default;

  ~HashTable()
    requires(!Allocator::kIsGarbageCollected)
  {
    if (!table_) [[likely]] {
      return;
    }
    EnterAccessForbiddenScope();
    DeleteAllBucketsAndDeallocate(table_, table_size_);
    LeaveAccessForbiddenScope();
    table_ = nullptr;
  }

  HashTable(const HashTable&);
  HashTable(HashTable&&);
  void swap(HashTable&);
  HashTable& operator=(const HashTable&);
  HashTable& operator=(HashTable&&);

  // When the hash table is empty, just return the same iterator for end as
  // for begin.  This is more efficient because we don't have to skip all the
  // empty and deleted buckets, and iterating an empty table is a common case
  // that's worth optimizing.
  ALWAYS_INLINE iterator begin() {
    return empty() ? end() : MakeIterator(table_);
  }
  ALWAYS_INLINE iterator end() { return MakeKnownGoodIterator(TableEnd()); }
  ALWAYS_INLINE const_iterator begin() const {
    return empty() ? end() : MakeConstIterator(table_);
  }
  ALWAYS_INLINE const_iterator end() const {
    return MakeKnownGoodConstIterator(TableEnd());
  }

  wtf_size_t size() const {
    DCHECK(!AccessForbidden());
    return key_count_;
  }
  wtf_size_t Capacity() const {
    DCHECK(!AccessForbidden());
    return table_size_;
  }
  bool empty() const {
    DCHECK(!AccessForbidden());
    return !key_count_;
  }

  void ReserveCapacityForSize(wtf_size_t size);

  template <typename IncomingValueType>
  AddResult insert(IncomingValueType&& value) {
    return insert<IdentityTranslatorType>(
        Extractor::ExtractKey(value), std::forward<IncomingValueType>(value));
  }

  // A special version of insert() that finds the object by hashing and
  // comparing with some other type, to avoid the cost of type conversion if the
  // object is already in the table.
  // HashTranslator must have the following function members:
  //   static uint32_t GetHash(const T&);
  //   static bool Equal(const ValueType&, const T&);
  //   static void Store(T& location, KeyType&&, ValueType&&);
  template <typename HashTranslator, typename T, typename Extra>
  AddResult insert(T&& key, Extra&&);
  // Similar to the above, but passes additional `uint32_t hash_code`, which
  // is computed from `HashTranslator::GetHash(key)`, to HashTranslator method
  //   static Store(T&, KeyType&&, ValueType&&, uint32_t hash_code);
  // to avoid recomputation of the hash code when needed in the method.
  template <typename HashTranslator, typename T, typename Extra>
  AddResult InsertPassingHashCode(T&& key, Extra&&);

  iterator find(KeyPeekInType key) { return Find<IdentityTranslatorType>(key); }
  const_iterator find(KeyPeekInType key) const {
    return Find<IdentityTranslatorType>(key);
  }
  bool Contains(KeyPeekInType key) const {
    return Contains<IdentityTranslatorType>(key);
  }

  // A special version of find() that finds the object by hashing and
  // comparing with some other type, to avoid the cost of type conversion.
  // HashTranslator must have the following function members:
  //   static uint32_t GetHash(const T&);
  //   static bool Equal(const ValueType&, const T&);
  template <typename HashTranslator, typename T>
  iterator Find(const T&);
  template <typename HashTranslator, typename T>
  const_iterator Find(const T&) const;
  template <typename HashTranslator, typename T>
  bool Contains(const T&) const;

  void erase(KeyPeekInType);
  void erase(iterator);
  void erase(const_iterator);
  template <typename Pred>
  void erase_if(Pred pred);

  void clear();

  static bool IsEmptyBucket(const ValueType& value) {
    return IsHashTraitsEmptyValue<KeyTraits>(Extractor::ExtractKey(value));
  }
  static bool IsDeletedBucket(const ValueType& value) {
    return IsHashTraitsDeletedValue<KeyTraits>(Extractor::ExtractKey(value));
  }
  static bool IsEmptyOrDeletedBucket(const ValueType& value) {
    return IsHashTraitsEmptyOrDeletedValue<KeyTraits>(
        Extractor::ExtractKey(value));
  }

  ValueType* Lookup(KeyPeekInType key) {
    return Lookup<IdentityTranslatorType, KeyPeekInType>(key);
  }
  const ValueType* Lookup(KeyPeekInType key) const {
    return Lookup<IdentityTranslatorType, KeyPeekInType>(key);
  }
  template <typename HashTranslator, typename T>
  ValueType* Lookup(const T&);
  template <typename HashTranslator, typename T>
  const ValueType* Lookup(const T&) const;

  ValueType** GetBufferSlot() { return &table_; }

  void Trace(auto visitor) const
    requires Allocator::kIsGarbageCollected;

#if DCHECK_IS_ON()
  void EnterAccessForbiddenScope() {
    DCHECK(!access_forbidden_);
    access_forbidden_ = true;
  }
  void LeaveAccessForbiddenScope() { access_forbidden_ = false; }
  bool AccessForbidden() const { return access_forbidden_; }
#else
  ALWAYS_INLINE void EnterAccessForbiddenScope() {}
  ALWAYS_INLINE void LeaveAccessForbiddenScope() {}
  ALWAYS_INLINE bool AccessForbidden() const { return false; }
#endif
  ALWAYS_INLINE uint32_t Modifications() const {
    if constexpr (kCheckModifications) {
      return modification_state_.modifications;
    } else {
      return 0;
    }
  }
  ALWAYS_INLINE void RegisterModification() {
    if constexpr (kCheckModifications) {
      modification_state_.modifications++;
    }
  }
  // HashTable and collections that build on it do not support modifications
  // while there is an iterator in use. The exception is
  // non-weak LinkedHashSet, which has its own iterators that tolerate
  // modification of the underlying set.
  ALWAYS_INLINE void CheckModifications(uint32_t mods) const {
    if constexpr (kCheckModifications) {
      CHECK_EQ(mods, modification_state_.modifications)
          << "HashTable modified while being iterated.";
    }
  }

 protected:
  void TraceTable(auto visitor, const ValueType* table) const
    requires Allocator::kIsGarbageCollected;

 private:
  static ValueType* AllocateTable(wtf_size_t size);
  static void DeleteAllBucketsAndDeallocate(ValueType* table, wtf_size_t size);

  struct LookupResult {
    ValueType* entry;
    bool found;
    uint32_t hash;
  };
  template <typename HashTranslator, typename T>
  LookupResult LookupForWriting(const T&);

  void erase(const ValueType*);

  bool ShouldExpand() const {
    return (key_count_ + deleted_count_) * kMaxLoad >= table_size_;
  }
  bool MustRehashInPlace() const {
    return key_count_ * kMinLoad < table_size_ * 2;
  }
  bool ShouldShrink() const {
    // isAllocationAllowed check should be at the last because it's
    // expensive.
    return key_count_ * kMinLoad < table_size_ &&
           table_size_ > KeyTraits::kMinimumTableSize &&
           Allocator::IsAllocationAllowed();
  }
  ValueType* Expand(ValueType* entry = nullptr);
  void Shrink() { Rehash(table_size_ / 2, nullptr); }

  ValueType* ExpandBuffer(wtf_size_t new_table_size, ValueType* entry, bool&);
  ValueType* RehashTo(ValueType* new_table,
                      wtf_size_t new_table_size,
                      ValueType* entry);
  ValueType* Rehash(wtf_size_t new_table_size, ValueType* entry);
  ValueType* Reinsert(ValueType&&);

  static void ReinitializeBucket(ValueType& bucket);
  static void DeleteBucket(ValueType& bucket) {
    bucket.~ValueType();
    ConstructHashTraitsDeletedValue<KeyTraits>(Extractor::ExtractKey(bucket));
    // For GC collections the memory for the backing is zeroed when it is
    // allocated, and the constructors may take advantage of that,
    // especially if a GC occurs during insertion of an entry into the
    // table. This slot is being marked deleted, but If the slot is reused
    // at a later point, the same assumptions around memory zeroing must
    // hold as they did at the initial allocation.  Therefore we zero the
    // value part of the slot here for GC collections.
    if (Allocator::kIsGarbageCollected) {
      Extractor::ClearValue(bucket);
    }
  }

  ALWAYS_INLINE ValueType* TableEnd() const {
    // SAFETY: Points to one past the end of the allocated `table_` of capacity
    // `table_size_`. Used as a sentinel.
    return UNSAFE_BUFFERS(table_ + table_size_);
  }

  ALWAYS_INLINE iterator MakeIterator(ValueType* pos) {
    return iterator(pos, table_, TableEnd(), this);
  }
  ALWAYS_INLINE const_iterator MakeConstIterator(const ValueType* pos) const {
    return const_iterator(pos, table_, TableEnd(), this);
  }
  ALWAYS_INLINE iterator MakeKnownGoodIterator(ValueType* pos) {
    return iterator(pos, table_, TableEnd(), this, kHashItemKnownGood);
  }
  ALWAYS_INLINE const_iterator
  MakeKnownGoodConstIterator(const ValueType* pos) const {
    return const_iterator(pos, table_, TableEnd(), this, kHashItemKnownGood);
  }

  static constexpr wtf_size_t kMaxLoad = 2;
  static constexpr wtf_size_t kMinLoad = 6;

  wtf_size_t TableSizeMask() const {
    wtf_size_t mask = table_size_ - 1;
    DCHECK_EQ((mask & table_size_), 0u);
    return mask;
  }

  // Constructor for hash tables with raw storage.
  struct RawStorageTag {};
  HashTable(RawStorageTag, ValueType* table, wtf_size_t size)
      : table_(table), table_size_(size) {}

  ValueType* table_ = nullptr;
  wtf_size_t table_size_ = 0;
  wtf_size_t key_count_ = 0;
#if DCHECK_IS_ON()
  wtf_size_t deleted_count_ : 30 = 0;
  wtf_size_t access_forbidden_ : 1 = 0;
#else
  wtf_size_t deleted_count_ : 31 = 0;
#endif
  struct ModificationState {
    uint32_t modifications = 0;
  };
  struct EmptyModificationState {};
  NO_UNIQUE_ADDRESS
  std::conditional_t<kCheckModifications,
                     ModificationState,
                     EmptyModificationState>
      modification_state_;

#if DUMP_HASHTABLE_STATS_PER_TABLE
 public:
  mutable
      typename std::conditional<Allocator::kIsGarbageCollected,
                                HashTableStats*,
                                std::unique_ptr<HashTableStats>>::type stats_ =
          nullptr;
  void DumpStats() {
    if (stats_) {
      stats_->DumpStats();
    }
  }
#endif

  template <WeakHandlingFlag x,
            typename T,
            typename U,
            typename V,
            typename W,
            typename X,
            typename Y>
  friend struct WeakProcessingHashTableHelper;

  struct TypeConstraints {
    constexpr TypeConstraints() {
      static_assert(!IsStackAllocatedTypeV<Key>);
      static_assert(!IsStackAllocatedTypeV<Value>);
      static_assert(
          Allocator::kIsGarbageCollected ||
              (!IsPointerToGarbageCollectedType<Key> &&
               !IsPointerToGarbageCollectedType<Value>),
          "Cannot put raw pointers to garbage-collected classes into an "
          "off-heap collection.");
    }
  };
  NO_UNIQUE_ADDRESS TypeConstraints type_constraints_;
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
inline HashTable<Key,
                 Value,
                 Extractor,

                 Traits,
                 KeyTraits,
                 Allocator>::HashTable() = default;

inline wtf_size_t CalculateCapacity(wtf_size_t size) {
  for (wtf_size_t mask = size; mask; mask >>= 1) {
    size |= mask;         // 00110101010 -> 00111111111
  }
  return (size + 1) * 2;  // 00111111111 -> 10000000000
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    ReserveCapacityForSize(wtf_size_t new_size) {
  wtf_size_t new_capacity = CalculateCapacity(new_size);
  if (new_capacity < KeyTraits::kMinimumTableSize)
    new_capacity = KeyTraits::kMinimumTableSize;

  if (new_capacity > Capacity()) {
    CHECK(!static_cast<int>(
        new_capacity >>
        31));  // HashTable capacity should not overflow 32bit int.
    Rehash(new_capacity, nullptr);
  }
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
inline Value*
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Lookup(
    const T& key) {
  // Call the const version of Lookup<HashTranslator, T>().
  return const_cast<Value*>(
      const_cast<const HashTable*>(this)->Lookup<HashTranslator>(key));
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
inline const Value*
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Lookup(
    const T& key) const {
  DCHECK(!AccessForbidden());
  DCHECK((HashTableKeyChecker<
          HashTranslator, KeyTraits,
          KeyTraits::kSafeToCompareToEmptyOrDeleted>::CheckKey(key)));
  const ValueType* table = table_;
  if (!table)
    return nullptr;

  size_t size_mask = TableSizeMask();
  uint32_t h = HashTranslator::GetHash(key);
  size_t i = h & size_mask;
  size_t probe_count = 0;

  UPDATE_ACCESS_COUNTS();

  while (true) {
    // SAFETY: `i` is bounded by `size_mask` (< `table_size_`).
    const ValueType* entry = UNSAFE_BUFFERS(table + i);

    if (KeyTraits::kSafeToCompareToEmptyOrDeleted) {
      if (HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return entry;
      }

      if (IsEmptyBucket(*entry))
        return nullptr;
    } else {
      if (IsEmptyBucket(*entry))
        return nullptr;

      if (!IsDeletedBucket(*entry) &&
          HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return entry;
      }
    }
    ++probe_count;
    UPDATE_PROBE_COUNTS();
    i = (i + probe_count) & size_mask;
  }
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
inline typename HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    LookupResult
    HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
        LookupForWriting(const T& key) {
  DCHECK(!AccessForbidden());
  DCHECK(table_);
  RegisterModification();

  ValueType* table = table_;
  size_t size_mask = TableSizeMask();
  uint32_t h = HashTranslator::GetHash(key);
  size_t i = h & size_mask;
  size_t probe_count = 0;

  UPDATE_ACCESS_COUNTS();

  bool can_reuse_deleted_entry =
      Allocator::template CanReuseHashTableDeletedBucket<Traits>();

  ValueType* deleted_entry = nullptr;

  while (true) {
    // SAFETY: `i` is bounded by `size_mask` (< `table_size_`).
    ValueType* entry = UNSAFE_BUFFERS(table + i);

    if (IsEmptyBucket(*entry))
      return LookupResult{deleted_entry ? deleted_entry : entry, false, h};

    if (KeyTraits::kSafeToCompareToEmptyOrDeleted) {
      if (HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return LookupResult{entry, true, h};
      }

      if (can_reuse_deleted_entry && IsDeletedBucket(*entry)) {
        deleted_entry = entry;
      }
    } else {
      if (IsDeletedBucket(*entry)) {
        if (can_reuse_deleted_entry) {
          deleted_entry = entry;
        }
      } else if (HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return LookupResult{entry, true, h};
      }
    }
    ++probe_count;
    UPDATE_PROBE_COUNTS();
    i = (i + probe_count) & size_mask;
  }
}

template <typename Traits,
          typename Allocator,
          typename Value,
          bool = Traits::kEmptyValueIsZero>
struct HashTableBucketInitializer {
  STATIC_ONLY(HashTableBucketInitializer);
  static_assert(!Traits::kEmptyValueIsZero);

  static void Reinitialize(Value& bucket) {
    ConstructTraits<Value, Traits, Allocator>::ConstructAndNotifyElement(
        &bucket, Traits::EmptyValue());
    DCHECK(IsHashTraitsEmptyValue<Traits>(bucket));
  }

  template <typename HashTable>
  static Value* AllocateTable(wtf_size_t size, size_t alloc_size) {
    Value* result =
        Allocator::template AllocateHashTableBacking<Value, HashTable>(
            alloc_size);
    // SAFETY: `result` has been allocated with capacity `size`.
    UNSAFE_BUFFERS(InitializeTable(result, size));
    return result;
  }

  // PRECONDITIONS: `table` must point to an allocated buffer of at least `size`
  // elements. Passing a `base::span` would be preferable, but would increase
  // binary size due to extra template instantiations.
  UNSAFE_BUFFER_USAGE static void InitializeTable(Value* table,
                                                  wtf_size_t size) {
    for (wtf_size_t i = 0; i < size; i++) {
      Reinitialize(table[i]);
    }
  }
};

// Specialization when the hash traits for a type have kEmptyValueIsZero = true
// which indicate that all zero bytes represent an empty object.
template <typename Traits, typename Allocator, typename Value>
struct HashTableBucketInitializer<Traits, Allocator, Value, true> {
  STATIC_ONLY(HashTableBucketInitializer);
  static void Reinitialize(Value& bucket) {
    // The memset to 0 looks like a slow operation but is optimized by the
    // compilers.
    if (!Allocator::kIsGarbageCollected) {
      // NOLINTNEXTLINE(bugprone-undefined-memory-manipulation)
      // SAFETY: Zeroes the single object `bucket` of size `sizeof(bucket)`.
      UNSAFE_BUFFERS(memset(&bucket, 0, sizeof(bucket)));
    } else {
      // SAFETY: Zeroes the single object `bucket` of size `sizeof(bucket)`.
      UNSAFE_BUFFERS((AtomicMemzero<sizeof(bucket), alignof(Value)>(&bucket)));
    }
    // SAFETY: Single element pointer `&bucket` is valid for size 1.
    UNSAFE_BUFFERS(CheckEmptyValues(&bucket, 1));
  }

  template <typename HashTable>
  static Value* AllocateTable(wtf_size_t size, size_t alloc_size) {
    Value* result =
        Allocator::template AllocateZeroedHashTableBacking<Value, HashTable>(
            alloc_size);
    // SAFETY: `result` has been allocated with capacity `size`.
    UNSAFE_BUFFERS(CheckEmptyValues(result, size));
    return result;
  }

  // PRECONDITIONS: `table` must point to an allocated buffer of at least `size`
  // elements. Passing a `base::span` would be preferable, but would increase
  // binary size due to extra template instantiations.
  UNSAFE_BUFFER_USAGE static void InitializeTable(Value* table,
                                                  wtf_size_t size) {
    AtomicMemzero(table, size * sizeof(Value));
    CheckEmptyValues(table, size);
  }

 private:
  // PRECONDITIONS: `values` must point to an allocated buffer of at least
  // `size` elements. Passing a `base::span` would be preferable, but would
  // increase binary size due to extra template instantiations.
  UNSAFE_BUFFER_USAGE static void CheckEmptyValues(Value* values,
                                                   wtf_size_t size) {
#if EXPENSIVE_DCHECKS_ARE_ON()
    for (wtf_size_t i = 0; i < size; i++) {
      DCHECK(IsHashTraitsEmptyValue<Traits>(values[i]));
    }
#endif
  }
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
inline void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    ReinitializeBucket(ValueType& bucket) {
  // Reinitialize is used when recycling a deleted bucket.
  DCHECK(IsDeletedBucket(bucket));
  DCHECK(Allocator::template CanReuseHashTableDeletedBucket<Traits>());
  HashTableBucketInitializer<Traits, Allocator, Value>::Reinitialize(bucket);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T, typename Extra>
typename HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    AddResult
    HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::insert(
        T&& key,
        Extra&& extra) {
  DCHECK(!AccessForbidden());
  DCHECK(Allocator::IsAllocationAllowed());
  if (!table_)
    Expand();

  DCHECK(table_);

  ValueType* table = table_;
  size_t size_mask = TableSizeMask();
  uint32_t h = HashTranslator::GetHash(key);
  size_t i = h & size_mask;
  size_t probe_count = 0;

  UPDATE_ACCESS_COUNTS();

  bool can_reuse_deleted_entry =
      Allocator::template CanReuseHashTableDeletedBucket<Traits>();

  ValueType* deleted_entry = nullptr;
  ValueType* entry;
  while (true) {
    // SAFETY: `i` is bounded by `size_mask` (< `table_size_`).
    entry = UNSAFE_BUFFERS(table + i);

    if (IsEmptyBucket(*entry))
      break;

    if (KeyTraits::kSafeToCompareToEmptyOrDeleted) {
      if (HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return AddResult(this, entry, false);
      }

      if (can_reuse_deleted_entry && IsDeletedBucket(*entry)) {
        deleted_entry = entry;
      }
    } else {
      if (IsDeletedBucket(*entry)) {
        if (can_reuse_deleted_entry) {
          deleted_entry = entry;
        }
      } else if (HashTranslator::Equal(Extractor::ExtractKey(*entry), key)) {
        return AddResult(this, entry, false);
      }
    }
    ++probe_count;
    UPDATE_PROBE_COUNTS();
    i = (i + probe_count) & size_mask;
  }

  RegisterModification();

  if (deleted_entry) {
    DCHECK(can_reuse_deleted_entry);
    // Overwrite any data left over from last use, using placement new or
    // memset.
    ReinitializeBucket(*deleted_entry);
    entry = deleted_entry;
    --deleted_count_;
  }

  HashTranslator::Store(*entry, std::forward<T>(key),
                        std::forward<Extra>(extra));
  DCHECK(!IsEmptyOrDeletedBucket(*entry));
  // Translate constructs an element so we need to notify using the trait. Avoid
  // doing that in the translator so that they can be easily customized.
  ConstructTraits<ValueType, Traits, Allocator>::NotifyNewElement(entry);

  ++key_count_;

  if (ShouldExpand()) {
    entry = Expand(entry);
  } else if (IsWeakV<ValueType> && ShouldShrink()) {
    // When weak hash tables are processed by the garbage collector,
    // elements with no other strong references to them will have their
    // table entries cleared. But no shrinking of the backing store is
    // allowed at that time, as allocations are prohibited during that
    // GC phase.
    //
    // With that weak processing taking care of removals, explicit
    // erase()s of elements is rarely done. Which implies that the
    // weak hash table will never be checked if it can be shrunk.
    //
    // To prevent weak hash tables with very low load factors from
    // developing, we perform it when adding elements instead.
    entry = Rehash(table_size_ / 2, entry);
  }

  return AddResult(this, entry, true);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T, typename Extra>
typename HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    AddResult
    HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
        InsertPassingHashCode(T&& key, Extra&& extra) {
  DCHECK(!AccessForbidden());
  DCHECK(Allocator::IsAllocationAllowed());
  if (!table_)
    Expand();

  LookupResult lookup_result = LookupForWriting<HashTranslator>(key);
  ValueType* entry = lookup_result.entry;
  if (lookup_result.found) {
    return AddResult(this, entry, false);
  }

  RegisterModification();

  if (IsDeletedBucket(*entry)) {
    ReinitializeBucket(*entry);
    --deleted_count_;
  }

  HashTranslator::Store(*entry, std::forward<T>(key),
                        std::forward<Extra>(extra), lookup_result.hash);
  DCHECK(!IsEmptyOrDeletedBucket(*entry));
  // Translate constructs an element so we need to notify using the trait. Avoid
  // doing that in the translator so that they can be easily customized.
  ConstructTraits<ValueType, Traits, Allocator>::NotifyNewElement(entry);

  ++key_count_;
  if (ShouldExpand())
    entry = Expand(entry);

  return AddResult(this, entry, true);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value* HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Reinsert(
    ValueType&& entry) {
  DCHECK(table_);
  DCHECK(!AccessForbidden());
  RegisterModification();
#if DUMP_HASHTABLE_STATS
  HashTableStats::Instance().num_reinserts.fetch_add(1,
                                                     std::memory_order_relaxed);
#endif
#if DUMP_HASHTABLE_STATS_PER_TABLE
  stats_->num_reinserts.fetch_add(1, std::memory_order_relaxed);
#endif

  ValueType* table = table_;
  size_t size_mask = TableSizeMask();
  const auto& key = Extractor::ExtractKey(entry);
  uint32_t h = KeyTraits::GetHash(key);
  size_t i = h & size_mask;
  size_t probe_count = 0;

  UPDATE_ACCESS_COUNTS();

  // SAFETY: `i` is bounded by `size_mask` (< `table_size_`).
  ValueType* new_entry = UNSAFE_BUFFERS(table + i);
  while (!IsEmptyBucket(*new_entry)) {
    DCHECK(!IsDeletedBucket(*new_entry));
    DCHECK(!KeyTraits::Equal(Extractor::ExtractKey(*new_entry), key));

    ++probe_count;
    UPDATE_PROBE_COUNTS();
    i = (i + probe_count) & size_mask;
    // SAFETY: `i` is bounded by `size_mask` (< `table_size_`).
    new_entry = UNSAFE_BUFFERS(table + i);
  }

  Mover<ValueType, Allocator, Traits,
        Traits::template NeedsToForbidGCOnMove<>::value>::Move(std::move(entry),
                                                               *new_entry);

  return new_entry;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
inline typename HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    iterator
    HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Find(
        const T& key) {
  ValueType* entry = Lookup<HashTranslator>(key);
  if (!entry)
    return end();

  return MakeKnownGoodIterator(entry);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
inline typename HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    const_iterator
    HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Find(
        const T& key) const {
  const ValueType* entry = Lookup<HashTranslator>(key);
  if (!entry)
    return end();

  return MakeKnownGoodConstIterator(entry);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename HashTranslator, typename T>
bool HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Contains(
    const T& key) const {
  return Lookup<HashTranslator>(key);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::erase(
    const ValueType* pos) {
  RegisterModification();
#if DUMP_HASHTABLE_STATS
  HashTableStats::Instance().num_removes.fetch_add(1,
                                                   std::memory_order_relaxed);
#endif
#if DUMP_HASHTABLE_STATS_PER_TABLE
  stats_->num_removes.fetch_add(1, std::memory_order_relaxed);
#endif

  EnterAccessForbiddenScope();
  DeleteBucket(const_cast<ValueType&>(*pos));
  LeaveAccessForbiddenScope();
  ++deleted_count_;
  --key_count_;

  if (ShouldShrink())
    Shrink();
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
template <typename Pred>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::erase_if(
    Pred pred) {
  RegisterModification();
  EnterAccessForbiddenScope();

  for (wtf_size_t i = 0; i < table_size_; ++i) {
    // SAFETY: `i` is bounded by `table_size_`, the allocated capacity of
    // `table_`.
    ValueType& bucket = UNSAFE_BUFFERS(table_[i]);
    if (!IsEmptyOrDeletedBucket(bucket) && pred(bucket)) {
      DeleteBucket(bucket);
#if DUMP_HASHTABLE_STATS
      HashTableStats::Instance().num_removes.fetch_add(
          1, std::memory_order_relaxed);
#endif
#if DUMP_HASHTABLE_STATS_PER_TABLE
      stats_->num_removes.fetch_add(1, std::memory_order_relaxed);
#endif
      ++deleted_count_;
      --key_count_;
    }
  }

  LeaveAccessForbiddenScope();

  if (ShouldShrink()) {
    Shrink();
  }
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
inline void
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::erase(
    iterator it) {
  if (it == end())
    return;
  erase(it.iterator_.position_);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
inline void
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::erase(
    const_iterator it) {
  if (it == end())
    return;
  erase(it.position_);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
inline void
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::erase(
    KeyPeekInType key) {
  erase(find(key));
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value*
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::AllocateTable(
    wtf_size_t size) {
  // Assert that we will not use memset on things with a vtable entry.  The
  // compiler will also check this on some platforms. We would like to check
  // this on the whole value (key-value pair), but std::is_polymorphic will
  // return false for a pair of two types, even if one of the components is
  // polymorphic.
  static_assert(
      !Traits::kEmptyValueIsZero || !std::is_polymorphic<KeyType>::value,
      "empty value cannot be zero for things with a vtable");
  static_assert(
      Allocator::kIsGarbageCollected ||
          ((!IsDisallowNew<KeyType> || !IsTraceable<KeyType>::value) &&
           (!IsDisallowNew<ValueType> || !IsTraceable<ValueType>::value)),
      "Cannot put DISALLOW_NEW objects that "
      "have trace methods into an off-heap HashTable");

  size_t alloc_size = base::CheckMul(size, sizeof(ValueType)).ValueOrDie();
  return HashTableBucketInitializer<
      Traits, Allocator, Value>::template AllocateTable<HashTable>(size,
                                                                   alloc_size);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::
    DeleteAllBucketsAndDeallocate(ValueType* table, wtf_size_t size) {
  // We delete a bucket in the following cases:
  // - It is not trivially destructible.
  // - The table is weak (thus garbage collected) and we are currently marking.
  // This is to handle the case where a backing store is removed from the
  // HashTable after HashTable has been enqueued for processing. If we remove
  // the backing in that case it stays unprocessed which upsets the marking
  // verifier that checks that all backings are in consistent state.
  const bool needs_bucket_deletion =
      !std::is_trivially_destructible<ValueType>::value ||
      (IsWeakV<ValueType> && Allocator::IsIncrementalMarking());
  if (needs_bucket_deletion) {
    for (wtf_size_t i = 0; i < size; ++i) {
      // This code is called when the hash table is cleared or resized. We
      // have allocated a new backing store and we need to run the
      // destructors on the old backing store, as it is being freed. If we
      // are GCing we need to both call the destructor and mark the bucket
      // as deleted, otherwise the destructor gets called again when the
      // GC finds the backing store. With the default allocator it's
      // enough to call the destructor, since we will free the memory
      // explicitly and we won't see the memory with the bucket again.
      // SAFETY: `i` is bounded by `size`, the allocated capacity of `table`.
      ValueType& bucket = UNSAFE_BUFFERS(table[i]);
      if (Allocator::kIsGarbageCollected) {
        if (!IsEmptyOrDeletedBucket(bucket)) {
          DeleteBucket(bucket);
        }
      } else {
        if (!IsDeletedBucket(bucket)) {
          bucket.~ValueType();
        }
      }
    }
  }
  Allocator::template FreeHashTableBacking<ValueType, HashTable>(table);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value* HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Expand(
    Value* entry) {
  wtf_size_t new_size;
  if (!table_size_) {
    new_size = KeyTraits::kMinimumTableSize;
  } else if (MustRehashInPlace()) {
    new_size = table_size_;
  } else {
    new_size = table_size_ * 2;
    CHECK_GT(new_size, table_size_);
  }

  return Rehash(new_size, entry);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value*
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::ExpandBuffer(
    wtf_size_t new_table_size,
    Value* entry,
    bool& success) {
  success = false;
  DCHECK_LT(table_size_, new_table_size);
  CHECK(Allocator::IsAllocationAllowed());
  if (!table_ ||
      !Allocator::template ExpandHashTableBacking<ValueType, HashTable>(
          table_, new_table_size * sizeof(ValueType)))
    return nullptr;

  success = true;

  Value* new_entry = nullptr;
  wtf_size_t old_table_size = table_size_;
  ValueType* original_table = table_;

  ValueType* temporary_table = AllocateTable(old_table_size);
  for (wtf_size_t i = 0; i < old_table_size; i++) {
    // SAFETY: `i` is bounded by `old_table_size`, the allocated capacity of
    // both `table_` and `temporary_table`.
    ValueType& old_bucket = UNSAFE_BUFFERS(table_[i]);
    ValueType& temp_bucket = UNSAFE_BUFFERS(temporary_table[i]);
    if (&old_bucket == entry) {
      new_entry = &temp_bucket;
    }
    if (IsEmptyOrDeletedBucket(old_bucket)) {
      DCHECK_NE(&old_bucket, entry);
      // All entries are initially empty. See AllocateTable().
      DCHECK(IsEmptyBucket(temp_bucket));
    } else {
      Mover<ValueType, Allocator, Traits,
            Traits::template NeedsToForbidGCOnMove<>::value>::
          Move(std::move(old_bucket), temp_bucket);
      old_bucket.~ValueType();
    }
  }
  AsAtomicPtr(&table_)->store(temporary_table, Allocator::kIsGarbageCollected
                                                   ? std::memory_order_release
                                                   : std::memory_order_relaxed);
  Allocator::BackingWriteBarrier(&table_);

  // SAFETY: `original_table` has capacity `new_table_size` after in-place
  // reallocation.
  UNSAFE_BUFFERS(
      (HashTableBucketInitializer<Traits, Allocator, Value>::InitializeTable(
          original_table, new_table_size)));
  new_entry = RehashTo(original_table, new_table_size, new_entry);

  return new_entry;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value* HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::RehashTo(
    ValueType* new_table,
    wtf_size_t new_table_size,
    Value* entry) {
#if DUMP_HASHTABLE_STATS
  if (table_size_ != 0) {
    HashTableStats::Instance().num_rehashes.fetch_add(
        1, std::memory_order_relaxed);
  }
#endif

#if DUMP_HASHTABLE_STATS_PER_TABLE
  if (table_size_ != 0)
    stats_->num_rehashes.fetch_add(1, std::memory_order_relaxed);
#endif

  HashTable new_hash_table(RawStorageTag{}, new_table, new_table_size);

#if DUMP_HASHTABLE_STATS_PER_TABLE
  HashTableStatsPtr<Allocator>::swap(stats_, new_hash_table.stats_);
#endif

  Value* new_entry = nullptr;
  for (wtf_size_t i = 0; i != table_size_; ++i) {
    // SAFETY: `i` is bounded by `table_size_`, the allocated capacity of
    // `table_`.
    ValueType& bucket = UNSAFE_BUFFERS(table_[i]);
    if (IsEmptyOrDeletedBucket(bucket)) {
      DCHECK_NE(&bucket, entry);
      continue;
    }
    Value* reinserted_entry = new_hash_table.Reinsert(std::move(bucket));
    if (&bucket == entry) {
      DCHECK(!new_entry);
      new_entry = reinserted_entry;
    }
  }

  Allocator::TraceBackingStoreStrongly(new_hash_table.table_);

  ValueType* old_table = table_;
  wtf_size_t old_table_size = table_size_;

  // This swaps the newly allocated buffer with the current one. The store to
  // the current table has to be atomic to prevent races with concurrent marker.
  table_size_ = new_table_size;
  AsAtomicPtr(&table_)->store(new_hash_table.table_,
                              Allocator::kIsGarbageCollected
                                  ? std::memory_order_release
                                  : std::memory_order_relaxed);
  Allocator::BackingWriteBarrier(&table_);

  new_hash_table.table_ = old_table;
  new_hash_table.table_size_ = old_table_size;

  // Explicitly clear since garbage collected HashTables don't do this on
  // destruction.
  new_hash_table.clear();

  deleted_count_ = 0;

#if DUMP_HASHTABLE_STATS_PER_TABLE
  HashTableStatsPtr<Allocator>::swap(stats_, new_hash_table.stats_);
  if (!stats_) {
    stats_ = HashTableStatsPtr<Allocator>::Create();
  }
#endif

  return new_entry;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
Value* HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Rehash(
    wtf_size_t new_table_size,
    Value* entry) {
  wtf_size_t old_table_size = table_size_;

#if DUMP_HASHTABLE_STATS
  if (old_table_size != 0) {
    HashTableStats::Instance().num_rehashes.fetch_add(
        1, std::memory_order_relaxed);
  }
#endif

#if DUMP_HASHTABLE_STATS_PER_TABLE
  if (old_table_size != 0)
    stats_->num_rehashes.fetch_add(1, std::memory_order_relaxed);
#endif

  // The Allocator::kIsGarbageCollected check is not needed.  The check is just
  // a static hint for a compiler to indicate that Base::expandBuffer returns
  // false if Allocator is a PartitionAllocator.
  if (Allocator::kIsGarbageCollected && new_table_size > old_table_size) {
    bool success;
    Value* new_entry = ExpandBuffer(new_table_size, entry, success);
    if (success)
      return new_entry;
  }

  ValueType* new_table = AllocateTable(new_table_size);
  Value* new_entry = RehashTo(new_table, new_table_size, entry);

  return new_entry;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::clear() {
  RegisterModification();
  if (!table_)
    return;

  EnterAccessForbiddenScope();
  DeleteAllBucketsAndDeallocate(table_, table_size_);
  LeaveAccessForbiddenScope();
  AsAtomicPtr(&table_)->store(nullptr, std::memory_order_relaxed);
  table_size_ = 0;
  key_count_ = 0;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::HashTable(
    const HashTable& other)
#if DUMP_HASHTABLE_STATS_PER_TABLE
    : stats_(HashTableStatsPtr<Allocator>::Copy(other.stats_))
#endif
{
  DCHECK(!other.AccessForbidden());
  const wtf_size_t new_table_size = other.table_size_;
  if (new_table_size == 0) {
    return;
  }
  ValueType* new_table = AllocateTable(new_table_size);
  wtf_size_t copied_key_count = 0;
  wtf_size_t copied_deleted_count = 0;

  for (wtf_size_t i = 0; i < new_table_size; i++) {
    // SAFETY: `i` is bounded by `new_table_size`, the allocated capacity of
    // both `new_table` and `other.table_`.
    ValueType& bucket = UNSAFE_BUFFERS(new_table[i]);
    const ValueType& other_bucket = UNSAFE_BUFFERS(other.table_[i]);
    if (other.IsEmptyBucket(other_bucket)) {
      // Do nothing. All entries are initially empty by AllocateTable().
    } else if (other.IsDeletedBucket(other_bucket)) {
      ConstructHashTraitsDeletedValue<KeyTraits>(Extractor::ExtractKey(bucket));
      ++copied_deleted_count;
    } else {
      new (&bucket) ValueType(other_bucket);
      ++copied_key_count;
    }
  }

  table_size_ = new_table_size;
  key_count_ = copied_key_count;
  deleted_count_ = copied_deleted_count;
  AsAtomicPtr(&table_)->store(new_table, Allocator::kIsGarbageCollected
                                             ? std::memory_order_release
                                             : std::memory_order_relaxed);
  Allocator::BackingWriteBarrier(&table_);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::HashTable(
    HashTable&& other)
#if DUMP_HASHTABLE_STATS_PER_TABLE
    : stats_(HashTableStatsPtr<Allocator>::Copy(other.stats_))
#endif
{
  swap(other);
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::swap(
    HashTable& other) {
  DCHECK(!AccessForbidden());
  // Following 3 lines swap table_ and other.table_ using atomic stores. These
  // are needed for Oilpan concurrent marking which might trace the hash table
  // while it is being swapped (i.e. the atomic stores are to avoid a data
  // race). Atomic reads are not needed here because this method is only called
  // on the mutator thread, which is also the only one that writes to them, so
  // there is *no* risk of data races when reading.
  AtomicWriteSwap(table_, other.table_,
                  Allocator::kIsGarbageCollected ? std::memory_order_release
                                                 : std::memory_order_relaxed);
  Allocator::BackingWriteBarrier(&table_);
  Allocator::BackingWriteBarrier(&other.table_);
  if (IsWeakV<ValueType>) {
    // Weak processing is omitted when no backing store is present. In case such
    // an empty table is later on used it needs to be strongified.
    if (table_)
      Allocator::TraceBackingStoreStrongly(table_);
    if (other.table_)
      Allocator::TraceBackingStoreStrongly(other.table_);
  }
  std::swap(table_size_, other.table_size_);
  std::swap(key_count_, other.key_count_);
  // std::swap does not work for bit fields.
  wtf_size_t deleted = deleted_count_;
  deleted_count_ = other.deleted_count_;
  other.deleted_count_ = deleted;

  if constexpr (kCheckModifications) {
    RegisterModification();
    other.RegisterModification();
  }

#if DUMP_HASHTABLE_STATS_PER_TABLE
  HashTableStatsPtr<Allocator>::swap(stats_, other.stats_);
#endif
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>&
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::operator=(
    const HashTable& other) {
  HashTable tmp(other);
  swap(tmp);
  return *this;
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>&
HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::operator=(
    HashTable&& other) {
  swap(other);
  return *this;
}

template <WeakHandlingFlag weakHandlingFlag,
          typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
struct WeakProcessingHashTableHelper {
  STATIC_ONLY(WeakProcessingHashTableHelper);
  static void Process(const typename Allocator::LivenessBroker&, const void*) {}
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
struct WeakProcessingHashTableHelper<WeakHandlingFlag::kWeakHandling,
                                     Key,
                                     Value,
                                     Extractor,
                                     Traits,
                                     KeyTraits,
                                     Allocator> {
  STATIC_ONLY(WeakProcessingHashTableHelper);

  using HashTableType =
      HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>;
  using ValueType = typename HashTableType::ValueType;

  // Used for purely weak and for weak-and-strong tables (ephemerons).
  static void Process(const typename Allocator::LivenessBroker& info,
                      const void* parameter) {
    HashTableType* table =
        reinterpret_cast<HashTableType*>(const_cast<void*>(parameter));
    // During incremental marking, the table may be freed after the callback has
    // been registered.
    if (!table->table_)
      return;

    // Weak processing: If the backing was accessible through an iterator and
    // thus marked strongly this loop will find all buckets as non-empty.
    for (ValueType* element =
             UNSAFE_TODO(table->table_ + table->table_size_ - 1);
         element >= table->table_; UNSAFE_TODO(element--)) {
      if (!HashTableType::IsEmptyOrDeletedBucket(*element)) {
        if (!TraceInCollectionTrait<WeakHandlingFlag::kWeakHandling, ValueType,
                                    Traits>::IsAlive(info, *element)) {
          table->RegisterModification();
          HashTableType::DeleteBucket(*element);  // Also calls the destructor.
          table->deleted_count_++;
          table->key_count_--;
          // We don't rehash the backing until the next add or delete,
          // because that would cause allocation during GC.
        }
      }
    }
  }
};

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::Trace(
    auto visitor) const
  requires Allocator::kIsGarbageCollected
{
  static_assert(IsWeakV<ValueType> || IsTraceableV<ValueType>,
                "Value should not be traced");
  TraceTable(visitor, AsAtomicPtr(&table_)->load(std::memory_order_acquire));
}

template <typename Key,
          typename Value,
          typename Extractor,
          typename Traits,
          typename KeyTraits,
          typename Allocator>
void HashTable<Key, Value, Extractor, Traits, KeyTraits, Allocator>::TraceTable(
    auto visitor,
    const ValueType* table) const
  requires Allocator::kIsGarbageCollected
{
  if (!IsWeakV<ValueType>) {
    // Strong HashTable.
    Allocator::template TraceHashTableBackingStrongly<ValueType, HashTable>(
        visitor, table, &table_);
  } else {
    // Weak HashTable. The HashTable may be held alive strongly from somewhere
    // else, e.g., an iterator.

    // Trace the table weakly. For marking this will result in delaying the
    // processing until the end of the atomic pause. It is safe to trace
    // weakly multiple times.
    Allocator::template TraceHashTableBackingWeakly<ValueType, HashTable>(
        visitor, table, &table_,
        WeakProcessingHashTableHelper<kWeakHandlingTrait<ValueType>, Key, Value,
                                      Extractor, Traits, KeyTraits,
                                      Allocator>::Process,
        this);
  }
}

// iterator adapters

template <typename HashTableType, typename Traits>
struct HashTableConstIteratorAdapter {
  static_assert(!IsTraceable<typename Traits::TraitType>::value);

  using iterator_category = std::bidirectional_iterator_tag;
  using value_type = HashTableType::ValueType;
  using difference_type = ptrdiff_t;
  using pointer = value_type*;
  using reference = value_type&;

  HashTableConstIteratorAdapter() = default;
  // NOLINTNEXTLINE(google-explicit-constructor)
  ALWAYS_INLINE HashTableConstIteratorAdapter(
      const typename HashTableType::const_iterator& impl)
      : impl_(impl) {}
  using GetType = typename Traits::IteratorConstGetType;
  using SourceGetType =
      typename HashTableType::ValueTraits::IteratorConstGetType;

  ALWAYS_INLINE GetType Get() const {
    return const_cast<GetType>(SourceGetType(impl_.Get()));
  }
  ALWAYS_INLINE typename Traits::IteratorConstReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE HashTableConstIteratorAdapter& operator++() {
    ++impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter operator++(int) {
    HashTableConstIteratorAdapter copy = *this;
    ++*this;
    return copy;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter& operator--() {
    --impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter operator--(int) {
    HashTableConstIteratorAdapter copy = *this;
    --*this;
    return copy;
  }
  typename HashTableType::const_iterator impl_;
};

template <typename HashTableType, typename Traits>
  requires(IsTraceable<typename Traits::TraitType>::value)
struct HashTableConstIteratorAdapter<HashTableType, Traits> {
  STACK_ALLOCATED();

 public:
  using iterator_category = std::bidirectional_iterator_tag;
  using value_type = HashTableType::ValueType;
  using difference_type = ptrdiff_t;
  using pointer = value_type*;
  using reference = value_type&;

  HashTableConstIteratorAdapter() = default;
  // NOLINTNEXTLINE(google-explicit-constructor)
  ALWAYS_INLINE HashTableConstIteratorAdapter(
      const typename HashTableType::const_iterator& impl)
      : impl_(impl) {}
  using GetType = typename Traits::IteratorConstGetType;
  using SourceGetType =
      typename HashTableType::ValueTraits::IteratorConstGetType;

  ALWAYS_INLINE GetType Get() const {
    return const_cast<GetType>(SourceGetType(impl_.Get()));
  }
  ALWAYS_INLINE typename Traits::IteratorConstReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE HashTableConstIteratorAdapter& operator++() {
    ++impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter operator++(int) {
    HashTableConstIteratorAdapter copy = *this;
    ++*this;
    return copy;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter& operator--() {
    --impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableConstIteratorAdapter operator--(int) {
    HashTableConstIteratorAdapter copy = *this;
    --*this;
    return copy;
  }
  typename HashTableType::const_iterator impl_;
};

template <typename HashTable, typename Traits>
std::ostream& operator<<(
    std::ostream& stream,
    const HashTableConstIteratorAdapter<HashTable, Traits>& iterator) {
  return stream << iterator.impl_;
}

template <typename HashTableType, typename Traits>
struct HashTableIteratorAdapter {
  static_assert(!IsTraceable<typename Traits::TraitType>::value);

  using iterator_category = std::bidirectional_iterator_tag;
  using value_type = HashTableType::ValueType;
  using difference_type = ptrdiff_t;
  using pointer = value_type*;
  using reference = value_type&;

  using GetType = typename Traits::IteratorGetType;
  using SourceGetType = typename HashTableType::ValueTraits::IteratorGetType;

  constexpr HashTableIteratorAdapter() = default;
  // NOLINTNEXTLINE(google-explicit-constructor)
  ALWAYS_INLINE HashTableIteratorAdapter(
      const typename HashTableType::iterator& impl)
      : impl_(impl) {}

  ALWAYS_INLINE GetType Get() const {
    return const_cast<GetType>(SourceGetType(impl_.Get()));
  }
  ALWAYS_INLINE typename Traits::IteratorReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE HashTableIteratorAdapter& operator++() {
    ++impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableIteratorAdapter operator++(int) {
    auto copy = *this;
    ++(*this);
    return copy;
  }

  ALWAYS_INLINE HashTableIteratorAdapter& operator--() {
    --impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableIteratorAdapter operator--(int) {
    auto copy = *this;
    --(*this);
    return copy;
  }

  ALWAYS_INLINE
  // NOLINTNEXTLINE(google-explicit-constructor)
  operator HashTableConstIteratorAdapter<HashTableType, Traits>() {
    typename HashTableType::const_iterator i = impl_;
    return i;
  }

  typename HashTableType::iterator impl_;
};

template <typename HashTableType, typename Traits>
  requires(IsTraceable<typename Traits::TraitType>::value)
struct HashTableIteratorAdapter<HashTableType, Traits> {
  STACK_ALLOCATED();

 public:
  using iterator_category = std::bidirectional_iterator_tag;
  using value_type = HashTableType::ValueType;
  using difference_type = ptrdiff_t;
  using pointer = value_type*;
  using reference = value_type&;

  using GetType = typename Traits::IteratorGetType;
  using SourceGetType = typename HashTableType::ValueTraits::IteratorGetType;

  constexpr HashTableIteratorAdapter() = default;
  // NOLINTNEXTLINE(google-explicit-constructor)
  ALWAYS_INLINE HashTableIteratorAdapter(
      const typename HashTableType::iterator& impl)
      : impl_(impl) {}

  ALWAYS_INLINE GetType Get() const {
    return const_cast<GetType>(SourceGetType(impl_.Get()));
  }
  ALWAYS_INLINE typename Traits::IteratorReferenceType operator*() const {
    return *Get();
  }
  ALWAYS_INLINE GetType operator->() const { return Get(); }

  ALWAYS_INLINE HashTableIteratorAdapter& operator++() {
    ++impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableIteratorAdapter operator++(int) {
    auto copy = *this;
    ++(*this);
    return copy;
  }

  ALWAYS_INLINE HashTableIteratorAdapter& operator--() {
    --impl_;
    return *this;
  }
  ALWAYS_INLINE HashTableIteratorAdapter operator--(int) {
    auto copy = *this;
    --(*this);
    return copy;
  }

  ALWAYS_INLINE
  // NOLINTNEXTLINE(google-explicit-constructor)
  operator HashTableConstIteratorAdapter<HashTableType, Traits>() {
    typename HashTableType::const_iterator i = impl_;
    return i;
  }

  typename HashTableType::iterator impl_;
};

template <typename HashTable, typename Traits>
std::ostream& operator<<(
    std::ostream& stream,
    const HashTableIteratorAdapter<HashTable, Traits>& iterator) {
  return stream << iterator.impl_;
}

template <typename T, typename U>
ALWAYS_INLINE bool operator==(const HashTableConstIteratorAdapter<T, U>& a,
                              const HashTableConstIteratorAdapter<T, U>& b) {
  return a.impl_ == b.impl_;
}

template <typename T, typename U>
ALWAYS_INLINE bool operator==(const HashTableIteratorAdapter<T, U>& a,
                              const HashTableIteratorAdapter<T, U>& b) {
  return a.impl_ == b.impl_;
}

// Both combinations of Const, non const.
template <typename T, typename U>
ALWAYS_INLINE bool operator==(const HashTableConstIteratorAdapter<T, U>& a,
                              const HashTableIteratorAdapter<T, U>& b) {
  return a.impl_ == b.impl_;
}

template <typename T, typename U>
ALWAYS_INLINE bool operator==(const HashTableIteratorAdapter<T, U>& a,
                              const HashTableConstIteratorAdapter<T, U>& b) {
  return a.impl_ == b.impl_;
}

template <typename Collection1, typename Collection2>
inline void RemoveAll(Collection1& collection,
                      const Collection2& to_be_removed) {
  if (collection.empty() || to_be_removed.empty())
    return;
  for (const auto& item : to_be_removed) {
    collection.erase(item);
  }
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_WTF_HASH_TABLE_H_
