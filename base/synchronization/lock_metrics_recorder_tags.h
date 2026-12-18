// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_
#define BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_

#include <cstdint>
#include <string_view>

#include "base/base_export.h"
#include "base/check.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace base {

// Compile-time identifier for a lock category in `LockMetricsRecorder`. Each
// tag can optionally point to a `parent_` tag to form a static hierarchy (for
// example, `kTaskQueuePostTag` -> `kTaskQueueTag` -> `kBaseLockMetricTag`);
// when a contended sample is reported, `LockMetricsRecorder` walks the
// `parent_` chain and records to every ancestor's histogram.
//
// Creation:
// Define tags at namespace scope as `inline constexpr` with a unique name for
// each lock category, because the tag name forms part of the suffix in UMA
// histogram names. Pass a parent tag pointer as the optional second argument
// to emit to ancestor histograms as well:
//   inline constexpr base::LockMetricTag kMyFeatureLockTag(
//       "BaseLock.MyFeatureLock", &base::kBaseLockMetricTag);
//
// Why `inline constexpr` storage is required:
// 1. `static constexpr` gives internal linkage, creating a distinct address per
//    translation unit and violating the One Definition Rule (ODR) when passed
//    as a `const LockMetricTag&` template parameter.
// 2. `extern` with `BASE_EXPORT` expands to `__declspec(dllimport)` in Windows
//    `clang-cl` component builds, and the address of a `dllimport` symbol is
//    not a constant expression for a C++20 non-type template parameter.
//
// In component builds, separate shared libraries (`.so` / `.dll`) can each get
// a local `inline constexpr` copy. This is safe because `LockMetricsRecorder`
// keys histograms by `hash()`, not by pointer identity.
//
// Add a matching histogram entry in histograms.xml when introducing a new tag.
class BASE_EXPORT LockMetricTag {
 public:
  constexpr LockMetricTag(const LockMetricTag&) = default;
  constexpr LockMetricTag& operator=(const LockMetricTag&) = default;
  ~LockMetricTag() = default;

  consteval explicit LockMetricTag(std::string_view name,
                                   const LockMetricTag* parent = nullptr)
      : name_(name), hash_(HashName(name)), parent_(parent) {
    CHECK(!name.empty());
    // Each `LockMetricTag` is `consteval`-constructed and immutable, so any
    // existing `parent` chain is already acyclic by induction. Checking
    // `cur != this` along the chain rejects self-referencing definitions at
    // compile time and guarantees termination.
    for (const LockMetricTag* cur = parent; cur != nullptr;
         cur = cur->parent_) {
      CHECK(cur != this);
      CHECK(cur->hash_ != hash_ && cur->name() != name);
    }
  }

  constexpr std::string_view name() const { return name_; }
  constexpr uint64_t hash() const { return hash_; }
  constexpr const LockMetricTag* parent() const { return parent_; }

  // Returns true if `ancestor` appears in this tag's `parent_` chain.
  constexpr bool HasAncestor(const LockMetricTag& ancestor) const {
    for (const LockMetricTag* cur = parent_; cur != nullptr;
         cur = cur->parent_) {
      if (*cur == ancestor) {
        return true;
      }
    }
    return false;
  }

  friend constexpr bool operator==(const LockMetricTag& lhs,
                                   const LockMetricTag& rhs) {
    if (&lhs == &rhs) {
      return true;
    }
    if (lhs.hash_ != rhs.hash_ || lhs.name_ != rhs.name_) {
      return false;
    }
    if (lhs.parent_ == rhs.parent_) {
      return true;
    }
    return lhs.parent_ && rhs.parent_ && *lhs.parent_ == *rhs.parent_;
  }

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

  std::string_view name_;
  uint64_t hash_;
  // RAW_PTR_EXCLUSION: Points to compile-time static storage; `raw_ptr` cannot
  // be evaluated in `consteval` constructors.
  RAW_PTR_EXCLUSION const LockMetricTag* parent_;
};

// Non-null, compile-time-verified pointer to a `LockMetricTag` with static
// storage duration. Because the constructor is `consteval`, passing the address
// of a stack, heap, `thread_local`, or arbitrary runtime `LockMetricTag` is a
// compile-time error, preventing use-after-free when `LockMetricsRecorder`
// buffers samples until the thread goes idle.
class BASE_EXPORT LockMetricTagPtr {
 public:
  // NOLINTNEXTLINE(google-explicit-constructor)
  consteval LockMetricTagPtr(const LockMetricTag* tag) : tag_(tag) {
    CHECK(tag != nullptr);
  }
  constexpr LockMetricTagPtr(const LockMetricTagPtr&) = default;
  constexpr LockMetricTagPtr& operator=(const LockMetricTagPtr&) = default;
  ~LockMetricTagPtr() = default;

  constexpr const LockMetricTag* get() const { return tag_; }
  constexpr const LockMetricTag& operator*() const { return *tag_; }
  constexpr const LockMetricTag* operator->() const { return tag_; }
  constexpr explicit operator bool() const { return tag_ != nullptr; }

 private:
  friend class LockMetricsRecorder;

  // Default constructor is private so only `LockMetricsRecorder`'s
  // `RingBuffer` can default-initialize empty `LockMetricSample` slots.
  constexpr LockMetricTagPtr() = default;

  // RAW_PTR_EXCLUSION: Guaranteed by `consteval` to point to static storage;
  // `raw_ptr` is avoided on `LockMetricsRecorder`'s non-allocating recording
  // path.
  RAW_PTR_EXCLUSION const LockMetricTag* tag_ = nullptr;
};

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_LOCK_METRICS_RECORDER_TAGS_H_
