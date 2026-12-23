// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/win/scoped_hstring.h"

#include <winstring.h>

#include <string>
#include <string_view>

#include "base/strings/utf_string_conversions.h"
#include "base/win/hstring_reference.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base::win {

namespace {

constexpr wchar_t kTestString1[] = L"123";
constexpr wchar_t kTestString2[] = L"456789";

}  // namespace

TEST(ScopedHStringTest, Init) {
  ScopedHString hstring = ScopedHString::Create(kTestString1);
  std::string buffer = hstring.GetAsUTF8();
  EXPECT_EQ(kTestString1, UTF8ToWide(buffer));
  std::wstring_view contents = hstring.Get();
  EXPECT_EQ(kTestString1, contents);

  hstring.reset();
  EXPECT_TRUE(hstring == nullptr);
  EXPECT_EQ(nullptr, hstring.get());

  hstring = ScopedHString::Create(kTestString2);

  buffer = hstring.GetAsUTF8();
  EXPECT_EQ(kTestString2, UTF8ToWide(buffer));
  contents = hstring.Get();
  EXPECT_EQ(kTestString2, contents);
}

TEST(ScopedHStringTest, HStringToViewNull) {
  EXPECT_TRUE(HStringToView(nullptr).empty());
}

TEST(ScopedHStringTest, HStringToViewEmpty) {
  ScopedHString empty_hstring = ScopedHString::Create(L"");
  EXPECT_TRUE(HStringToView(empty_hstring.get()).empty());
}

TEST(ScopedHStringTest, HStringToViewScopedHString) {
  ScopedHString hstring = ScopedHString::Create(kTestString1);
  EXPECT_EQ(HStringToView(hstring.get()), kTestString1);
}

TEST(ScopedHStringTest, HStringToViewEmbeddedNull) {
  constexpr std::wstring_view kEmbeddedNull(L"a\0b", 3);
  ScopedHString hstring = ScopedHString::Create(kEmbeddedNull);
  EXPECT_EQ(HStringToView(hstring.get()), kEmbeddedNull);
}

TEST(ScopedHStringTest, HStringToViewHStringReference) {
  const HStringReference hstring_ref(kTestString2);
  std::wstring_view ref_view = HStringToView(hstring_ref.Get());
  EXPECT_EQ(ref_view, kTestString2);
  // Pointer compare: a fast-pass HSTRING points at the source buffer, so the
  // view must not copy.
  EXPECT_EQ(ref_view.data(), kTestString2);
}

}  // namespace base::win
