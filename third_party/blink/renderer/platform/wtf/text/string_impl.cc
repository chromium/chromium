/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003, 2004, 2005, 2006, 2007, 2008, 2009, 2013 Apple Inc. All
 * rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "third_party/blink/renderer/platform/wtf/text/string_impl.h"

#include <hwy/highway.h>
#include <unicode/uvernum.h>

#include <algorithm>
#include <memory>

#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/i18n/string_search.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_view_util.h"
#include "third_party/blink/renderer/platform/wtf/allocator/partitions.h"
#include "third_party/blink/renderer/platform/wtf/dynamic_annotations.h"
#include "third_party/blink/renderer/platform/wtf/leak_annotations.h"
#include "third_party/blink/renderer/platform/wtf/size_assertions.h"
#include "third_party/blink/renderer/platform/wtf/static_constructors.h"
#include "third_party/blink/renderer/platform/wtf/std_lib_extras.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string_table.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"
#include "third_party/blink/renderer/platform/wtf/text/character_visitor.h"
#include "third_party/blink/renderer/platform/wtf/text/string_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/string_internal.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"
#include "third_party/blink/renderer/platform/wtf/text/unicode.h"
#include "third_party/blink/renderer/platform/wtf/text/unicode_string.h"
#include "third_party/blink/renderer/platform/wtf/text/utf16.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

using std::numeric_limits;

namespace blink {

namespace {

#if U_ICU_VERSION_MAJOR_NUM > 78 ||   \
    (U_ICU_VERSION_MAJOR_NUM == 78 && \
     (U_ICU_VERSION_MINOR_NUM > 2 ||  \
      (U_ICU_VERSION_MINOR_NUM == 2 && U_ICU_VERSION_PATCHLEVEL_NUM > 0)))
#error \
    "ICU has been updated past 78.2.0. Check if ICU-23485 (_cmpFold " \
    "surrogate rewind) is fixed; if so, remove the "                  \
    "DeprecatedEqualIgnoringCase unpaired-surrogate workaround "      \
    "(crbug.com/590586874), otherwise update this version check."
#endif

// Workaround for ICU-23485 (crbug.com/590586874): avoid calling ICU
// `u_memcasecmp` (`_cmpFold`) when either string contains an unpaired
// surrogate.
BASE_FEATURE(kDeprecatedEqualIgnoringCaseAvoidUnpairedSurrogate,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool HasUnpairedSurrogate(base::span<const UChar> chars) {
  for (size_t i = 0; i < chars.size(); ++i) {
    const UChar c = chars[i];
    if (U16_IS_SURROGATE(c)) {
      if (U16_IS_SURROGATE_LEAD(c) && i + 1 < chars.size() &&
          U16_IS_TRAIL(chars[i + 1])) {
        ++i;
      } else {
        return true;
      }
    }
  }
  return false;
}

struct SameSizeAsStringImpl {
#if DCHECK_IS_ON()
  wtf_size_t ref_count_change_count;
#endif
  int fields[3];
};

ASSERT_SIZE(StringImpl, SameSizeAsStringImpl);

std::u16string ToU16String(base::span<const LChar> chars) {
  std::u16string s;
  s.reserve(chars.size());

  for (size_t i = 0u; i < chars.size(); ++i) {
    s.push_back(chars[i]);
  }
  return s;
}

std::u16string ToU16String(base::span<const UChar> chars) {
  return std::u16string(base::as_string_view(chars));
}

std::u16string ToU16String(const StringView& s) {
  return VisitCharacters(s, [](auto chars) { return ToU16String(chars); });
}

template <typename DestChar, typename SrcChar>
void CopyAndReplace(base::span<DestChar> dest,
                    base::span<const SrcChar> src,
                    DestChar old_char,
                    DestChar new_char) {
  for (size_t i = 0; i < src.size(); ++i) {
    DestChar ch = src[i];
    if (ch == old_char) {
      ch = new_char;
    }
    dest[i] = ch;
  }
}

// Compute the new size for a string with the original length of `length` after
// replacing `match_count` matches of `old_pattern_length` with
// `new_pattern_length`. Used by the various Replace() variants.
wtf_size_t ComputeSizeAfterReplacement(wtf_size_t length,
                                       wtf_size_t match_count,
                                       wtf_size_t old_pattern_length,
                                       wtf_size_t new_pattern_length) {
  const base::CheckedNumeric<wtf_size_t> checked_match_count(match_count);
  base::CheckedNumeric<wtf_size_t> checked_new_size(length);
  checked_new_size -= checked_match_count * old_pattern_length;
  checked_new_size += checked_match_count * new_pattern_length;
  return checked_new_size.ValueOrDie();
}

void CopyStringFragment(const StringView& fragment,
                        base::span<UChar> destination) {
  CHECK(!fragment.IsNull());
  auto destination_fragment = destination.first(fragment.length());
  if (fragment.Is8Bit()) {
    StringImpl::CopyChars(destination_fragment, fragment.Span8());
  } else {
    destination_fragment.copy_from(fragment.Span16());
  }
}

void CopyStringFragment(const StringView& fragment,
                        base::span<LChar> destination) {
  CHECK(!fragment.IsNull());
  destination.copy_prefix_from(fragment.Span8());
}

}  // namespace

void* StringImpl::operator new(size_t size) {
  DCHECK_EQ(size, sizeof(StringImpl));
  return Partitions::BufferMalloc(size, "blink::StringImpl");
}

void StringImpl::operator delete(StringImpl* impl, std::destroying_delete_t) {
  DCHECK(!impl->IsStatic());
  size_t size = impl->GetAllocatedSize();
  impl->~StringImpl();
  // Use sized deallocation. We explicitly pass `GetAllocatedSize()` because
  // StringImpl instances are allocated with a dynamic size
  Partitions::BufferFreeWithSize(impl, size);
}

void StringImpl::DestroyIfNeeded() {
  // Pay the acquire cost only on the possible-last-reference path, before
  // checking kIsAtomic so we're sure flag writes are visible. The value may
  // be greater than 1 if the string was revived by AtomicStringTable::Add()
  // after Release() observed 1.
  const uint32_t ref_count = RefCountAtomic().load(std::memory_order_acquire);
  if (HashAndFlagsAtomic().load(std::memory_order_acquire) & kIsAtomic) {
    if (AtomicStringTable::Instance().ReleaseAndRemoveIfNeeded(this)) {
      delete this;
    } else {
      // AtomicStringTable::Add() revived this before we started really
      // killing it.
    }
  } else {
    DCHECK_EQ(ref_count, 1u);
    delete this;
  }
}

uint32_t StringImpl::ComputeAsciiFlags() const {
  AsciiStringAttributes ascii_attributes = VisitCharacters(
      *this, [](auto chars) { return CharacterAttributes(chars); });
  uint32_t new_flags = AsciiStringAttributesToFlags(ascii_attributes);
  const uint32_t previous_flags =
      HashAndFlagsAtomic().fetch_or(new_flags, std::memory_order_relaxed);
  static constexpr uint32_t mask =
      kAsciiPropertyCheckDone | kContainsOnlyAscii | kIsLowerAscii;
  DCHECK((previous_flags & mask) == 0 || (previous_flags & mask) == new_flags);
  return new_flags;
}

#if DCHECK_IS_ON()
std::string StringImpl::AsciiForDebugging() const {
  return String(IsolatedCopy()->Substring(0, 128)).Ascii();
}
#endif

scoped_refptr<StringImpl> StringImpl::CreateUninitialized(
    size_t length,
    base::span<LChar>& data) {
  if (!length) {
    data = {};
    return empty_;
  }
  const size_type narrowed_length = base::checked_cast<size_type>(length);

  // Allocate a single buffer large enough to contain the StringImpl
  // struct as well as the data which it contains. This removes one
  // heap allocation from this call.
  StringImpl* string = new (Partitions::BufferMalloc(
      AllocationSize<LChar>(narrowed_length), "blink::StringImpl"))
      StringImpl(narrowed_length, kForce8BitConstructor);

  data = string->CharacterBuffer<LChar>();
  return base::AdoptRef(string);
}

scoped_refptr<StringImpl> StringImpl::CreateUninitialized(
    size_t length,
    base::span<UChar>& data) {
  if (!length) {
    data = {};
    return empty_;
  }
  const size_type narrowed_length = base::checked_cast<size_type>(length);

  // Allocate a single buffer large enough to contain the StringImpl
  // struct as well as the data which it contains. This removes one
  // heap allocation from this call.
  StringImpl* string = new (Partitions::BufferMalloc(
      AllocationSize<UChar>(narrowed_length), "blink::StringImpl"))
      StringImpl(narrowed_length);

  data = string->CharacterBuffer<UChar>();
  return base::AdoptRef(string);
}

static StaticStringsTable& StaticStrings() {
  DEFINE_STATIC_LOCAL(StaticStringsTable, static_strings, ());
  return static_strings;
}

#if DCHECK_IS_ON()
static bool g_allow_creation_of_static_strings = true;
#endif

const StaticStringsTable& StringImpl::AllStaticStrings() {
  return StaticStrings();
}

void StringImpl::FreezeStaticStrings() {
  DCHECK(IsMainThread());

#if DCHECK_IS_ON()
  g_allow_creation_of_static_strings = false;
#endif
}

StringImpl::size_type StringImpl::highest_static_string_length_ = 0;

constexpr StringImpl StringImpl::g_global_empty(
    StringImpl::kConstructEmptyString);
constexpr StringImpl StringImpl::g_global_empty16_bit(
    StringImpl::kConstructEmptyString16Bit);
// Callers need the global empty strings to be non-const.
constinit StringImpl* const StringImpl::empty_ =
    const_cast<StringImpl*>(&StringImpl::g_global_empty);
constinit StringImpl* const StringImpl::empty16_bit_ =
    const_cast<StringImpl*>(&StringImpl::g_global_empty16_bit);
void StringImpl::InitStatics() {}

StringImpl* StringImpl::CreateStatic(base::span<const char> string) {
#if DCHECK_IS_ON()
  DCHECK(g_allow_creation_of_static_strings);
#endif
  DCHECK(!string.empty());
  DCHECK(string.data());

  uint32_t hash = HashString24(base::as_bytes(string));

  StaticStringsTable::const_iterator it = StaticStrings().find(hash);
  if (it != StaticStrings().end()) {
    DCHECK_EQ(base::as_string_view(it->value->Span8()),
              base::as_string_view(string));
    return it->value;
  }
  const size_type narrowed_length = static_cast<size_type>(string.size());

  // Allocate a single buffer large enough to contain the StringImpl
  // struct as well as the data which it contains. This removes one
  // heap allocation from this call.
  WTF_INTERNAL_LEAK_SANITIZER_DISABLED_SCOPE;
  StringImpl* impl = new (Partitions::BufferMalloc(
      AllocationSize<LChar>(narrowed_length), "blink::StringImpl"))
      StringImpl(narrowed_length, hash, kStaticString);

  impl->CharacterBuffer<LChar>().copy_from(base::as_bytes(string));
#if DCHECK_IS_ON()
  impl->AssertHashIsCorrect();
#endif

  DCHECK(IsMainThread());
  highest_static_string_length_ =
      std::max(highest_static_string_length_, narrowed_length);
  String added = AtomicStringTable::Instance().AddStaticLiteral(impl);
  DCHECK(added.Impl()->IsStatic());
  StaticStrings().insert(hash, added.Impl());
  WTF_ANNOTATE_BENIGN_RACE(added.Impl(),
                           "Benign race on the reference counter of a static "
                           "string created by StringImpl::createStatic");

  return added.Impl();
}

StringImpl* StringImpl::CreateStatic(const StringImpl* static_impl) {
#if DCHECK_IS_ON()
  DCHECK(g_allow_creation_of_static_strings);
#endif
  DCHECK(static_impl);
  DCHECK(static_impl->length());
  DCHECK(static_impl->IsStatic());
  DCHECK(static_impl->Is8Bit());
  DCHECK(static_impl->IsAtomic());
  DCHECK(static_impl->HasHash());

  uint32_t hash = static_impl->ExistingHash();

  StaticStringsTable::const_iterator it = StaticStrings().find(hash);
  if (it != StaticStrings().end()) {
    DCHECK_EQ(base::as_string_view(it->value->Span8()),
              base::as_string_view(static_impl->Span8()));
    return it->value;
  }

  StringImpl* impl = const_cast<StringImpl*>(static_impl);
#if DCHECK_IS_ON()
  impl->AssertHashIsCorrect();
#endif

  DCHECK(IsMainThread());
  highest_static_string_length_ =
      std::max(highest_static_string_length_, impl->length());
  String added = AtomicStringTable::Instance().AddStaticLiteral(impl);
  DCHECK(added.Impl()->IsStatic());
  StaticStrings().insert(hash, added.Impl());
  return added.Impl();
}

void StringImpl::ReserveStaticStringsCapacityForSize(wtf_size_t size) {
#if DCHECK_IS_ON()
  DCHECK(g_allow_creation_of_static_strings);
#endif
  StaticStrings().ReserveCapacityForSize(size);
  AtomicStringTable::Instance().ReserveCapacity(size);
}

scoped_refptr<StringImpl> StringImpl::Create(
    base::span<const UChar> utf16_data) {
  if (utf16_data.empty()) {
    return empty_;
  }
  base::span<UChar> string_data;
  scoped_refptr<StringImpl> string =
      CreateUninitialized(utf16_data.size(), string_data);
  string_data.copy_from(utf16_data);
  return string;
}

scoped_refptr<StringImpl> StringImpl::Create(
    base::span<const LChar> latin1_data) {
  if (latin1_data.empty()) {
    return empty_;
  }
  base::span<LChar> string_data;
  scoped_refptr<StringImpl> string =
      CreateUninitialized(latin1_data.size(), string_data);
  string_data.copy_from(latin1_data);
  return string;
}

scoped_refptr<StringImpl> StringImpl::Create(
    base::span<const LChar> characters,
    AsciiStringAttributes ascii_attributes) {
  scoped_refptr<StringImpl> ret = Create(characters);
  if (!characters.empty()) {
    // If length is 0 then `ret` is empty_ and should not have its
    // attributes calculated or changed.
    uint32_t new_flags = AsciiStringAttributesToFlags(ascii_attributes);
    ret->HashAndFlagsAtomic().fetch_or(new_flags, std::memory_order_relaxed);
  }

  return ret;
}

scoped_refptr<StringImpl> StringImpl::Create8BitIfPossible(
    base::span<const UChar> characters) {
  if (!characters.data() || characters.empty()) {
    return empty_;
  }

  base::span<LChar> data;
  scoped_refptr<StringImpl> string =
      CreateUninitialized(characters.size(), data);

  for (size_t i = 0; i < characters.size(); ++i) {
    const UChar c = characters[i];
    if (c & 0xff00) {
      return Create(characters);
    }
    data[i] = static_cast<LChar>(c);
  }
  return string;
}

bool StringImpl::ContainsOnlyWhitespaceOrEmpty() {
  // FIXME: The definition of whitespace here includes a number of characters
  // that are not whitespace from the point of view of LayoutText; I wonder if
  // that's a problem in practice.
  return VisitCharacters(*this, [](const auto& str) {
    return std::ranges::all_of(str, [](auto ch) { return IsAsciiSpace(ch); });
  });
}

scoped_refptr<StringImpl> StringImpl::Substring(size_type start,
                                                size_type length) const {
  if (start >= length_)
    return empty_;
  size_type max_length = length_ - start;
  if (length >= max_length) {
    // RefPtr has trouble dealing with const arguments. It should be updated
    // so this const_cast is not necessary.
    if (!start)
      return const_cast<StringImpl*>(this);
    length = max_length;
  }
  if (Is8Bit())
    return Create(Span8().subspan(start, length));

  return Create(Span16().subspan(start, length));
}

UChar32 StringImpl::CodePointAtOrZero(size_type i) {
  if (Is8Bit()) {
    return Span8()[i];
  }
  const UChar32 c = CodePointAt(Span16(), i);
  return U_IS_SURROGATE(c) ? 0 : c;
}

size_t StringImpl::CopyTo(base::span<UChar> buffer, size_type start) const {
  size_t number_of_characters_to_copy =
      std::min<size_t>(length() - start, buffer.size());
  if (!number_of_characters_to_copy)
    return 0;
  buffer = buffer.first(number_of_characters_to_copy);
  VisitCharacters(*this, [&](auto chars) {
    CopyChars(buffer, chars.subspan(start, number_of_characters_to_copy));
  });
  return number_of_characters_to_copy;
}

class StringImplAllocator {
 public:
  using ResultStringType = scoped_refptr<StringImpl>;

  template <typename CharType>
  scoped_refptr<StringImpl> Alloc(wtf_size_t length,
                                  base::span<CharType>& buffer) {
    return StringImpl::CreateUninitialized(length, buffer);
  }
};

scoped_refptr<StringImpl> StringImpl::ToAsciiLower() {
  if (ContainsNoAsciiUpper()) {
    return this;
  }
  return ConvertAsciiCase(*this, LowerConverter(), StringImplAllocator());
}

scoped_refptr<StringImpl> StringImpl::ToAsciiUpper() {
  if (VisitCharacters(*this,
                      [](auto chars) { return ContainsNoAsciiLower(chars); })) {
    return this;
  }
  return ConvertAsciiCase(*this, UpperConverter(), StringImplAllocator());
}

scoped_refptr<StringImpl> StringImpl::Fill(UChar character) {
  if (!(character & ~0x7F)) {
    base::span<LChar> data;
    scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data);
    std::ranges::fill(data, static_cast<LChar>(character));
    return new_impl;
  }
  base::span<UChar> data;
  scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data);
  std::ranges::fill(data, character);
  return new_impl;
}

scoped_refptr<StringImpl> StringImpl::FoldCase() {
  CHECK_LE(length_, static_cast<size_type>(numeric_limits<int32_t>::max()));

  auto fold_case_16bit_slow = [](base::span<const UChar> source16,
                                 scoped_refptr<StringImpl> original_string) {
    base::span<UChar> data16;
    scoped_refptr<StringImpl> new_impl =
        StringImpl::CreateUninitialized(source16.size(), data16);

    std::optional<size_t> real_length = unicode::FoldCase(source16, data16);
    if (real_length && *real_length != data16.size()) {
      new_impl = StringImpl::CreateUninitialized(*real_length, data16);
      real_length = unicode::FoldCase(source16, data16);
    }
    return real_length ? new_impl : original_string;
  };

  const bool is_ascii = ContainsOnlyAsciiOrEmpty();

  return VisitCharacters(*this, [&](auto chars) -> scoped_refptr<StringImpl> {
    if (is_ascii) {
      // Faster implementation for cases where all the characters are ASCII.
      using CharType = typename decltype(chars)::value_type;
      base::span<CharType> data;
      scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data);
      for (size_t i = 0; i < chars.size(); ++i) {
        data[i] = ::blink::ToAsciiLower(chars[i]);
      }
      return new_impl;
    }

    // Slower implementation for cases that include non-ASCII characters.
    using CharType = typename decltype(chars)::value_type;
    if constexpr (std::is_same_v<CharType, LChar>) {
      Vector<UChar, 512> source16(length_);
      for (wtf_size_t i = 0; i < length_; ++i) {
        source16[i] = chars[i];
      }
      return fold_case_16bit_slow(source16, this);
    } else {
      return fold_case_16bit_slow(chars, this);
    }
  });
}

template <class UCharPredicate>
inline scoped_refptr<StringImpl> StringImpl::StripMatchedCharacters(
    UCharPredicate predicate) {
  return VisitCharacters(*this, [&](auto chars) -> scoped_refptr<StringImpl> {
    const auto [start, len] =
        internal::StrippedMatchedCharactersRange(chars, predicate);
    if (len == 0) {
      return empty_;
    }
    if (start == 0 && len == length_) {
      return this;
    }
    return Create(chars.subspan(start, len));
  });
}

class UCharPredicate final {
  STACK_ALLOCATED();

 public:
  inline UCharPredicate(CharacterMatchFunctionPtr function)
      : function_(function) {}

  inline bool operator()(UChar ch) const { return function_(ch); }

 private:
  const CharacterMatchFunctionPtr function_;
};

class SpaceOrNewlinePredicate final {
  STACK_ALLOCATED();

 public:
  inline bool operator()(UChar ch) const {
    return unicode::IsSpaceOrNewline(ch);
  }
};

StringImpl::size_type StringImpl::LengthWithStrippedWhiteSpace() const {
  const auto [start, len] = VisitCharacters(*this, [](auto chars) {
    return internal::StrippedMatchedCharactersRange(chars,
                                                    SpaceOrNewlinePredicate());
  });
  return len;
}

scoped_refptr<StringImpl> StringImpl::StripWhiteSpace() {
  return StripMatchedCharacters(SpaceOrNewlinePredicate());
}

scoped_refptr<StringImpl> StringImpl::StripWhiteSpace(
    IsWhiteSpaceFunctionPtr is_white_space) {
  return StripMatchedCharacters(UCharPredicate(is_white_space));
}

template <typename CharType>
ALWAYS_INLINE scoped_refptr<StringImpl> StringImpl::RemoveCharacters(
    base::span<const CharType> characters,
    CharacterMatchFunctionPtr matcher) {
  // Assume the common case will not remove any characters
  size_t i = 0;
  while (i < characters.size() && !matcher(characters[i])) {
    ++i;
  }
  if (i == characters.size()) {
    return this;
  }

  StringBuffer<CharType> data(base::checked_cast<size_type>(characters.size()));
  auto to = data.Span();
  size_t outc = i;

  if (outc) {
    to.copy_prefix_from(characters.first(outc));
  }

  for (; i < characters.size(); ++i) {
    const CharType c = characters[i];
    if (matcher(c)) {
      continue;
    }
    to[outc++] = c;
  }

  data.Shrink(base::checked_cast<size_type>(outc));
  return data.Release();
}

scoped_refptr<StringImpl> StringImpl::RemoveCharacters(
    CharacterMatchFunctionPtr find_match) {
  if (Is8Bit())
    return RemoveCharacters(Span8(), find_match);
  return RemoveCharacters(Span16(), find_match);
}

scoped_refptr<StringImpl> StringImpl::Remove(size_type start,
                                             size_type length_to_remove) {
  if (length_to_remove <= 0)
    return this;
  if (start >= length_)
    return this;

  length_to_remove = std::min(length_ - start, length_to_remove);
  size_type removed_end = start + length_to_remove;

  return VisitCharacters(
      *this, [start, length_to_remove, removed_end](auto chars) {
        using CharType = decltype(chars)::value_type;
        StringBuffer<CharType> buffer(
            base::checked_cast<size_type>(chars.size() - length_to_remove));
        auto [before, after] = buffer.Span().split_at(start);
        CopyChars(before, chars.first(start));
        CopyChars(after, chars.subspan(removed_end));
        return buffer.Release();
      });
}

template <typename CharType, class UCharPredicate>
inline scoped_refptr<StringImpl> StringImpl::SimplifyMatchedCharactersToSpace(
    base::span<const CharType> from,
    UCharPredicate predicate,
    StripBehavior strip_behavior) {
  StringBuffer<CharType> data(length_);

  size_t outc = 0;
  bool changed_to_space = false;

  auto to = data.Span();

  if (strip_behavior == kStripExtraWhiteSpace) {
    size_t i = 0;
    while (true) {
      while (i < from.size() && predicate(from[i])) {
        if (from[i] != ' ') {
          changed_to_space = true;
        }
        ++i;
      }
      while (i < from.size() && !predicate(from[i])) {
        to[outc++] = from[i++];
      }
      if (i < from.size()) {
        to[outc++] = ' ';
      } else {
        break;
      }
    }

    if (outc > 0 && to[outc - 1] == ' ')
      --outc;
  } else {
    for (size_t i = 0; i < from.size(); ++i) {
      CharType c = from[i];
      if (predicate(c)) {
        if (c != ' ') {
          changed_to_space = true;
        }
        c = ' ';
      }
      to[outc++] = c;
    }
  }

  if (outc == from.size() && !changed_to_space) {
    return this;
  }

  data.Shrink(base::checked_cast<size_type>(outc));
  return data.Release();
}

scoped_refptr<StringImpl> StringImpl::SimplifyWhiteSpace(
    StripBehavior strip_behavior) {
  return VisitCharacters(*this, [&](auto chars) {
    return SimplifyMatchedCharactersToSpace(chars, SpaceOrNewlinePredicate(),
                                            strip_behavior);
  });
}

scoped_refptr<StringImpl> StringImpl::SimplifyWhiteSpace(
    IsWhiteSpaceFunctionPtr is_white_space,
    StripBehavior strip_behavior) {
  return VisitCharacters(*this, [&](auto chars) {
    return SimplifyMatchedCharactersToSpace(
        chars, UCharPredicate(is_white_space), strip_behavior);
  });
}

// Table is based on ftp://ftp.unicode.org/Public/UNIDATA/CaseFolding.txt
const std::array<UChar, 256> StringImpl::kLatin1CaseFoldTable = {
    0x0000, 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008,
    0x0009, 0x000a, 0x000b, 0x000c, 0x000d, 0x000e, 0x000f, 0x0010, 0x0011,
    0x0012, 0x0013, 0x0014, 0x0015, 0x0016, 0x0017, 0x0018, 0x0019, 0x001a,
    0x001b, 0x001c, 0x001d, 0x001e, 0x001f, 0x0020, 0x0021, 0x0022, 0x0023,
    0x0024, 0x0025, 0x0026, 0x0027, 0x0028, 0x0029, 0x002a, 0x002b, 0x002c,
    0x002d, 0x002e, 0x002f, 0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035,
    0x0036, 0x0037, 0x0038, 0x0039, 0x003a, 0x003b, 0x003c, 0x003d, 0x003e,
    0x003f, 0x0040, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,
    0x0068, 0x0069, 0x006a, 0x006b, 0x006c, 0x006d, 0x006e, 0x006f, 0x0070,
    0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077, 0x0078, 0x0079,
    0x007a, 0x005b, 0x005c, 0x005d, 0x005e, 0x005f, 0x0060, 0x0061, 0x0062,
    0x0063, 0x0064, 0x0065, 0x0066, 0x0067, 0x0068, 0x0069, 0x006a, 0x006b,
    0x006c, 0x006d, 0x006e, 0x006f, 0x0070, 0x0071, 0x0072, 0x0073, 0x0074,
    0x0075, 0x0076, 0x0077, 0x0078, 0x0079, 0x007a, 0x007b, 0x007c, 0x007d,
    0x007e, 0x007f, 0x0080, 0x0081, 0x0082, 0x0083, 0x0084, 0x0085, 0x0086,
    0x0087, 0x0088, 0x0089, 0x008a, 0x008b, 0x008c, 0x008d, 0x008e, 0x008f,
    0x0090, 0x0091, 0x0092, 0x0093, 0x0094, 0x0095, 0x0096, 0x0097, 0x0098,
    0x0099, 0x009a, 0x009b, 0x009c, 0x009d, 0x009e, 0x009f, 0x00a0, 0x00a1,
    0x00a2, 0x00a3, 0x00a4, 0x00a5, 0x00a6, 0x00a7, 0x00a8, 0x00a9, 0x00aa,
    0x00ab, 0x00ac, 0x00ad, 0x00ae, 0x00af, 0x00b0, 0x00b1, 0x00b2, 0x00b3,
    0x00b4, 0x03bc, 0x00b6, 0x00b7, 0x00b8, 0x00b9, 0x00ba, 0x00bb, 0x00bc,
    0x00bd, 0x00be, 0x00bf, 0x00e0, 0x00e1, 0x00e2, 0x00e3, 0x00e4, 0x00e5,
    0x00e6, 0x00e7, 0x00e8, 0x00e9, 0x00ea, 0x00eb, 0x00ec, 0x00ed, 0x00ee,
    0x00ef, 0x00f0, 0x00f1, 0x00f2, 0x00f3, 0x00f4, 0x00f5, 0x00f6, 0x00d7,
    0x00f8, 0x00f9, 0x00fa, 0x00fb, 0x00fc, 0x00fd, 0x00fe, 0x00df, 0x00e0,
    0x00e1, 0x00e2, 0x00e3, 0x00e4, 0x00e5, 0x00e6, 0x00e7, 0x00e8, 0x00e9,
    0x00ea, 0x00eb, 0x00ec, 0x00ed, 0x00ee, 0x00ef, 0x00f0, 0x00f1, 0x00f2,
    0x00f3, 0x00f4, 0x00f5, 0x00f6, 0x00f7, 0x00f8, 0x00f9, 0x00fa, 0x00fb,
    0x00fc, 0x00fd, 0x00fe, 0x00ff,
};

// The vectorized parts of StringImpl::CopyChars() and EqualIgnoringAsciiCase().
// They are here and not in the header because <hwy/highway.h> is expensive to
// include. See the comment at StringImpl::kMinLengthForSimd8.
#if HWY_TARGET != HWY_SCALAR

#if HWY_HAVE_CONSTEXPR_LANES

static_assert(
    StringImpl::kMinLengthForSimd8 ==
    hwy::HWY_NAMESPACE::Lanes(hwy::HWY_NAMESPACE::FixedTag<uint8_t, 16>()));
static_assert(
    StringImpl::kMinLengthForSimd16 ==
    hwy::HWY_NAMESPACE::Lanes(hwy::HWY_NAMESPACE::FixedTag<uint16_t, 8>()));

#endif

void StringImpl::CopyCharsSimd(base::span<UChar> destination,
                               base::span<const LChar> source) {
  namespace hw = hwy::HWY_NAMESPACE;

  constexpr hw::FixedTag<uint16_t, 8> d16;
  constexpr hw::FixedTag<uint8_t, 16> d8;
  HWY_LANES_CONSTEXPR size_t kLanes = hw::Lanes(d8);

  const size_t length = source.size();
  const LChar* src = source.data();
  UChar* dst = destination.data();

  // SAFETY: The SIMD code requires raw buffer access.
  UNSAFE_BUFFERS({
    size_t i = 0;
    if (length >= kLanes) {
      for (; i + kLanes <= length; i += kLanes) {
        const auto v8 = hw::LoadU(d8, src + i);
        const auto v16_low = hw::PromoteLowerTo(d16, v8);
        const auto v16_high = hw::PromoteUpperTo(d16, v8);
        hw::StoreU(v16_low, d16, reinterpret_cast<uint16_t*>(dst + i));
        hw::StoreU(v16_high, d16,
                   reinterpret_cast<uint16_t*>(dst + i + hw::Lanes(d16)));
      }
    }

    for (; i < length; ++i) {
      dst[i] = src[i];
    }
  });
}

bool EqualIgnoringAsciiCaseSimd(base::span<const LChar> a,
                                base::span<const LChar> b) {
  namespace hw = hwy::HWY_NAMESPACE;
  constexpr hw::FixedTag<uint8_t, 16> d;
  HWY_LANES_CONSTEXPR size_t kLanes = hw::Lanes(d);

  // SAFETY: The SIMD code requires raw buffer access.
  UNSAFE_BUFFERS({
    size_t i = 0;
    if (a.size() >= kLanes) {
      const auto upper_a = hw::Set(d, 'A');
      const auto upper_z = hw::Set(d, 'Z');
      const auto case_bit = hw::Set(d, 0x20);
      for (; i + kLanes <= a.size(); i += kLanes) {
        auto va = hw::LoadU(d, reinterpret_cast<const uint8_t*>(a.data() + i));
        auto vb = hw::LoadU(d, reinterpret_cast<const uint8_t*>(b.data() + i));
        auto is_upper_a = hw::And(hw::Ge(va, upper_a), hw::Le(va, upper_z));
        va = hw::IfThenElse(is_upper_a, hw::Or(va, case_bit), va);
        auto is_upper_b = hw::And(hw::Ge(vb, upper_a), hw::Le(vb, upper_z));
        vb = hw::IfThenElse(is_upper_b, hw::Or(vb, case_bit), vb);
        if (!hw::AllTrue(d, hw::Eq(va, vb))) {
          return false;
        }
      }
    }
    for (; i < a.size(); ++i) {
      if (ToAsciiLower(a.data()[i]) != ToAsciiLower(b.data()[i])) {
        return false;
      }
    }
  });
  return true;
}

bool EqualIgnoringAsciiCaseSimd(base::span<const UChar> a,
                                base::span<const LChar> b) {
  namespace hw = hwy::HWY_NAMESPACE;
  constexpr hw::FixedTag<uint16_t, 8> d16;
  constexpr hw::FixedTag<uint8_t, 8> d8;
  HWY_LANES_CONSTEXPR size_t kLanes = hw::Lanes(d16);

  // SAFETY: The SIMD code requires raw buffer access.
  UNSAFE_BUFFERS({
    size_t i = 0;
    if (a.size() >= kLanes) {
      const auto upper_a = hw::Set(d16, 'A');
      const auto upper_z = hw::Set(d16, 'Z');
      const auto case_bit = hw::Set(d16, 0x20);
      for (; i + kLanes <= a.size(); i += kLanes) {
        auto va =
            hw::LoadU(d16, reinterpret_cast<const uint16_t*>(a.data() + i));
        auto vb_8 =
            hw::LoadU(d8, reinterpret_cast<const uint8_t*>(b.data() + i));
        auto vb = hw::PromoteTo(d16, vb_8);
        auto is_upper_a = hw::And(hw::Ge(va, upper_a), hw::Le(va, upper_z));
        va = hw::IfThenElse(is_upper_a, hw::Or(va, case_bit), va);
        auto is_upper_b = hw::And(hw::Ge(vb, upper_a), hw::Le(vb, upper_z));
        vb = hw::IfThenElse(is_upper_b, hw::Or(vb, case_bit), vb);
        if (!hw::AllTrue(d16, hw::Eq(va, vb))) {
          return false;
        }
      }
    }
    for (; i < a.size(); ++i) {
      if (ToAsciiLower(a.data()[i]) != ToAsciiLower(b.data()[i])) {
        return false;
      }
    }
  });
  return true;
}

bool EqualIgnoringAsciiCaseSimd(base::span<const UChar> a,
                                base::span<const UChar> b) {
  namespace hw = hwy::HWY_NAMESPACE;
  constexpr hw::FixedTag<uint16_t, 8> d;
  HWY_LANES_CONSTEXPR size_t kLanes = hw::Lanes(d);

  // SAFETY: The SIMD code requires raw buffer access.
  UNSAFE_BUFFERS({
    size_t i = 0;
    if (a.size() >= kLanes) {
      const auto upper_a = hw::Set(d, 'A');
      const auto upper_z = hw::Set(d, 'Z');
      const auto case_bit = hw::Set(d, 0x20);
      for (; i + kLanes <= a.size(); i += kLanes) {
        auto va = hw::LoadU(d, reinterpret_cast<const uint16_t*>(a.data() + i));
        auto vb = hw::LoadU(d, reinterpret_cast<const uint16_t*>(b.data() + i));
        auto is_upper_a = hw::And(hw::Ge(va, upper_a), hw::Le(va, upper_z));
        va = hw::IfThenElse(is_upper_a, hw::Or(va, case_bit), va);
        auto is_upper_b = hw::And(hw::Ge(vb, upper_a), hw::Le(vb, upper_z));
        vb = hw::IfThenElse(is_upper_b, hw::Or(vb, case_bit), vb);
        if (!hw::AllTrue(d, hw::Eq(va, vb))) {
          return false;
        }
      }
    }
    for (; i < a.size(); ++i) {
      if (ToAsciiLower(a.data()[i]) != ToAsciiLower(b.data()[i])) {
        return false;
      }
    }
  });
  return true;
}

#else  // HWY_TARGET != HWY_SCALAR

void StringImpl::CopyCharsSimd(base::span<UChar> destination,
                               base::span<const LChar> source) {
  const LChar* src = source.data();
  UChar* dst = destination.data();
  // SAFETY: The caller checked that both spans have the same size.
  UNSAFE_BUFFERS({
    for (size_t i = 0; i < source.size(); ++i) {
      dst[i] = src[i];
    }
  });
}

bool EqualIgnoringAsciiCaseSimd(base::span<const LChar> a,
                                base::span<const LChar> b) {
  return EqualIgnoringAsciiCase<LChar, LChar>(a, b);
}

bool EqualIgnoringAsciiCaseSimd(base::span<const UChar> a,
                                base::span<const LChar> b) {
  return EqualIgnoringAsciiCase<UChar, LChar>(a, b);
}

bool EqualIgnoringAsciiCaseSimd(base::span<const UChar> a,
                                base::span<const UChar> b) {
  return EqualIgnoringAsciiCase<UChar, UChar>(a, b);
}

#endif  // HWY_TARGET != HWY_SCALAR

bool DeprecatedEqualIgnoringCase(base::span<const LChar> a,
                                 base::span<const LChar> b) {
  CHECK_EQ(a.size(), b.size());
  size_t length = b.size();
  DCHECK_GE(length, 0u);
  const LChar* a_data = a.data();
  const LChar* b_data = b.data();
  if (a_data == b_data) {
    return true;
  }
  while (length--) {
    // SAFETY: The above `CHECK_EQ()` and `while (length--)` guarantees that
    // `a_data` moves inside `a`, and `b_data` moves inside `b`.
    if (UNSAFE_BUFFERS(StringImpl::kLatin1CaseFoldTable[*a_data++] !=
                       StringImpl::kLatin1CaseFoldTable[*b_data++])) {
      return false;
    }
  }
  return true;
}

bool DeprecatedEqualIgnoringCase(base::span<const UChar> a,
                                 base::span<const UChar> b) {
  CHECK_EQ(a.size(), b.size());
  size_t length = b.size();
  DCHECK_GE(length, 0u);
  if (a.data() == b.data()) {
    return true;
  }
  if ((HasUnpairedSurrogate(a) || HasUnpairedSurrogate(b)) &&
      base::FeatureList::IsEnabled(
          kDeprecatedEqualIgnoringCaseAvoidUnpairedSurrogate)) {
    return a == b;
  }
  return !unicode::Umemcasecmp(a.data(), b.data(),
                               base::checked_cast<int>(length));
}

bool DeprecatedEqualIgnoringCase(base::span<const UChar> a,
                                 base::span<const LChar> b) {
  CHECK_EQ(a.size(), b.size());
  const UChar* a_data = a.data();
  const LChar* b_data = b.data();
  size_t length = b.size();
  while (length--) {
    // SAFETY: The above `CHECK_EQ()` and `while (length--)` guarantees that
    // `a_data` moves inside `a`, and `b_data` moves inside `b`.
    if (UNSAFE_BUFFERS(unicode::FoldCase(*a_data++) !=
                       StringImpl::kLatin1CaseFoldTable[*b_data++])) {
      return false;
    }
  }
  return true;
}

StringImpl::size_type StringImpl::Find(CharacterMatchFunctionPtr match_function,
                                       size_type start) const {
  if (Is8Bit())
    return blink::Find(Span8(), match_function, start);
  return blink::Find(Span16(), match_function, start);
}

StringImpl::size_type StringImpl::Find(
    base::RepeatingCallback<bool(UChar)> match_callback,
    size_type index) const {
  return VisitCharacters(*this, [&](auto chars) -> size_type {
    while (index < chars.size()) {
      if (match_callback.Run(chars[index])) {
        return index;
      }
      ++index;
    }
    return npos;
  });
}

StringImpl::size_type StringImpl::Find(const StringView& match_string,
                                       size_type index) const {
  return internal::Find(*this, match_string, index);
}

template <typename SearchCharacterType, typename MatchCharacterType>
ALWAYS_INLINE static wtf_size_t FindIgnoringCaseInternal(
    base::span<const SearchCharacterType> search,
    base::span<const MatchCharacterType> match,
    wtf_size_t index) {
  // delta is the number of additional times to test; delta == 0 means test only
  // once.
  wtf_size_t delta =
      base::checked_cast<wtf_size_t>(search.size() - match.size());

  wtf_size_t i = 0;
  const SearchCharacterType* search_data = search.data();
  // Keep looping until we match.
  // SAFETY: The `i == delta` check below guarantees the span is in `search`.
  while (!DeprecatedEqualIgnoringCase(
      UNSAFE_BUFFERS(
          base::span(search_data + i, search_data + i + match.size())),
      match)) {
    if (i == delta)
      return kNotFound;
    ++i;
  }
  return index + i;
}

StringImpl::size_type StringImpl::DeprecatedFindIgnoringCase(
    const StringView& match_string,
    size_type index) const {
  if (match_string.IsNull()) [[unlikely]] {
    return npos;
  }

  size_type match_length = match_string.length();
  if (!match_length)
    return std::min(index, length());

  // Check index & matchLength are in range.
  if (index > length())
    return npos;
  size_type search_length = length() - index;
  if (match_length > search_length)
    return npos;

  return VisitCharacters(*this, [&](auto chars) {
    auto split_chars = chars.subspan(index);
    return match_string.Is8Bit()
               ? FindIgnoringCaseInternal(split_chars, match_string.Span8(),
                                          index)
               : FindIgnoringCaseInternal(split_chars, match_string.Span16(),
                                          index);
  });
}

template <typename SearchCharacterType, typename MatchCharacterType>
ALWAYS_INLINE static wtf_size_t FindIgnoringAsciiCaseInternal(
    base::span<const SearchCharacterType> search,
    base::span<const MatchCharacterType> match,
    wtf_size_t index) {
  // delta is the number of additional times to test; delta == 0 means test only
  // once.
  wtf_size_t delta =
      base::checked_cast<wtf_size_t>(search.size() - match.size());

  wtf_size_t i = 0;
  const SearchCharacterType* search_data = search.data();
  // Keep looping until we match.
  // SAFETY: The `i == delta` check below guarantees the span is in `search`.
  while (!EqualIgnoringAsciiCase(
      UNSAFE_BUFFERS(
          base::span(search_data + i, search_data + i + match.size())),
      match)) {
    if (i == delta)
      return kNotFound;
    ++i;
  }
  return index + i;
}

StringImpl::size_type StringImpl::FindIgnoringAsciiCase(
    const StringView& match_string,
    size_type index) const {
  if (match_string.IsNull()) [[unlikely]] {
    return npos;
  }

  size_type match_length = match_string.length();
  if (!match_length)
    return std::min(index, length());

  // Check index & matchLength are in range.
  if (index > length())
    return npos;
  size_type search_length = length() - index;
  if (match_length > search_length)
    return npos;

  return VisitCharacters(*this, [&](auto chars) {
    auto sub_span = chars.subspan(index);
    return match_string.Is8Bit() ? FindIgnoringAsciiCaseInternal(
                                       sub_span, match_string.Span8(), index)
                                 : FindIgnoringAsciiCaseInternal(
                                       sub_span, match_string.Span16(), index);
  });
}

StringImpl::size_type StringImpl::ReverseFind(UChar c, size_type index) const {
  if (Is8Bit())
    return internal::ReverseFind(Span8(), c, index);
  return internal::ReverseFind(Span16(), c, index);
}

StringImpl::size_type StringImpl::ReverseFind(const StringView& match_string,
                                              size_type index) const {
  if (match_string.IsNull()) [[unlikely]] {
    return npos;
  }

  size_type match_length = match_string.length();
  size_type our_length = length();
  if (!match_length)
    return std::min(index, our_length);

  // Optimization 1: fast case for strings of length 1.
  // SAFETY: length of one implies first element is valid.
  if (match_length == 1) {
    if (Is8Bit()) {
      return internal::ReverseFind(Span8(), UNSAFE_BUFFERS(match_string[0]),
                                   index);
    }
    return internal::ReverseFind(Span16(), UNSAFE_BUFFERS(match_string[0]),
                                 index);
  }

  // Check index & matchLength are in range.
  if (match_length > our_length)
    return npos;

  if (Is8Bit()) {
    if (match_string.Is8Bit())
      return internal::ReverseFind(Span8(), match_string.Span8(), index);
    return internal::ReverseFind(Span8(), match_string.Span16(), index);
  }
  if (match_string.Is8Bit())
    return internal::ReverseFind(Span16(), match_string.Span8(), index);
  return internal::ReverseFind(Span16(), match_string.Span16(), index);
}

bool StringImpl::StartsWith(UChar character) const {
  // SAFETY: Non-zero length checked before access.
  return length_ && UNSAFE_BUFFERS((*this)[0]) == character;
}

bool StringImpl::StartsWith(const StringView& prefix) const {
  if (prefix.length() > length())
    return false;
  if (Is8Bit()) {
    auto span = Span8().first(prefix.length());
    return prefix.Is8Bit() ? span == prefix.Span8() : span == prefix.Span16();
  }
  auto span = Span16().first(prefix.length());
  return prefix.Is8Bit() ? span == prefix.Span8() : span == prefix.Span16();
}

bool StringImpl::DeprecatedStartsWithIgnoringCase(
    const StringView& prefix) const {
  if (prefix.length() > length())
    return false;
  return VisitCharacters(*this, [&prefix](auto chars) {
    auto split_chars = chars.first(prefix.length());
    return prefix.Is8Bit()
               ? DeprecatedEqualIgnoringCase(split_chars, prefix.Span8())
               : DeprecatedEqualIgnoringCase(split_chars, prefix.Span16());
  });
}

bool StringImpl::StartsWithIgnoringCaseAndAccents(
    const StringView& prefix) const {
  std::u16string s = ToU16String();
  std::u16string p = blink::ToU16String(prefix);
  size_t match_index = 1U;

  if (base::i18n::StringSearchIgnoringCaseAndAccents(
          p, s, &match_index,
          /*match_length=*/nullptr)) {
    return match_index == 0U;
  }

  return false;
}

std::u16string StringImpl::ToU16String() const {
  return blink::ToU16String(StringView(*this));
}

bool StringImpl::StartsWithIgnoringAsciiCase(const StringView& prefix) const {
  if (prefix.length() > length())
    return false;
  return VisitCharacters(*this, [&prefix](auto chars) {
    auto sub_span = chars.first(prefix.length());
    return prefix.Is8Bit() ? EqualIgnoringAsciiCase(sub_span, prefix.Span8())
                           : EqualIgnoringAsciiCase(sub_span, prefix.Span16());
  });
}

bool StringImpl::EndsWith(UChar character) const {
  // SAFETY: Non-zero length checked before access.
  return length_ && UNSAFE_BUFFERS((*this)[length_ - 1]) == character;
}

bool StringImpl::EndsWith(const StringView& suffix) const {
  if (suffix.length() > length())
    return false;
  if (Is8Bit()) {
    auto span = Span8().last(suffix.length());
    return suffix.Is8Bit() ? span == suffix.Span8() : span == suffix.Span16();
  }
  auto span = Span16().last(suffix.length());
  return suffix.Is8Bit() ? span == suffix.Span8() : span == suffix.Span16();
}

bool StringImpl::DeprecatedEndsWithIgnoringCase(
    const StringView& suffix) const {
  if (suffix.length() > length())
    return false;
  size_type start_offset = length() - suffix.length();
  return VisitCharacters(*this, [&](auto chars) {
    auto split_chars = chars.subspan(start_offset);
    return suffix.Is8Bit()
               ? DeprecatedEqualIgnoringCase(split_chars, suffix.Span8())
               : DeprecatedEqualIgnoringCase(split_chars, suffix.Span16());
  });
}

bool StringImpl::EndsWithIgnoringAsciiCase(const StringView& suffix) const {
  if (suffix.length() > length())
    return false;
  size_type start_offset = length() - suffix.length();
  return VisitCharacters(*this, [&](auto chars) {
    auto sub_span = chars.subspan(start_offset);
    return suffix.Is8Bit() ? EqualIgnoringAsciiCase(sub_span, suffix.Span8())
                           : EqualIgnoringAsciiCase(sub_span, suffix.Span16());
  });
}

scoped_refptr<StringImpl> StringImpl::Replace(UChar old_c, UChar new_c) {
  if (old_c == new_c)
    return this;

  if (Find(old_c) == npos) {
    return this;
  }

  if (Is8Bit()) {
    if (new_c <= 0xff) {
      base::span<LChar> data8;
      scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data8);
      CopyAndReplace(data8, Span8(), static_cast<LChar>(old_c),
                     static_cast<LChar>(new_c));
      return new_impl;
    }

    // There is the possibility we need to up convert from 8 to 16 bit,
    // create a 16 bit string for the result.
    base::span<UChar> data16;
    scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data16);
    CopyAndReplace(data16, Span8(), old_c, new_c);
    return new_impl;
  }

  base::span<UChar> data16;
  scoped_refptr<StringImpl> new_impl = CreateUninitialized(length_, data16);
  CopyAndReplace(data16, Span16(), old_c, new_c);
  return new_impl;
}

// TODO(esprehn): Passing a null replacement is the same as empty string for
// this method but all others treat null as a no-op. We should choose one
// behavior.
scoped_refptr<StringImpl> StringImpl::Replace(size_type position,
                                              size_type length_to_replace,
                                              const StringView& string) {
  position = std::min(position, length());
  length_to_replace = std::min(length_to_replace, length() - position);
  if (!length_to_replace && string.empty()) {
    return this;
  }

  const size_type new_length = ComputeSizeAfterReplacement(
      length(), 1, length_to_replace, string.length());

  if (Is8Bit() && (string.IsNull() || string.Is8Bit())) {
    const base::span<const LChar> source8 = Span8();
    base::span<LChar> data8;
    scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_length, data8);

    data8.take_first(position).copy_from(source8.first(position));
    auto data8_replaced = data8.take_first(string.length());
    if (!string.IsNull()) {
      data8_replaced.copy_from(string.Span8());
    }
    data8.copy_from(source8.subspan(position + length_to_replace));
    return new_impl;
  }

  base::span<UChar> data16;
  scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_length, data16);

  CopyStringFragment(StringView(*this, 0, position),
                     data16.take_first(position));
  auto data16_replaced = data16.take_first(string.length());
  if (!string.IsNull()) {
    CopyStringFragment(string, data16_replaced);
  }
  CopyStringFragment(StringView(*this, position + length_to_replace), data16);
  return new_impl;
}

scoped_refptr<StringImpl> StringImpl::Replace(UChar pattern,
                                              const StringView& replacement) {
  if (replacement.IsNull())
    return this;

  // Count the matches.
  size_type match_count = 0;
  size_type search_index = 0;
  while ((search_index = Find(pattern, search_index)) != npos) {
    ++match_count;
    ++search_index;
  }

  // If we have 0 matches then we don't have to do any more work.
  if (!match_count) {
    return this;
  }

  // Construct the new data.
  const size_type new_size = ComputeSizeAfterReplacement(
      length_, match_count, 1, replacement.length());

  if (Is8Bit() && replacement.Is8Bit()) {
    base::span<LChar> data;
    scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_size, data);
    DoReplace(Span8(), pattern, replacement.Span8(), data);
    return new_impl;
  }

  base::span<UChar> data;
  scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_size, data);
  if (replacement.Is8Bit()) {
    DoReplace(Span16(), pattern, replacement.Span8(), data);
  } else {
    if (Is8Bit()) {
      DoReplace(Span8(), pattern, replacement.Span16(), data);
    } else {
      DoReplace(Span16(), pattern, replacement.Span16(), data);
    }
  }
  return new_impl;
}

template <typename DestCharType,
          typename SrcCharType,
          typename ReplacementCharType>
void StringImpl::DoReplace(base::span<const SrcCharType> src,
                           UChar pattern,
                           base::span<const ReplacementCharType> replacement,
                           base::span<DestCharType> dest) const {
  size_type src_segment_end;
  size_type src_segment_start = 0;
  while ((src_segment_end = Find(pattern, src_segment_start)) != npos) {
    auto src_before =
        src.subspan(src_segment_start, src_segment_end - src_segment_start);

    CopyChars(dest.take_first(src_before.size()), src_before);
    CopyChars(dest.take_first(replacement.size()), replacement);

    src_segment_start = src_segment_end + 1;
  }

  CopyChars(dest, src.subspan(src_segment_start));
}

scoped_refptr<StringImpl> StringImpl::Replace(const StringView& pattern,
                                              const StringView& replacement) {
  if (pattern.IsNull() || replacement.IsNull())
    return this;

  if (pattern.empty()) {
    return this;
  }

  // Count the matches.
  size_type match_count = 0;
  size_type search_index = 0;
  while ((search_index = Find(pattern, search_index)) != npos) {
    ++match_count;
    search_index += pattern.length();
  }

  // If we have 0 matches, we don't have to do any more work
  if (!match_count)
    return this;

  // Construct the new data.
  const size_type new_size = ComputeSizeAfterReplacement(
      length_, match_count, pattern.length(), replacement.length());

  // There are 4 cases:
  // 1. This and replacement are both 8 bit.
  // 2. This and replacement are both 16 bit.
  // 3. This is 8 bit and replacement is 16 bit.
  // 4. This is 16 bit and replacement is 8 bit.
  if (Is8Bit() && replacement.Is8Bit()) {
    // Case 1
    base::span<LChar> data;
    scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_size, data);
    DoReplace(pattern, replacement, data);
    return new_impl;
  }

  // Case 2, 3 and 4
  base::span<UChar> data;
  scoped_refptr<StringImpl> new_impl = CreateUninitialized(new_size, data);
  DoReplace(pattern, replacement, data);
  return new_impl;
}

template <typename DestCharType>
void StringImpl::DoReplace(const StringView& pattern,
                           const StringView& replacement,
                           base::span<DestCharType> dest) const {
  size_type src_segment_end;
  size_type src_segment_start = 0;
  while ((src_segment_end = Find(pattern, src_segment_start)) != npos) {
    const StringView source_before(*this, src_segment_start,
                                   src_segment_end - src_segment_start);

    CopyStringFragment(source_before, dest.take_first(source_before.length()));
    CopyStringFragment(replacement, dest.take_first(replacement.length()));

    src_segment_start = src_segment_end + pattern.length();
  }

  CopyStringFragment(StringView(*this, src_segment_start), dest);
}

scoped_refptr<StringImpl> StringImpl::UpconvertedString() {
  if (Is8Bit())
    return String::Make16BitFrom8BitSource(Span8()).ReleaseImpl();
  return this;
}

static inline bool StringImplContentEqual(const StringImpl* a,
                                          const StringImpl* b) {
  wtf_size_t a_length = a->length();
  wtf_size_t b_length = b->length();
  if (a_length != b_length)
    return false;

  if (!a_length)
    return true;

  return VisitCharacters(*a, [b](auto chars) {
    return b->Is8Bit() ? chars == b->Span8() : chars == b->Span16();
  });
}

bool Equal(const StringImpl* a, const StringImpl* b) {
  if (a == b)
    return true;
  if (!a || !b)
    return false;
  if (a->IsAtomic() && b->IsAtomic())
    return false;

  return StringImplContentEqual(a, b);
}

template <typename CharType>
inline bool EqualInternal(const StringImpl* a, base::span<const CharType> b) {
  if (!a)
    return !b.data();
  if (!b.data()) {
    return false;
  }

  if (a->length() != b.size()) {
    return false;
  }
  return a->Is8Bit() ? a->Span8() == b : a->Span16() == b;
}

bool Equal(const StringImpl* a, base::span<const LChar> b) {
  return EqualInternal(a, b);
}

bool Equal(const StringImpl* a, base::span<const UChar> b) {
  return EqualInternal(a, b);
}

// SAFETY: Safe only when latin1 is null-terminated cstring.
template <typename StringType>
UNSAFE_BUFFER_USAGE bool EqualToCString(const StringType* a, const LChar* b) {
  DCHECK(b);
  return VisitCharacters(*a, [b](auto chars) {
    for (wtf_size_t i = 0; auto ac : chars) {
      LChar bc = b[i++];
      if (!bc || ac != bc) {
        return false;
      }
    }
    return !b[chars.size()];
  });
}

// SAFETY: Safe only when latin1 is null-terminated cstring.
UNSAFE_BUFFER_USAGE bool EqualToCString(const StringImpl* a,
                                        const char* latin1) {
  if (!a) {
    return !latin1;
  }
  return EqualToCString(a, reinterpret_cast<const LChar*>(latin1));
}

// SAFETY: Safe only when latin1 is null-terminated cstring.
UNSAFE_BUFFER_USAGE bool EqualToCString(const StringView& a,
                                        const char* latin1) {
  return EqualToCString(&a, reinterpret_cast<const LChar*>(latin1));
}

bool EqualNonNull(const StringImpl* a, const StringImpl* b) {
  DCHECK(a);
  DCHECK(b);
  if (a == b)
    return true;

  return StringImplContentEqual(a, b);
}

bool EqualIgnoringNullity(StringImpl* a, StringImpl* b) {
  if (!a && b && !b->length())
    return true;
  if (!b && a && !a->length())
    return true;
  return Equal(a, b);
}

}  // namespace blink
