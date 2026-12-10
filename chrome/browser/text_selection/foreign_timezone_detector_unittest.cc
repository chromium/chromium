// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/foreign_timezone_detector.h"

#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/simple_test_clock.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace text_selection {
namespace {

using ::testing::IsEmpty;

struct TimezoneTestCase {
  std::u16string input;
  std::u16string expected_match;
  ForeignTimezoneData expected_payload;
};

base::Time MakeUtcTime(int year, int month, int day, int hour, int minute = 0) {
  base::Time::Exploded exploded = {};
  exploded.year = year;
  exploded.month = month;
  exploded.day_of_month = day;
  exploded.hour = hour;
  exploded.minute = minute;
  base::Time time;
  CHECK(base::Time::FromUTCExploded(exploded, &time));
  return time;
}

std::u16string_view MatchedSlice(std::u16string_view input,
                                 const DetectedSpan& span) {
  return input.substr(span.utf16_range.start(), span.utf16_range.length());
}

std::vector<DetectedSpan> DetectTimezones(
    ForeignTimezoneDetector& detector,
    std::u16string_view text,
    const base::flat_set<SelectionCategory>& eligible_categories = {
        SelectionCategory::kForeignTimezone}) {
  bool callback_invoked = false;
  std::vector<DetectedSpan> results;
  detector.Detect(
      text, eligible_categories, /*default_region_code=*/"",
      base::BindLambdaForTesting([&](std::vector<DetectedSpan> spans) {
        callback_invoked = true;
        results = std::move(spans);
      }));
  EXPECT_TRUE(callback_invoked);
  return results;
}

void ExpectForeignTimezone(const DetectedSpan& span,
                           const ForeignTimezoneData& expected) {
  EXPECT_EQ(span.category(), SelectionCategory::kForeignTimezone);
  const auto* tz_data = std::get_if<ForeignTimezoneData>(&span.payload);
  ASSERT_NE(tz_data, nullptr);
  EXPECT_EQ(*tz_data, expected);
}

TEST(ForeignTimezoneDetectorTest, ConvertsNamedZonesAndHandlesDst) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  base::SimpleTestClock clock;
  ForeignTimezoneDetector detector(&clock);

  // 2026-01-16 02:00 UTC is still 2026-01-15 18:00 PST in America/Los_Angeles,
  // verifying that local calendar date (not UTC date) anchors the result.
  clock.SetNow(MakeUtcTime(2026, 1, 16, 2));
  const TimezoneTestCase winter_cases[] = {
      {u"Call at 3:00 PM CET today", u"3:00 PM CET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"3:00 PM CET: Standup", u"3:00 PM CET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"15:00 UTC: Maintenance", u"15:00 UTC",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 15), 0}},
      {u"Join at 3pm cet.", u"3pm cet",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"Sync at 3:30 p.m. ET", u"3:30 p.m. ET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 20, 30), 0}},
      {u"Starts 12:00 AM GMT", u"12:00 AM GMT",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 0), -1}},
      {u"Lunch 12:15 PM UTC", u"12:15 PM UTC",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 12, 15), 0}},
      {u"Standup 10am JST", u"10am JST",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 1), -1}},
      {u"Late 00:30 JST", u"00:30 JST",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 14, 15, 30), -1}},
      {u"Night 23:30 EST", u"23:30 EST",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 16, 4, 30), 0}},
      {u"Briefing 9:00 a.m. AEST", u"9:00 a.m. AEST",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 14, 23), -1}},
      {u"NBSP 15:00\u00A0CET", u"15:00\u00A0CET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"Narrow 3\u202Fpm CET", u"3\u202Fpm CET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"Tab 15:00\tCET", u"15:00\tCET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"Thin 3\u2009pm CET", u"3\u2009pm CET",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
  };
  for (const auto& tc : winter_cases) {
    SCOPED_TRACE(base::UTF16ToUTF8(tc.input));
    const std::vector<DetectedSpan> spans = DetectTimezones(detector, tc.input);
    ASSERT_EQ(spans.size(), 1u);
    EXPECT_EQ(MatchedSlice(tc.input, spans[0]), tc.expected_match);
    ExpectForeignTimezone(spans[0], tc.expected_payload);
  }

  // Summer (PDT = UTC-7): 2026-07-15. Generic "ET" resolves to EDT (UTC-4),
  // "PT" and "PDT" match local PDT and are skipped, while fixed "PST" (UTC-8)
  // differs from local PDT and converts.
  clock.SetNow(MakeUtcTime(2026, 7, 15, 20));
  const TimezoneTestCase summer_cases[] = {
      {u"Meet 3:00 PM ET", u"3:00 PM ET",
       ForeignTimezoneData{MakeUtcTime(2026, 7, 15, 19), 0}},
      {u"Meet 3:00 PM CEST", u"3:00 PM CEST",
       ForeignTimezoneData{MakeUtcTime(2026, 7, 15, 13), 0}},
      {u"Meet 3:00 PM PST", u"3:00 PM PST",
       ForeignTimezoneData{MakeUtcTime(2026, 7, 15, 23), 0}},
  };
  for (const auto& tc : summer_cases) {
    SCOPED_TRACE(base::UTF16ToUTF8(tc.input));
    const std::vector<DetectedSpan> spans = DetectTimezones(detector, tc.input);
    ASSERT_EQ(spans.size(), 1u);
    EXPECT_EQ(MatchedSlice(tc.input, spans[0]), tc.expected_match);
    ExpectForeignTimezone(spans[0], tc.expected_payload);
  }
  EXPECT_THAT(DetectTimezones(detector, u"3:00 PM PT and 3:00 PM PDT"),
              IsEmpty());
}

TEST(ForeignTimezoneDetectorTest, HandlesDstTransitionDays) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  base::SimpleTestClock clock;
  ForeignTimezoneDetector detector(&clock);

  // Spring-forward day (2026-03-08): 2:30 AM PT is in the nonexistent DST gap
  // and must be rejected; 1:30 AM ET is EST (UTC-5) while 3:30 AM ET is EDT
  // (UTC-4).
  clock.SetNow(MakeUtcTime(2026, 3, 8, 20));
  EXPECT_THAT(DetectTimezones(detector, u"2:30 AM PT and 2:30 AM ET"),
              IsEmpty());

  const std::vector<DetectedSpan> before_gap =
      DetectTimezones(detector, u"1:30 AM ET");
  ASSERT_EQ(before_gap.size(), 1u);
  ExpectForeignTimezone(
      before_gap[0], ForeignTimezoneData{MakeUtcTime(2026, 3, 8, 6, 30), -1});

  const std::vector<DetectedSpan> after_gap =
      DetectTimezones(detector, u"3:30 AM ET");
  ASSERT_EQ(after_gap.size(), 1u);
  ExpectForeignTimezone(
      after_gap[0], ForeignTimezoneData{MakeUtcTime(2026, 3, 8, 7, 30), -1});

  // Fall-back day (2026-11-01): 1:30 AM PT and 1:30 AM PDT match local offset
  // and are skipped, while 3:30 AM PDT (UTC-7) differs from post-transition
  // PST (UTC-8) and converts, and ambiguous 1:30 AM ET resolves cleanly
  // through the round-trip offset check.
  clock.SetNow(MakeUtcTime(2026, 11, 1, 20));
  EXPECT_THAT(DetectTimezones(detector, u"1:30 AM PT and 1:30 AM PDT"),
              IsEmpty());
  const std::vector<DetectedSpan> post_fallback_pdt =
      DetectTimezones(detector, u"3:30 AM PDT");
  ASSERT_EQ(post_fallback_pdt.size(), 1u);
  ExpectForeignTimezone(
      post_fallback_pdt[0],
      ForeignTimezoneData{MakeUtcTime(2026, 11, 1, 10, 30), 0});

  const std::vector<DetectedSpan> foreign_fallback_et =
      DetectTimezones(detector, u"1:30 AM ET");
  ASSERT_EQ(foreign_fallback_et.size(), 1u);
  ExpectForeignTimezone(
      foreign_fallback_et[0],
      ForeignTimezoneData{MakeUtcTime(2026, 11, 1, 6, 30), -1});
}

TEST(ForeignTimezoneDetectorTest, ComputesLocalDayRolloverOffsets) {
  struct RolloverCase {
    const char* name;
    const char* local_timezone;
    base::Time now_utc;
    std::u16string input;
    base::Time expected_utc;
    int expected_local_day_offset;
  };

  const RolloverCase cases[] = {
      {"SameLocalDay", "America/Los_Angeles", MakeUtcTime(2026, 1, 15, 20),
       u"3:00 PM CET", MakeUtcTime(2026, 1, 15, 14), 0},
      // Crosses UTC midnight (2026-01-16 04:30Z), but stays 8:30 PM PST on
      // 2026-01-15 in America/Los_Angeles.
      {"SameLocalDayAcrossUtcMidnight", "America/Los_Angeles",
       MakeUtcTime(2026, 1, 15, 20), u"23:30 EST",
       MakeUtcTime(2026, 1, 16, 4, 30), 0},
      // 10:00 AM JST -> 5:00 PM PST previous day.
      {"PreviousDay", "America/Los_Angeles", MakeUtcTime(2026, 1, 15, 20),
       u"10:00 AM JST", MakeUtcTime(2026, 1, 15, 1), -1},
      // 11:00 PM PST -> 7:00 AM GMT next day.
      {"NextDay", "Europe/London", MakeUtcTime(2026, 1, 15, 12),
       u"11:00 PM PST", MakeUtcTime(2026, 1, 16, 7), 1},
      // Month-end rollovers (Mar 31 <-> Apr 1).
      {"MonthEndNextDay", "Europe/London", MakeUtcTime(2026, 3, 31, 12),
       u"11:00 PM PDT", MakeUtcTime(2026, 4, 1, 6), 1},
      {"MonthStartPrevDay", "America/Los_Angeles", MakeUtcTime(2026, 4, 1, 20),
       u"10:00 AM JST", MakeUtcTime(2026, 4, 1, 1), -1},
      // Year-boundary rollovers (Dec 31 <-> Jan 1).
      {"YearEndNextDay", "Europe/London", MakeUtcTime(2026, 12, 31, 12),
       u"11:00 PM PST", MakeUtcTime(2027, 1, 1, 7), 1},
      {"YearStartPrevDay", "America/Los_Angeles", MakeUtcTime(2026, 1, 1, 20),
       u"00:30 JST", MakeUtcTime(2025, 12, 31, 15, 30), -1},
      // Leap-day rollovers (Feb 28 <-> Feb 29 <-> Mar 1).
      {"LeapDayFromFeb28", "Europe/London", MakeUtcTime(2024, 2, 28, 12),
       u"11:00 PM PST", MakeUtcTime(2024, 2, 29, 7), 1},
      {"LeapDayToMar1", "Europe/London", MakeUtcTime(2024, 2, 29, 12),
       u"11:00 PM PST", MakeUtcTime(2024, 3, 1, 7), 1},
      {"LeapDaySameLocalDayAcrossUtcMidnight", "America/Los_Angeles",
       MakeUtcTime(2024, 2, 29, 20), u"23:30 EST",
       MakeUtcTime(2024, 3, 1, 4, 30), 0},
      {"Mar1ToLeapDay", "America/Los_Angeles", MakeUtcTime(2024, 3, 1, 20),
       u"10:00 AM JST", MakeUtcTime(2024, 3, 1, 1), -1},
      {"LeapDayToFeb28", "America/Los_Angeles", MakeUtcTime(2024, 2, 29, 20),
       u"10:00 AM JST", MakeUtcTime(2024, 2, 29, 1), -1},
      // DST spring-forward (23-hour day) and fall-back (25-hour day) rollovers.
      {"SpringForwardPrevDay", "America/Los_Angeles",
       MakeUtcTime(2026, 3, 8, 20), u"10:00 AM JST", MakeUtcTime(2026, 3, 8, 1),
       -1},
      {"SpringForwardNextDay", "America/Los_Angeles",
       MakeUtcTime(2026, 3, 8, 20), u"11:30 PM UTC-12",
       MakeUtcTime(2026, 3, 9, 11, 30), 1},
      {"FallBackPrevDay", "America/Los_Angeles", MakeUtcTime(2026, 11, 1, 20),
       u"10:00 AM JST", MakeUtcTime(2026, 11, 1, 1), -1},
      {"FallBackNextDay", "America/Los_Angeles", MakeUtcTime(2026, 11, 1, 20),
       u"11:30 PM UTC-12", MakeUtcTime(2026, 11, 2, 11, 30), 1},
      // International Date Line ±2d rollovers.
      {"IdlPlusTwoDays", "Pacific/Auckland", MakeUtcTime(2026, 1, 15, 0),
       u"11:30 PM UTC-12", MakeUtcTime(2026, 1, 16, 11, 30), 2},
      {"IdlMinusTwoDays", "Pacific/Pago_Pago", MakeUtcTime(2026, 1, 15, 20),
       u"12:30 AM UTC+14", MakeUtcTime(2026, 1, 14, 10, 30), -2},
  };

  for (const auto& tc : cases) {
    SCOPED_TRACE(tc.name);
    base::test::ScopedRestoreDefaultTimezone scoped_tz(tc.local_timezone);
    base::SimpleTestClock clock;
    clock.SetNow(tc.now_utc);
    ForeignTimezoneDetector detector(&clock);

    const std::vector<DetectedSpan> spans = DetectTimezones(detector, tc.input);
    ASSERT_EQ(spans.size(), 1u);
    ExpectForeignTimezone(
        spans[0],
        ForeignTimezoneData{tc.expected_utc, tc.expected_local_day_offset});
  }
}

TEST(ForeignTimezoneDetectorTest, ConvertsExplicitUtcAndGmtOffsets) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  base::SimpleTestClock clock;
  clock.SetNow(MakeUtcTime(2026, 1, 15, 20));
  ForeignTimezoneDetector detector(&clock);

  const TimezoneTestCase cases[] = {
      {u"Window 15:00 UTC+2", u"15:00 UTC+2",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 13), 0}},
      {u"Window 15:00 UTC+02:00", u"15:00 UTC+02:00",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 13), 0}},
      {u"India 10:30 UTC+05:30", u"10:30 UTC+05:30",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 5), -1}},
      {u"Subhour 10:30 UTC-00:30", u"10:30 UTC-00:30",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 11), 0}},
      {u"Newfoundland 10:30 UTC-03:30", u"10:30 UTC-03:30",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
      {u"Min offset 10:00 UTC-12:00", u"10:00 UTC-12:00",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 22), 0}},
      {u"Max offset 10:00 UTC+14:00", u"10:00 UTC+14:00",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 14, 20), -1}},
      {u"Call 3pm GMT-4", u"3pm GMT-4",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 19), 0}},
      {u"Unicode minus 3pm UTC\u221205:00", u"3pm UTC\u221205:00",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 20), 0}},
      {u"En-dash 3pm GMT\u20133", u"3pm GMT\u20133",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 18), 0}},
      {u"Zero 14:00 UTC+0", u"14:00 UTC+0",
       ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0}},
  };

  for (const auto& tc : cases) {
    SCOPED_TRACE(base::UTF16ToUTF8(tc.input));
    const std::vector<DetectedSpan> spans = DetectTimezones(detector, tc.input);
    ASSERT_EQ(spans.size(), 1u);
    EXPECT_EQ(MatchedSlice(tc.input, spans[0]), tc.expected_match);
    ExpectForeignTimezone(spans[0], tc.expected_payload);
  }

  // Offsets matching the local UTC-8 offset are skipped.
  EXPECT_THAT(DetectTimezones(detector, u"14:00 UTC-8 and 2pm GMT-08:00"),
              IsEmpty());
}

TEST(ForeignTimezoneDetectorTest, SkipsLocalTimezoneAndIneligibleCategory) {
  base::SimpleTestClock clock;
  clock.SetNow(MakeUtcTime(2026, 1, 15, 20));
  ForeignTimezoneDetector detector(&clock);

  {
    base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
    EXPECT_THAT(DetectTimezones(detector, u"3:00 PM PST, 3pm PT, 15:00 UTC-8"),
                IsEmpty());
    // Skips detection when `kForeignTimezone` is absent from
    // `eligible_categories`.
    EXPECT_THAT(DetectTimezones(detector, u"3:00 PM CET",
                                {SelectionCategory::kMeasurementUnit}),
                IsEmpty());
    EXPECT_THAT(DetectTimezones(detector, u"3:00 PM CET", {}), IsEmpty());
  }

  {
    base::test::ScopedRestoreDefaultTimezone scoped_tz("Europe/Paris");
    EXPECT_THAT(DetectTimezones(detector, u"3:00 PM CET and 15:00 UTC+1"),
                IsEmpty());
    const std::vector<DetectedSpan> spans =
        DetectTimezones(detector, u"3:00 PM PT");
    ASSERT_EQ(spans.size(), 1u);
    ExpectForeignTimezone(spans[0],
                          ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 23), 1});
  }

  {
    // 2026-01-15 20:00 UTC is 2026-01-16 01:30 in Asia/Kolkata (UTC+05:30).
    base::test::ScopedRestoreDefaultTimezone scoped_tz("Asia/Kolkata");
    EXPECT_THAT(DetectTimezones(detector, u"10:30 UTC+05:30"), IsEmpty());
    const std::vector<DetectedSpan> spans =
        DetectTimezones(detector, u"10:30 UTC+5");
    ASSERT_EQ(spans.size(), 1u);
    ExpectForeignTimezone(
        spans[0], ForeignTimezoneData{MakeUtcTime(2026, 1, 16, 5, 30), 0});
  }
}

TEST(ForeignTimezoneDetectorTest, RejectsFalsePositivesAndMalformedTimes) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  base::SimpleTestClock clock;
  clock.SetNow(MakeUtcTime(2026, 1, 15, 20));
  ForeignTimezoneDetector detector(&clock);

  EXPECT_THAT(DetectTimezones(detector, u""), IsEmpty());
  const std::u16string unpaired = {u'3', u'p', u'm', u' ',
                                   u'C', u'E', u'T', 0xD800};
  EXPECT_THAT(DetectTimezones(detector, unpaired), IsEmpty());

  const std::u16string rejected[] = {
      // Missing both :mm and am/pm.
      u"10 PST",
      u"15 CET",
      u"2 PT",
      u"10 UTC+2",
      // Invalid clock times.
      u"0pm CET",
      u"13pm CET",
      u"24:00 CET",
      u"25:00 CET",
      u"3:60 pm CET",
      // Out-of-range or malformed UTC/GMT offsets.
      u"15:00 UTC+15",
      u"15:00 UTC-13",
      u"15:00 UTC+14:01",
      u"15:00 UTC-12:01",
      u"15:00 UTC+2:60",
      u"15:00 UTC+2:3",
      u"15:00 UTC+123",
      u"15:00 UTC+2:30:00",
      u"15:00 UTC+",
      u"15:00 UTC-",
      u"15:00 UTC-a",
      u"15:00 UTC- 5",
      u"15:00 UTC-+2",
      u"15:00 UTC\u2212a",
      u"15:00 UTC\u2212 5",
      u"15:00 GMT-",
      u"10:30 UTC+5.5",
      u"15:00 GMT-3.5",
      // French/Spanish/Italian 24h prose, lowercase 24h offsets, and accented /
      // combining-mark / non-ASCII-digit UTF-8 word continuations.
      u"Entre 14:00 et 16:00",
      u"15:00 est annulé",
      u"15:00 cet après-midi",
      u"15:00 utc+2",
      u"10:00 et al.",
      u"15:00 está",
      u"15:00 età",
      u"é3pm CET",
      u"3pm CETé",
      u"e\u03013pm CET",
      u"3pm CET\u0301",
      u"3pm CET\u0663",
      // Ambiguous or non-timezone tokens.
      u"3pm CST",
      u"3pm IST",
      u"3pm WEST",
      u"3pm CETfoo",
      u"3pm CET2",
      u"3:00 PM CET_1",
      // Invalid leading context.
      u"12:3:00 PM CET",
      u"v3pm CET",
      u"foo_3pm CET",
      u"1.3:00 CET",
      u"10/3pm CET",
  };
  for (const auto& input : rejected) {
    SCOPED_TRACE(base::UTF16ToUTF8(input));
    EXPECT_THAT(DetectTimezones(detector, input), IsEmpty());
  }

  // Null or infinite clock timestamps bail out cleanly instead of clamping or
  // emitting null UTC payloads.
  for (base::Time invalid_now :
       {base::Time(), base::Time::Min(), base::Time::Max()}) {
    clock.SetNow(invalid_now);
    EXPECT_THAT(DetectTimezones(detector, u"3:00 PM CET"), IsEmpty());
  }
}

TEST(ForeignTimezoneDetectorTest, HandlesMultibyteRangesAndRecovery) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  base::SimpleTestClock clock;
  clock.SetNow(MakeUtcTime(2026, 1, 15, 20));
  ForeignTimezoneDetector detector(&clock);

  // Multibyte emoji + CJK prefixes and CJK suffix without spaces.
  const std::u16string text = u"🔥 東京 3pm CET and 10:30 JSTです";
  const std::vector<DetectedSpan> spans = DetectTimezones(detector, text);
  ASSERT_EQ(spans.size(), 2u);

  EXPECT_EQ(MatchedSlice(text, spans[0]), u"3pm CET");
  ExpectForeignTimezone(spans[0],
                        ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 14), 0});

  EXPECT_EQ(MatchedSlice(text, spans[1]), u"10:30 JST");
  ExpectForeignTimezone(
      spans[1], ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 1, 30), -1});

  // Hyphenated time ranges preserve both sides.
  const std::u16string range_text =
      u"3pm CET-4pm CET and 15:00 UTC+2-16:00 UTC+2";
  const std::vector<DetectedSpan> named_range =
      DetectTimezones(detector, range_text);
  ASSERT_EQ(named_range.size(), 4u);
  EXPECT_EQ(MatchedSlice(range_text, named_range[0]), u"3pm CET");
  EXPECT_EQ(MatchedSlice(range_text, named_range[1]), u"4pm CET");
  EXPECT_EQ(MatchedSlice(range_text, named_range[2]), u"15:00 UTC+2");
  EXPECT_EQ(MatchedSlice(range_text, named_range[3]), u"16:00 UTC+2");

  // A rejected span ("15:00 UTC-4") must not swallow the valid time inside it.
  const std::u16string recovery_text = u"15:00 UTC-4pm CET";
  const std::vector<DetectedSpan> recovered =
      DetectTimezones(detector, recovery_text);
  ASSERT_EQ(recovered.size(), 1u);
  EXPECT_EQ(MatchedSlice(recovery_text, recovered[0]), u"4pm CET");
  ExpectForeignTimezone(recovered[0],
                        ForeignTimezoneData{MakeUtcTime(2026, 1, 15, 15), 0});
}

}  // namespace
}  // namespace text_selection
