// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_
#define BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "base/base_export.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace base {

// A C++20 structural tag type that applies unique compile-time identifiers to a
// lock. Because `LockMetricTag` holds only a pointer to a static
// `std::string_view` and a precomputed 64-bit hash, instances are 16 bytes on
// 64-bit platforms, impose no tag-name length cap, and can be passed by value
// as non-type template parameters (`template <LockMetricTag... kTags>`).
//
// Creation:
// Define tags at namespace scope with `DEFINE_LOCK_METRIC_TAG` using a
// unique name for each lock category, because the tag name forms part of the
// suffix in UMA histogram names.
//
// Prefix the tag name with the underlying lock type, such as
// "BaseLock.MyFeatureLock", or use the lock type alone, such as "BaseLock":
//   DEFINE_LOCK_METRIC_TAG(kMyFeatureLockTag, "BaseLock.MyFeatureLock");
//
// Add a matching histogram entry in histograms.xml when introducing a new tag.
class BASE_EXPORT LockMetricTag {
 public:
  // Default-constructs an empty sentinel tag (`is_none() == true`).
  constexpr LockMetricTag() = default;
  constexpr LockMetricTag(const LockMetricTag&) = default;
  constexpr LockMetricTag& operator=(const LockMetricTag&) = default;
  ~LockMetricTag() = default;

  consteval explicit LockMetricTag(const std::string_view& name)
      : name_(&name), hash_(HashName(name)) {
    CHECK(!name.empty());
  }
  // Prevent binding `name_` to a temporary `std::string_view` (such as an
  // implicit conversion from a string literal), which would leave `name_`
  // dangling.
  LockMetricTag(const std::string_view&&) = delete;

  constexpr std::string_view name() const {
    return name_ ? *name_ : std::string_view();
  }
  constexpr uint64_t hash() const { return hash_; }
  constexpr bool is_none() const { return name_ == nullptr && hash_ == 0; }

  friend constexpr bool operator==(const LockMetricTag& lhs,
                                   const LockMetricTag& rhs) {
    return lhs.hash_ == rhs.hash_ && lhs.is_none() == rhs.is_none() &&
           lhs.name() == rhs.name();
  }

  // C++20 [temp.param]/7 requires all non-static data members of a non-type
  // template parameter class to be public and non-mutable. Both members stay
  // non-const (and `name_` is a pointer rather than a reference) so
  // `LockMetricTag` remains default-constructible and copy-assignable inside
  // `LockMetricTagList` and `LockMetricsRecorder`'s ring buffer.
  // RAW_PTR_EXCLUSION: Points to compile-time static storage; `raw_ptr` is not
  // a C++20 structural type.
  RAW_PTR_EXCLUSION const std::string_view* name_ = nullptr;
  uint64_t hash_ = 0;

 private:
  // Generates a precomputed 64-bit hash key for tag names using FNV-1a hashing.
  // Standard Chromium hashing helpers such as `base::FastHash` and
  // `base::PersistentHash` are non-constexpr and cannot be evaluated in
  // consteval constructors required for `LockMetricTag` instances.
  static constexpr uint64_t HashName(std::string_view name) {
    constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
    constexpr uint64_t kFnvPrime = 1099511628211ULL;

    uint64_t hash = kFnvOffsetBasis;
    for (char c : name) {
      hash ^= static_cast<uint8_t>(c);
      hash *= kFnvPrime;
    }
    return hash;
  }
};

// Defines a compile-time `LockMetricTag` and its backing `std::string_view` at
// namespace scope.
//
// Why `inline constexpr` storage is required:
// 1. `static constexpr` gives internal linkage, which creates a distinct
//    address in each translation unit. Passing a tag whose `name_` pointer
//    differs across translation units into a lock template violates the One
//    Definition Rule (ODR).
// 2. `extern` with `BASE_EXPORT` expands to `__declspec(dllimport)` in Windows
//    `clang-cl` component builds, and the address of a `dllimport` symbol is
//    not a constant expression for a C++20 non-type template parameter.
//
// In component builds, separate shared libraries (`.so` / `.dll`) can each get
// a local `inline constexpr` copy. This is safe because `LockMetricsRecorder`
// keys histograms by `hash()`, not by `name_` pointer identity.
#define DEFINE_LOCK_METRIC_TAG(name, tag_string)                          \
  inline constexpr std::string_view name##_LockMetricTagName{tag_string}; \
  inline constexpr ::base::LockMetricTag name(name##_LockMetricTagName)

// Sentinel tag representing the absence of an optional tag in compile-time lock
// templates. Skipped when passed to `LockMetricTagList`.
inline constexpr LockMetricTag kLockMetricTagNone{};

// An array-backed container of `LockMetricTag` values passed to
// `ScopedLockAcquisitionTimer` to be recorded along with the lock acquisition
// time.
//
// Contains up to `kMaxTags` (3) `LockMetricTag` values representing lock
// categories/types.
//
// Example usage:
//     base::LockMetricTagList tags(base::kBaseLockMetricTag,
//                                  kThreadPoolLockMetricTag,
//                                  kTaskRunnerLockMetricTag);
//     base::LockMetricsRecorder::ScopedLockAcquisitionTimer timer(tags);
//
class BASE_EXPORT LockMetricTagList {
 public:
  static constexpr size_t kMaxTags = 3;

  // Constructs a `LockMetricTagList` from 1 to `kMaxTags` tags. Any
  // `kLockMetricTagNone` arguments are skipped; at least one non-none tag is
  // required.
  constexpr explicit LockMetricTagList(
      const LockMetricTag& tag1,
      const LockMetricTag& tag2 = kLockMetricTagNone,
      const LockMetricTag& tag3 = kLockMetricTagNone) {
    for (const LockMetricTag& tag : {tag1, tag2, tag3}) {
      if (!tag.is_none()) {
        tags_[size_++] = tag;
      }
    }
    CHECK_GT(size_, 0u);
  }

  constexpr size_t size() const { return size_; }

 protected:
  // Default constructor is protected to prevent clients from creating empty
  // `LockMetricTagList` instances, while exposing it for internal storage
  // initialization in containers like `base::RingBuffer`.
  constexpr LockMetricTagList() = default;

 private:
  friend class LockMetricsRecorder;
  friend class LockMetricsRecorderTest;
  friend class LockMetricTagTest;
  friend class TaggedMetricLock;
  friend class TaggedMetricLockTest;

  // Returns the `LockMetricTag` at the given index, or `nullptr` if out of
  // bounds.
  constexpr const LockMetricTag* operator[](size_t index) const {
    DCHECK_LT(index, kMaxTags);
    if (index >= size_) {
      return nullptr;
    }
    return &tags_[index];
  }

  std::array<LockMetricTag, kMaxTags> tags_{};
  uint8_t size_ = 0;
};

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_
