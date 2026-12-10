// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/foreign_timezone_detector.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/i18n/timezone.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/text_selection/utf8_span_converter.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

constexpr int kMaxClockMinute = 59;

struct ParsedClockTime {
  int hour_24;
  int minute;
};

// Horizontal whitespace in UTF-8: space, tab, NBSP (U+00A0), thin space
// (U+2009), and narrow NBSP (U+202F).
#define TEXT_SELECTION_HSPACE "(?:[ \\t]|\xC2\xA0|\xE2\x80\x89|\xE2\x80\xAF)"

// Captures:
// 1: 1-2 digit hour
// 2: optional 2-digit minute (without leading ':')
// 3: optional meridian ("am", "pm", "a.m.", "p.m.", case-insensitive)
// 4: timezone token (explicit UTC/GMT offset or unambiguous abbreviation)
const re2::RE2& GetTimezoneRegex() {
  static constexpr re2::LazyRE2 kTimezoneRegex = {
      "(\\d{1,2})"
      "(?::(\\d{2}))?"
      "(?:" TEXT_SELECTION_HSPACE
      "*(?i:(a\\.m\\.|p\\.m\\.|am|pm)))?" TEXT_SELECTION_HSPACE
      "+"
      "((?i:(?:utc|gmt)(?:[+-]|\xE2\x88\x92|\xE2\x80\x93)\\d{1,2}(?::\\d{2})?"
      "|aedt|aest|akdt|akst|cest|eest|nzdt|nzst"
      "|cdt|cet|edt|eet|est|gmt|hkt|hst|jst|kst|mdt|mst|pdt|pst|sgt|utc"
      "|ct|et|mt|pt))"};
  return *kTimezoneRegex;
}

#undef TEXT_SELECTION_HSPACE

// Extracts the single valid UTF-8 codepoint immediately before `pos`.
std::string_view PreviousUtf8Codepoint(std::string_view utf8_text, size_t pos) {
  size_t start = pos - 1;
  while (start > 0 &&
         (static_cast<unsigned char>(utf8_text[start]) & 0xC0) == 0x80) {
    --start;
  }
  return utf8_text.substr(start, pos - start);
}

// Extracts the single valid UTF-8 codepoint starting at `pos`.
std::string_view NextUtf8Codepoint(std::string_view utf8_text, size_t pos) {
  size_t end = pos + 1;
  while (end < utf8_text.size() &&
         (static_cast<unsigned char>(utf8_text[end]) & 0xC0) == 0x80) {
    ++end;
  }
  return utf8_text.substr(pos, end - pos);
}

// Matches Latin letters, combining marks, and decimal digits so accented words
// ("15:00 está", "3pm CETé", "é3pm CET") are not split while CJK text without
// spaces ("15:00 JSTです") remains supported.
bool IsLatinWordChar(std::string_view codepoint) {
  static constexpr re2::LazyRE2 kLatinWordChar = {"[\\p{Latin}\\p{M}\\p{Nd}]"};
  return re2::RE2::FullMatch(codepoint, *kLatinWordChar);
}

// Rejects matches glued onto an earlier token (e.g., "12:3:00 PM CET",
// "v3pm CET", "é3pm CET", "foo_3pm CET") since RE2 does not support lookbehind.
bool HasInvalidLeadingContext(std::string_view utf8_text, size_t start) {
  if (start == 0) {
    return false;
  }
  const char prev = utf8_text[start - 1];
  return prev == ':' || prev == '.' || prev == '/' || prev == '_' ||
         IsLatinWordChar(PreviousUtf8Codepoint(utf8_text, start));
}

// Consumes a leading ASCII hyphen-minus, Unicode minus (U+2212), or en-dash
// (U+2013) from `text` and returns true if one was present.
bool ConsumeMinusPrefix(std::string_view& text) {
  for (std::string_view prefix : {"-", "\xE2\x88\x92", "\xE2\x80\x93"}) {
    if (text.starts_with(prefix)) {
      text.remove_prefix(prefix.size());
      return true;
    }
  }
  return false;
}

// Rejects matches glued onto a trailing word or malformed offset tail while
// allowing schedule colons ("3:00 PM CET: Standup"), sentence periods
// ("3pm cet."), and range hyphens ("3pm CET-4pm CET").
bool HasInvalidTrailingContext(std::string_view utf8_text,
                               size_t end,
                               std::string_view tz_token) {
  if (end >= utf8_text.size()) {
    return false;
  }
  std::string_view rest = utf8_text.substr(end);
  const char next = rest[0];
  if (next == '_' || next == '+' ||
      IsLatinWordChar(NextUtf8Codepoint(utf8_text, end))) {
    return true;
  }
  // Reject malformed offset tails ("15:00 UTC+2:3", "15:00 UTC+2:30:00") while
  // allowing schedule headings ("3:00 PM CET: Standup").
  if (next == ':' && rest.size() > 1 && base::IsAsciiAlphaNumeric(rest[1])) {
    return true;
  }
  // Reject fractional offsets ("10:30 UTC+5.5") while allowing sentence-ending
  // periods ("3pm cet.").
  if (next == '.' && rest.size() > 1 && base::IsAsciiDigit(rest[1])) {
    return true;
  }
  // Reject malformed negative offsets immediately after bare "UTC"/"GMT"
  // (e.g., "15:00 UTC-", "15:00 UTC-a", "15:00 UTC- 5") while preserving '-' as
  // a range separator after named zones ("3pm CET-4pm CET") and complete
  // offsets ("15:00 UTC+2-16:00 UTC+2").
  if ((base::EqualsCaseInsensitiveASCII(tz_token, "utc") ||
       base::EqualsCaseInsensitiveASCII(tz_token, "gmt")) &&
      ConsumeMinusPrefix(rest)) {
    return true;
  }
  return false;
}

std::optional<ParsedClockTime> ParseClockTime(std::string_view hour_str,
                                              std::string_view minute_str,
                                              std::string_view meridian_str) {
  constexpr int kMaxClockHour12 = 12;
  constexpr int kMaxClockHour24 = 23;

  // Require either an explicit ":mm" or an "am"/"pm" meridian so bare numbers
  // like "10 PST" or "2 PT" do not over-match.
  if (minute_str.empty() && meridian_str.empty()) {
    return std::nullopt;
  }

  int hour = 0;
  if (!base::StringToInt(hour_str, &hour)) {
    return std::nullopt;
  }
  int minute = 0;
  if (!minute_str.empty() && (!base::StringToInt(minute_str, &minute) ||
                              minute < 0 || minute > kMaxClockMinute)) {
    return std::nullopt;
  }

  if (!meridian_str.empty()) {
    if (hour < 1 || hour > kMaxClockHour12) {
      return std::nullopt;
    }
    const bool is_pm = base::ToLowerASCII(meridian_str[0]) == 'p';
    hour = (hour % kMaxClockHour12) + (is_pm ? kMaxClockHour12 : 0);
  } else if (hour < 0 || hour > kMaxClockHour24) {
    return std::nullopt;
  }

  return ParsedClockTime{hour, minute};
}

// Parses explicit "UTC±H[:MM]" and "GMT±H[:MM]" numeric offsets.
std::optional<base::TimeDelta> ParseExplicitUtcOffset(
    std::string_view lower_tz) {
  if (!lower_tz.starts_with("utc") && !lower_tz.starts_with("gmt")) {
    return std::nullopt;
  }
  std::string_view rest = lower_tz.substr(3);
  int sign = 0;
  if (rest.starts_with("+")) {
    sign = 1;
    rest.remove_prefix(1);
  } else if (ConsumeMinusPrefix(rest)) {
    sign = -1;
  } else {
    return std::nullopt;
  }

  int hours = 0;
  int minutes = 0;
  const size_t colon = rest.find(':');
  if (colon == std::string_view::npos) {
    if (!base::StringToInt(rest, &hours)) {
      return std::nullopt;
    }
  } else {
    if (!base::StringToInt(rest.substr(0, colon), &hours) ||
        !base::StringToInt(rest.substr(colon + 1), &minutes) || minutes < 0 ||
        minutes > kMaxClockMinute) {
      return std::nullopt;
    }
  }
  if (hours < 0) {
    return std::nullopt;
  }

  constexpr base::TimeDelta kMinUtcOffset = base::Hours(-12);
  constexpr base::TimeDelta kMaxUtcOffset = base::Hours(14);
  const base::TimeDelta offset =
      sign * (base::Hours(hours) + base::Minutes(minutes));
  if (offset < kMinUtcOffset || offset > kMaxUtcOffset) {
    return std::nullopt;
  }
  return offset;
}

base::TimeDelta GetTotalUtcOffset(const base::i18n::TimeZone& tz,
                                  base::Time time,
                                  bool is_local) {
  base::TimeDelta raw_offset;
  base::TimeDelta dst_offset;
  tz.GetOffset(time, is_local, raw_offset, dst_offset);
  return raw_offset + dst_offset;
}

// Resolves a timezone token to its UTC offset at `wall_time_as_utc`.
// Intentionally omits globally ambiguous abbreviations like "CST" (US Central
// vs. China) and "IST" (India vs. Israel vs. Ireland).
std::optional<base::TimeDelta> ResolveSourceOffset(
    std::string_view tz_token,
    base::Time wall_time_as_utc) {
  const std::string lower = base::ToLowerASCII(tz_token);

  // Fixed standard/daylight abbreviations with unambiguous UTC offsets.
  static constexpr auto kFixedOffsets =
      base::MakeFixedFlatMap<std::string_view, base::TimeDelta>({
          {"aedt", base::Hours(11)}, {"aest", base::Hours(10)},
          {"akdt", base::Hours(-8)}, {"akst", base::Hours(-9)},
          {"cdt", base::Hours(-5)},  {"cest", base::Hours(2)},
          {"cet", base::Hours(1)},   {"edt", base::Hours(-4)},
          {"eest", base::Hours(3)},  {"eet", base::Hours(2)},
          {"est", base::Hours(-5)},  {"gmt", base::Hours(0)},
          {"hkt", base::Hours(8)},   {"hst", base::Hours(-10)},
          {"jst", base::Hours(9)},   {"kst", base::Hours(9)},
          {"mdt", base::Hours(-6)},  {"mst", base::Hours(-7)},
          {"nzdt", base::Hours(13)}, {"nzst", base::Hours(12)},
          {"pdt", base::Hours(-7)},  {"pst", base::Hours(-8)},
          {"sgt", base::Hours(8)},   {"utc", base::Hours(0)},
      });
  if (const auto it = kFixedOffsets.find(lower); it != kFixedOffsets.end()) {
    return it->second;
  }

  // Generic zone abbreviations resolved with DST rules for today's date.
  static constexpr auto kDynamicIanaZones =
      base::MakeFixedFlatMap<std::string_view, std::string_view>({
          {"ct", "America/Chicago"},
          {"et", "America/New_York"},
          {"mt", "America/Denver"},
          {"pt", "America/Los_Angeles"},
      });
  if (const auto it = kDynamicIanaZones.find(lower);
      it != kDynamicIanaZones.end()) {
    if (wall_time_as_utc.is_null() || wall_time_as_utc.is_inf()) {
      return std::nullopt;
    }
    const base::i18n::TimeZone source_tz =
        base::i18n::TimeZone::FromString(it->second);
    const base::TimeDelta offset =
        GetTotalUtcOffset(source_tz, wall_time_as_utc, /*is_local=*/true);

    // Round-trip via `is_local=false` to reject nonexistent wall times inside
    // a DST spring-forward gap (e.g., 2:30 AM PT on spring-forward day).
    const base::Time candidate_utc = wall_time_as_utc - offset;
    if (candidate_utc.is_null() || candidate_utc.is_inf()) {
      return std::nullopt;
    }
    if (GetTotalUtcOffset(source_tz, candidate_utc, /*is_local=*/false) !=
        offset) {
      return std::nullopt;
    }
    return offset;
  }

  return ParseExplicitUtcOffset(lower);
}

struct LocalCalendarDay {
  base::Time::Exploded date;
  // Today's local calendar midnight represented as UTC midnight so subtracting
  // two local midnights yields an exact integer number of 24-hour days across
  // DST transitions.
  base::Time midnight_as_utc;
};

// Explodes `local_time_as_utc` (a local wall time shifted into the UTC epoch)
// and computes its UTC-encoded calendar midnight.
std::optional<LocalCalendarDay> ExplodeLocalCalendarDay(
    base::Time local_time_as_utc) {
  if (local_time_as_utc.is_null() || local_time_as_utc.is_inf()) {
    return std::nullopt;
  }
  base::Time::Exploded exploded = {};
  local_time_as_utc.UTCExplode(&exploded);
  if (!exploded.HasValidValues()) {
    return std::nullopt;
  }
  exploded.hour = 0;
  exploded.minute = 0;
  exploded.second = 0;
  exploded.millisecond = 0;
  base::Time midnight_as_utc;
  if (!base::Time::FromUTCExploded(exploded, &midnight_as_utc) ||
      midnight_as_utc.is_null() || midnight_as_utc.is_inf()) {
    return std::nullopt;
  }
  return LocalCalendarDay{exploded, midnight_as_utc};
}

// Computes today's local calendar date and UTC-encoded local midnight in
// `local_tz` using `clock`.
std::optional<LocalCalendarDay> GetLocalCalendarDay(
    const base::i18n::TimeZone& local_tz,
    const base::Clock& clock) {
  const base::Time now = clock.Now();
  if (now.is_null() || now.is_inf()) {
    return std::nullopt;
  }
  return ExplodeLocalCalendarDay(
      now + GetTotalUtcOffset(local_tz, now, /*is_local=*/false));
}

// Resolves `wall_time_as_utc` in `source_offset` to a `ForeignTimezoneData`
// payload if `source_offset` differs from `local_tz` at that instant, or
// returns `std::nullopt` if the time is already local.
std::optional<ForeignTimezoneData> ResolveForeignTimezoneData(
    base::Time wall_time_as_utc,
    base::TimeDelta source_offset,
    const base::i18n::TimeZone& local_tz,
    base::Time today_midnight_as_utc) {
  const base::Time utc_time = wall_time_as_utc - source_offset;
  if (utc_time.is_null() || utc_time.is_inf()) {
    return std::nullopt;
  }
  const base::TimeDelta local_offset =
      GetTotalUtcOffset(local_tz, utc_time, /*is_local=*/false);
  if (source_offset == local_offset) {
    return std::nullopt;
  }

  const std::optional<LocalCalendarDay> target_day =
      ExplodeLocalCalendarDay(utc_time + local_offset);
  if (!target_day.has_value()) {
    return std::nullopt;
  }

  const base::TimeDelta day_delta =
      target_day->midnight_as_utc - today_midnight_as_utc;
  if (day_delta.is_inf()) {
    return std::nullopt;
  }
  return ForeignTimezoneData{
      utc_time,
      day_delta.InDays(),
  };
}

std::vector<DetectedSpan> DetectForeignTimezones(
    std::u16string_view surrounding_text,
    const base::Clock& clock) {
  std::string utf8_text;
  if (!base::UTF16ToUTF8(surrounding_text, &utf8_text)) {
    return {};
  }
  const re2::RE2& regex = GetTimezoneRegex();

  std::vector<Utf8ByteSpan> utf8_spans;
  std::vector<ForeignTimezoneData> detected_payloads;
  std::optional<base::i18n::TimeZone> local_tz;
  std::optional<LocalCalendarDay> local_today;

  std::array<std::string_view, 5> submatches;
  size_t pos = 0;
  while (pos < utf8_text.size() &&
         regex.Match(utf8_text, pos, utf8_text.size(), re2::RE2::UNANCHORED,
                     submatches.data(), submatches.size())) {
    const size_t match_start =
        static_cast<size_t>(submatches[0].data() - utf8_text.data());
    const size_t match_end = match_start + submatches[0].size();
    // Advance past only the first byte (always an ASCII digit) on syntactic
    // rejection so a valid time inside a rejected span (e.g., "4pm CET" in
    // "15:00 UTC-4pm CET") is still discovered.
    pos = match_start + 1;

    if (HasInvalidLeadingContext(utf8_text, match_start) ||
        HasInvalidTrailingContext(utf8_text, match_end, submatches[4])) {
      continue;
    }

    // Require uppercase timezone tokens in 24-hour format (no am/pm meridian)
    // so common French/Latin words ("14:00 et 16:00", "15:00 est annulé",
    // "15:00 cet après-midi") do not false-match as ET/EST/CET.
    if (submatches[3].empty() && std::ranges::any_of(submatches[4], [](char c) {
          return base::IsAsciiLower(c);
        })) {
      continue;
    }

    const std::optional<ParsedClockTime> parsed_time =
        ParseClockTime(submatches[1], submatches[2], submatches[3]);
    if (!parsed_time.has_value()) {
      continue;
    }

    // Lazily query the device's active ICU timezone and today's local date on
    // the first syntactically valid time-with-timezone match.
    if (!local_tz.has_value()) {
      local_tz = base::i18n::TimeZone::Default();
      local_today = GetLocalCalendarDay(*local_tz, clock);
      if (!local_today.has_value()) {
        return {};
      }
    }

    base::Time::Exploded wall = local_today->date;
    wall.hour = parsed_time->hour_24;
    wall.minute = parsed_time->minute;
    wall.second = 0;
    wall.millisecond = 0;
    base::Time wall_time_as_utc;
    if (!base::Time::FromUTCExploded(wall, &wall_time_as_utc)) {
      continue;
    }

    const std::optional<base::TimeDelta> source_offset =
        ResolveSourceOffset(submatches[4], wall_time_as_utc);
    if (!source_offset.has_value()) {
      continue;
    }

    // The span is a syntactically valid time-with-timezone expression; advance
    // past it even if it is skipped for already matching the local timezone.
    pos = match_end;

    std::optional<ForeignTimezoneData> payload =
        ResolveForeignTimezoneData(wall_time_as_utc, *source_offset, *local_tz,
                                   local_today->midnight_as_utc);
    if (!payload.has_value()) {
      continue;
    }

    utf8_spans.push_back({match_start, match_end});
    detected_payloads.push_back(*payload);
  }

  if (utf8_spans.empty()) {
    return {};
  }

  const std::vector<gfx::Range> utf16_ranges =
      ConvertUtf8SpansToUtf16Ranges(surrounding_text, utf8_text, utf8_spans);

  std::vector<DetectedSpan> results;
  results.reserve(utf16_ranges.size());
  for (size_t i = 0; i < utf16_ranges.size(); ++i) {
    const gfx::Range& range = utf16_ranges[i];
    if (!range.IsValid()) {
      continue;
    }
    results.emplace_back(range, detected_payloads[i]);
  }
  return results;
}

}  // namespace

ForeignTimezoneDetector::ForeignTimezoneDetector()
    : ForeignTimezoneDetector(base::DefaultClock::GetInstance()) {}

ForeignTimezoneDetector::ForeignTimezoneDetector(const base::Clock* clock)
    : clock_(CHECK_DEREF(clock)) {}

ForeignTimezoneDetector::~ForeignTimezoneDetector() = default;

base::flat_set<SelectionCategory>
ForeignTimezoneDetector::GetSupportedCategories() const {
  return {SelectionCategory::kForeignTimezone};
}

void ForeignTimezoneDetector::Detect(
    std::u16string_view surrounding_text,
    const base::flat_set<SelectionCategory>& eligible_categories,
    std::string_view default_region_code,
    DetectCallback callback) {
  CHECK(callback);
  if (surrounding_text.empty() ||
      !eligible_categories.contains(SelectionCategory::kForeignTimezone)) {
    std::move(callback).Run({});
    return;
  }
  std::move(callback).Run(DetectForeignTimezones(surrounding_text, *clock_));
}

}  // namespace text_selection
