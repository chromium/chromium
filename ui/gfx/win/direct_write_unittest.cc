// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/win/direct_write.h"

#include <optional>

#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "testing/gtest/include/gtest/gtest.h"

TEST(DirectWrite, RetrieveLocalizedFontName) {
  // Retrieve the en-US localized names.
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName(
                "MS Gothic", base::i18n::GetKnownLanguageTag("en-US")),
            "MS Gothic");
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName(
                "Malgun Gothic", base::i18n::GetKnownLanguageTag("en-US")),
            "Malgun Gothic");

  // Retrieve the localized names.
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName(
                "MS Gothic", base::i18n::GetKnownLanguageTag("ja-JP")),
            "ＭＳ ゴシック");
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName(
                "Malgun Gothic", base::i18n::GetKnownLanguageTag("ko-KR")),
            "맑은 고딕");

  // Retrieve the default font name.
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName("ＭＳ ゴシック", std::nullopt),
            "MS Gothic");
  EXPECT_EQ(gfx::win::RetrieveLocalizedFontName("맑은 고딕", std::nullopt),
            "Malgun Gothic");
}
