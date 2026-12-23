// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_I18N_INTERNAL_IMMUTABLE_STRING_H_
#define BASE_I18N_INTERNAL_IMMUTABLE_STRING_H_

#include <sys/types.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <string_view>
#include <utility>

#include "base/component_export.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"

namespace base::i18n_internal {

constexpr size_t TotalSize(base::span<const std::string_view> parts) {
  return std::ranges::fold_left(
      parts, size_t{0},
      [](size_t total, std::string_view part) { return total + part.size(); });
}

constexpr void CopyParts(base::span<const std::string_view> parts,
                         base::span<char> dest) {
  for (const std::string_view& part : parts) {
    base::span(dest).first(part.size()).copy_from_nonoverlapping(part);
    dest = dest.subspan(part.size());
  }
}

// An immutable string storage that optimizes for memory usage by using a small
// stack-allocated buffer (SSO) and falling back to a heap-allocated buffer for
// larger strings.
// There is also a consteval constructor to support string literals. In that
// case, only a std::string_view is kept. Note that this is safe (no dangling
// pointers can happen) as the consteval constructor guarantees that the inner
// std::string_view here is pointing to a string literal constructed at
// compile-time.
//
// The storage is a tagged union rather than a `std::variant`: copying and
// destroying a `std::variant` dispatches through function pointer tables (with
// CFI checks in official builds) unless the compiler manages to inline them,
// which made `LanguageTag` copies slow and their cost dependent on the
// toolchain. With the tagged union, a copy is a branch on `type_` plus a
// fixed-size copy (only heap strings allocate) and destruction is a single
// branch.
class COMPONENT_EXPORT(I18N_INTERNAL) ImmutableString {
 public:
  // The size limit where we expect to keep things all in the stack.
  static constexpr size_t kSmallBufferSize = 14;

  // Class that stores a small (determined by `kSmallBufferSize`), fixed-size
  // and immutable string. The class is copyable and movable for convenient
  // implementation of `ImmutableString`.
  class COMPONENT_EXPORT(I18N_INTERNAL) StackString {
   public:
    inline constexpr StackString();
    inline constexpr explicit StackString(
        base::span<const std::string_view> parts);

    ~StackString() = default;
    StackString(const StackString& other) = default;
    StackString& operator=(const StackString& other) = default;
    StackString(StackString&& other) = default;
    StackString& operator=(StackString&& other) = default;

    inline constexpr std::string_view AsString() const;

   private:
    std::array<char, kSmallBufferSize + 1u> storage_;
    // We only need one byte for keeping the size of a small string.
    uint8_t size_ = 0;
  };

  // Constructs an empty string.
  inline constexpr ImmutableString();
  inline constexpr ~ImmutableString();

  // Constructs the string by joining multiple string_views.
  inline constexpr explicit ImmutableString(
      base::span<const std::string_view> parts);

  // Compile-time constructor for `ImmutableString`, it needs a first argument
  // the ForceConstevalConstructor for the compiler to identify which
  // constructor to use.
  struct ForceConstevalConstructor {};

  // Compile-time constructor for long `ImmutableString` utilizing
  // std::string_view. Marked `consteval` to guarantee it can only be invoked in
  // compile-time contexts, preventing runtime dangling pointer bugs.
  inline consteval ImmutableString(ForceConstevalConstructor,
                                   std::string_view consteval_string);

  inline constexpr ImmutableString(const ImmutableString& other);
  inline constexpr ImmutableString& operator=(const ImmutableString& other);
  inline constexpr ImmutableString(ImmutableString&& other) noexcept;
  inline constexpr ImmutableString& operator=(ImmutableString&& other) noexcept;

  // Returns the string as a std::string_view.
  constexpr std::string_view AsString() const {
    if (type_ == Type::kStack) {
      return stack_.AsString();
    }
    if (type_ == Type::kHeap) {
      return std::string_view(heap_.data(), heap_.size());
    }
    return literal_;
  }

 private:
  enum class Type : uint8_t {
    kStack,
    kHeap,
    // A std::string_view pointing to a string literal, see the consteval
    // constructor.
    kLiteral,
  };

  // Starts the lifetime of the union member matching `other.type_` with a copy
  // of (or the contents moved out of) `other`. Requires that no union member is
  // alive.
  inline constexpr void ConstructFrom(const ImmutableString& other);
  inline constexpr void ConstructFrom(ImmutableString&& other);
  // Ends the lifetime of the active union member.
  inline constexpr void Destroy();

  union {
    StackString stack_;
    base::HeapArray<char> heap_;
    std::string_view literal_;
  };
  Type type_;
};

inline constexpr ImmutableString::StackString::StackString() : storage_{} {}

inline constexpr ImmutableString::StackString::StackString(
    base::span<const std::string_view> parts)
    : storage_{}, size_(base::checked_cast<uint8_t>(TotalSize(parts))) {
  CopyParts(parts, base::span<char>(storage_));
  storage_[size_] = '\0';
}

inline constexpr std::string_view ImmutableString::StackString::AsString()
    const {
  return std::string_view(storage_).substr(0u, static_cast<size_t>(size_));
}

inline constexpr ImmutableString::ImmutableString()
    : stack_(), type_(Type::kStack) {}

inline constexpr ImmutableString::~ImmutableString() {
  Destroy();
}

inline constexpr ImmutableString::ImmutableString(
    base::span<const std::string_view> parts) {
  if (TotalSize(parts) <= ImmutableString::kSmallBufferSize) {
    std::construct_at(&stack_, parts);
    type_ = Type::kStack;
  } else {
    auto array = base::HeapArray<char>::Uninit(TotalSize(parts));
    CopyParts(parts, array.as_span());
    std::construct_at(&heap_, std::move(array));
    type_ = Type::kHeap;
  }
}

inline consteval ImmutableString::ImmutableString(
    ForceConstevalConstructor,
    std::string_view consteval_string)
    : literal_(consteval_string), type_(Type::kLiteral) {}

inline constexpr void ImmutableString::ConstructFrom(
    const ImmutableString& other) {
  type_ = other.type_;
  if (type_ == Type::kStack) {
    std::construct_at(&stack_, other.stack_);
  } else if (type_ == Type::kHeap) {
    std::construct_at(&heap_, base::HeapArray<char>::CopiedFrom(other.heap_));
  } else {
    std::construct_at(&literal_, other.literal_);
  }
}

inline constexpr void ImmutableString::ConstructFrom(ImmutableString&& other) {
  type_ = other.type_;
  if (type_ == Type::kStack) {
    std::construct_at(&stack_, other.stack_);
  } else if (type_ == Type::kHeap) {
    std::construct_at(&heap_, std::move(other.heap_));
  } else {
    std::construct_at(&literal_, other.literal_);
  }
}

inline constexpr void ImmutableString::Destroy() {
  // `StackString` and `std::string_view` are trivially destructible.
  if (type_ == Type::kHeap) {
    std::destroy_at(&heap_);
  }
}

inline constexpr ImmutableString::ImmutableString(
    const ImmutableString& other) {
  ConstructFrom(other);
}

inline constexpr ImmutableString& ImmutableString::operator=(
    const ImmutableString& other) {
  if (this != &other) {
    Destroy();
    ConstructFrom(other);
  }
  return *this;
}

inline constexpr ImmutableString::ImmutableString(
    ImmutableString&& other) noexcept {
  ConstructFrom(std::move(other));
}

inline constexpr ImmutableString& ImmutableString::operator=(
    ImmutableString&& other) noexcept {
  if (this != &other) {
    Destroy();
    ConstructFrom(std::move(other));
  }
  return *this;
}

static_assert(sizeof(ImmutableString) <= 24,
              "Keep ImmutableString's stack footprint low.");

}  // namespace base::i18n_internal

#endif  // BASE_I18N_INTERNAL_IMMUTABLE_STRING_H_
