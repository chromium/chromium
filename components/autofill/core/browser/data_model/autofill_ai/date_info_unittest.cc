// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/autofill_ai/date_info.h"

#include <string>

#include "base/i18n/language_tag.h"
#include "components/autofill/core/browser/data_model/data_model_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

// Tests setting the date incrementally.
TEST(DateInfo, SetDateIncrementally) {
  DateInfo info;
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"");

  info.SetDate(u"12/2022", u"MM/YYYY");
  EXPECT_EQ(info.GetDate(u"YYYY-MM"), u"2022-12");
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"");  // Because `info` has no day.

  info.SetDate(u"16", u"DD");
  EXPECT_EQ(info.GetDate(u""), u"");
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"2022-12-16");
}

// Tests setting the date incrementally.
TEST(DateInfo, SetDateOrReset) {
  DateInfo info;
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"");

  info.SetDate(u"16/12/2022", u"DD/MM/YYYY");
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"2022-12-16");

  info.SetDate(u"foobar", u"DD/MM/YYYY");
  EXPECT_EQ(info.GetDate(u""), u"");
}

// Tests that GetDate() returns an empty string for invalid date formats.
TEST(DateInfo, InvalidDateFormatReturnsEmpty) {
  DateInfo info;
  info.SetDate(u"16/12/2022", u"DD/MM/YYYY");
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"2022-12-16");

  EXPECT_EQ(info.GetDate(u""), u"");
  EXPECT_EQ(info.GetDate(u"-4"), u"");
  EXPECT_EQ(info.GetDate(u"N"), u"");
  EXPECT_EQ(info.GetDate(u"invalid"), u"");
  EXPECT_EQ(info.GetDate(u"YYYY/MM-DD"), u"");
}

// Tests that GetIcuDate() returns an empty string if the date is not fully
// set.
TEST(DateInfo, GetIcuDate_IncrementalSet) {
  DateInfo info;
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"");

  info.SetDate(u"12/2022", u"MM/YYYY");
  EXPECT_EQ(info.GetIcuDate(base::i18n::GetKnownLanguageTag("en-US")), u"");

  info.SetDate(u"16", u"DD");
  EXPECT_EQ(info.GetIcuDate(base::i18n::GetKnownLanguageTag("en-US")),
            u"Dec 16");
}

// Tests that GetIcuDate() returns the localized date.
TEST(DateInfo, GetIcuDate_LocalizedOutput) {
  DateInfo info;
  info.SetDate(u"16/12/2022", u"DD/MM/YYYY");
  EXPECT_EQ(info.GetDate(u"YYYY-MM-DD"), u"2022-12-16");

  EXPECT_EQ(info.GetIcuDate(base::i18n::GetKnownLanguageTag("en-US")),
            u"Dec 16");
  EXPECT_EQ(info.GetIcuDate(base::i18n::GetKnownLanguageTag("pl-PL")),
            u"16 gru");
  EXPECT_EQ(info.GetIcuDate(base::i18n::GetKnownLanguageTag("de-DE")),
            u"16. Dez.");
}

}  // namespace
}  // namespace autofill
