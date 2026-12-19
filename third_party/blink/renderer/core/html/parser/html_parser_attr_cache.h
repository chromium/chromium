// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_PARSER_ATTR_CACHE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_PARSER_ATTR_CACHE_H_

#include <array>
#include <bit>
#include <cstddef>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "third_party/blink/renderer/core/dom/qualified_name.h"
#include "third_party/blink/renderer/core/html/parser/html_token.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_impl.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"

namespace blink {

// Parser-scoped direct-mapped cache for repeated attribute values (17..64
// characters) and unknown attribute QualifiedNames (such as data-* and aria-*)
// encountered during HTML tokenization. Shorter values (<= 16 chars) are
// already handled lock-free by SmallStringCache in atomic_string_table.cc.
class HTMLParserAttrCache final {
  USING_FAST_MALLOC(HTMLParserAttrCache);

 public:
  HTMLParserAttrCache() = default;
  HTMLParserAttrCache(const HTMLParserAttrCache&) = delete;
  HTMLParserAttrCache& operator=(const HTMLParserAttrCache&) = delete;

  ALWAYS_INLINE AtomicString
  LookupOrCreateValue(const HTMLToken::Attribute& attribute);

  ALWAYS_INLINE QualifiedName
  LookupOrCreateUnknownName(const HTMLToken::Attribute& attribute);

 private:
  // Direct-mapped sizes fit one page's hot values and custom names in L1
  // (768 bytes on 64-bit). Values <= 16 chars already hit SmallStringCache in
  // atomic_string_table.cc lock-free, so cache 17..64 char values and <= 48
  // char custom names while skipping longer one-off payloads.
  static constexpr size_t kValueSlotCount = 64;
  static constexpr size_t kMinCachedValueLength = 17;
  static constexpr size_t kMaxCachedValueLength = 64;
  static constexpr size_t kUnknownNameSlotCount = 32;
  static constexpr size_t kMaxCachedNameLength = 48;
  static_assert(std::has_single_bit(kValueSlotCount));
  static_assert(std::has_single_bit(kUnknownNameSlotCount));

  ALWAYS_INLINE static size_t FingerprintHash(base::span<const UChar> chars);

  std::array<AtomicString, kValueSlotCount> value_slots_;
  std::array<scoped_refptr<QualifiedNameImpl>, kUnknownNameSlotCount>
      unknown_name_slots_;
};

// Mixes length with four interior code-unit samples using Fibonacci
// multiplication and xorshift avalanche so slot selection stays O(1) for
// 17..64 char inputs; callers still run full Equal() to handle collisions.
// static
ALWAYS_INLINE size_t
HTMLParserAttrCache::FingerprintHash(base::span<const UChar> chars) {
  const size_t length = chars.size();
  size_t hash = length * 0x9e3779b1u;
  hash ^= size_t{chars[0]} << 1;
  hash ^= size_t{chars[length / 3]} << 7;
  hash ^= size_t{chars[(length * 2) / 3]} << 13;
  hash ^= size_t{chars[length - 1]} << 19;
  return hash ^ (hash >> 11) ^ (hash >> 21);
}

ALWAYS_INLINE AtomicString HTMLParserAttrCache::LookupOrCreateValue(
    const HTMLToken::Attribute& attribute) {
  const base::span<const UChar> value_chars(attribute.ValueBuffer());
  const size_t length = value_chars.size();
  if (length < kMinCachedValueLength || length > kMaxCachedValueLength) {
    return attribute.GetValue();
  }
  AtomicString& slot =
      value_slots_[FingerprintHash(value_chars) & (kValueSlotCount - 1)];
  if (!slot.IsNull() && Equal(slot.Impl(), value_chars)) {
    return slot;
  }
  AtomicString value = attribute.GetValue();
  slot = value;
  return value;
}

ALWAYS_INLINE QualifiedName HTMLParserAttrCache::LookupOrCreateUnknownName(
    const HTMLToken::Attribute& attribute) {
  const base::span<const UChar> name_chars(attribute.NameBuffer());
  const size_t length = name_chars.size();
  if (length == 0 || length > kMaxCachedNameLength) {
    return QualifiedName(attribute.GetName());
  }
  scoped_refptr<QualifiedNameImpl>& slot =
      unknown_name_slots_[FingerprintHash(name_chars) &
                          (kUnknownNameSlotCount - 1)];
  if (slot && Equal(slot->local_name_.Impl(), name_chars)) {
    return QualifiedName(slot);
  }
  QualifiedName name(attribute.GetName());
  slot = name.Impl();
  return name;
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_PARSER_ATTR_CACHE_H_
